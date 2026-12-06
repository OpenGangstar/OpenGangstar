#include "vulkan.h"
#include "city_assets.h"
#include "city_particles.h"
#include "city_view.h"
#include "intro_movie.h"
#include "menu_font.h"
#include "menu_runtime.h"
#include "menu_swf.h"
#include "retail_achievements.h"
#include "retail_actor_deformation.h"
#include "retail_actor_scene_draw.h"
#include "retail_audio.h"
#include "retail_batch_grid.h"
#include "retail_factions.h"
#include "retail_fog.h"
#include "retail_scene_manager.h"
#include "retail_material_renderer.h"
#include "retail_visibility.h"
#include "retail_sprite.h"
#include "retail_sky.h"
#include "retail_animation.h"
#include "retail_hud.h"
#include "retail_minimap.h"
#include "retail_mission_lifecycle.h"
#include "retail_mission_production.h"
#include "retail_radio.h"
#include "retail_save.h"
#include "startup_logo.h"
#include "win32_touch.h"
#include "StateMachine.h"
#include "retail_application.h" // OG-319
#include "filesystem.h"
#include "retail_constants.h"
#include "retail_events.h"
#include "retail_player.h"
#include "retail_script_vm.h"
#include "retail_collada_animator.h" // OG-294
#include "retail_vehicle.h"          // OG-294
#include "retail_mission_car_marks.h" // OG-306
#include "retail_scene_pool.h"       // OG-306
#include "retail_world_resources.h"  // OG-306
#include "world_session.h"           // OG-306: RetailColladaSceneFactory (CGameFactory), RetailDeviceTimer
#include "retail_game_object_list.h" // OG-320
#include "world_host_gs3d.h"         // OG-320
#include "retail_menu.h"             // OG-331
#include "retail_random48.h"         // OG-332
#include "menu_runtime_fx.h"          // OG-288: MenuManager +0x1a4 widgets (RetroEffect)
#include "retail_controls.h"          // OG-288: RetailControlHudDrawables
#include "retail_level_object_kinds.h" // OG-288: MiniMap object identity, Item
#include "retail_sprite_globals.h"    // OG-288: retailDriverDraw2DImage
#include "retail_video_rect.h"        // OG-361: RetailVideoDriver2D (draw2DImage / draw2DRectangle)
#include "retail_script_manager_draw.h" // OG-354: ScriptManager::draw 0x33fe71
#include "world_host_mission_flow.h"  // OG-288: PlayerTest::subCash
#include "world_host_npc_vehicle.h"   // OG-288: PlayerTest::getVehicle's Vehicle
#include "world_host_save.h"          // OG-395: RetailApplication::preferences (RetailWorldPreferences)
#include "IFileStream.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <tuple>

namespace {
void check(VkResult result, const char* operation)
{
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
        throw std::runtime_error(std::string(operation) + " failed with VkResult " + std::to_string(result));
}

struct Vulkan {
    CityMaterialStageState materialStages;
    HMODULE loader = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    PFN_vkGetInstanceProcAddr get = loader ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        GetProcAddress(loader, "vkGetInstanceProcAddr")) : nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkBuffer upload = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImage texture = VK_NULL_HANDLE;
    VkDeviceMemory textureMemory = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;
    std::vector<VkImage> images;
    std::vector<VkSemaphore> rendered;
    // OG-138 validation: swapchain format and whether its images can be read back.
    VkFormat swapchainFormat = VK_FORMAT_UNDEFINED;
    bool swapchainReadable = false;

    template<class Function> Function load(const char* name) const
    {
        const auto address = get(instance, name);
        if (!address) throw std::runtime_error(std::string("Vulkan loader is missing ") + name);
        return reinterpret_cast<Function>(address);
    }

    ~Vulkan();
};

#define VK_CALL(name) vk.load<PFN_##name>(#name)

Vulkan::~Vulkan()
{
    const auto& vk = *this;
    if (device) {
        VK_CALL(vkDeviceWaitIdle)(device);
        if (acquired) VK_CALL(vkDestroySemaphore)(device, acquired, nullptr);
        for (auto semaphore : rendered)
            if (semaphore) VK_CALL(vkDestroySemaphore)(device, semaphore, nullptr);
        if (pool) VK_CALL(vkDestroyCommandPool)(device, pool, nullptr);
        if (upload) VK_CALL(vkDestroyBuffer)(device, upload, nullptr);
        if (memory) VK_CALL(vkFreeMemory)(device, memory, nullptr);
        if (texture) VK_CALL(vkDestroyImage)(device, texture, nullptr);
        if (textureMemory) VK_CALL(vkFreeMemory)(device, textureMemory, nullptr);
        if (swapchain) VK_CALL(vkDestroySwapchainKHR)(device, swapchain, nullptr);
        VK_CALL(vkDestroyDevice)(device, nullptr);
    }
    if (surface) VK_CALL(vkDestroySurfaceKHR)(instance, surface, nullptr);
    if (instance) VK_CALL(vkDestroyInstance)(instance, nullptr);
    if (loader) FreeLibrary(loader);
}

void openDevice(Vulkan& vk, HWND window)
{
    if (!vk.get)
        throw std::runtime_error("The 64-bit Vulkan loader is unavailable. Install a Vulkan-capable GPU driver.");
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "OpenGangstar";
    app.apiVersion = VK_API_VERSION_1_0;
    const char* extensions[]{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instanceInfo.pApplicationInfo = &app;
    instanceInfo.enabledExtensionCount = 2;
    instanceInfo.ppEnabledExtensionNames = extensions;
    check(VK_CALL(vkCreateInstance)(&instanceInfo, nullptr, &vk.instance), "vkCreateInstance");

    VkWin32SurfaceCreateInfoKHR surfaceInfo{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    surfaceInfo.hinstance = GetModuleHandleW(nullptr);
    surfaceInfo.hwnd = window;
    check(VK_CALL(vkCreateWin32SurfaceKHR)(vk.instance, &surfaceInfo, nullptr, &vk.surface),
          "vkCreateWin32SurfaceKHR");

    uint32_t gpuCount = 0;
    check(VK_CALL(vkEnumeratePhysicalDevices)(vk.instance, &gpuCount, nullptr), "vkEnumeratePhysicalDevices");
    std::vector<VkPhysicalDevice> devices(gpuCount);
    check(VK_CALL(vkEnumeratePhysicalDevices)(vk.instance, &gpuCount, devices.data()), "vkEnumeratePhysicalDevices");
    for (auto candidate : devices) {
        uint32_t count = 0;
        VK_CALL(vkGetPhysicalDeviceQueueFamilyProperties)(candidate, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        VK_CALL(vkGetPhysicalDeviceQueueFamilyProperties)(candidate, &count, families.data());
        for (uint32_t i = 0; i < count; ++i) {
            if (!families[i].queueCount || !(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
            VkBool32 present = false;
            check(VK_CALL(vkGetPhysicalDeviceSurfaceSupportKHR)(candidate, i, vk.surface, &present),
                  "vkGetPhysicalDeviceSurfaceSupportKHR");
            if (!present) continue;
            vk.gpu = candidate;
            vk.family = i;
            break;
        }
        if (vk.gpu) break;
    }
    if (!vk.gpu) throw std::runtime_error("No 64-bit Vulkan graphics queue can present to the window.");

    float priority = 1;
    VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queueInfo.queueFamilyIndex = vk.family;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    const char* swapchainExtension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    deviceInfo.queueCreateInfoCount = 1;
    deviceInfo.pQueueCreateInfos = &queueInfo;
    deviceInfo.enabledExtensionCount = 1;
    deviceInfo.ppEnabledExtensionNames = &swapchainExtension;
    check(VK_CALL(vkCreateDevice)(vk.gpu, &deviceInfo, nullptr, &vk.device), "vkCreateDevice");
    VK_CALL(vkGetDeviceQueue)(vk.device, vk.family, 0, &vk.queue);
}

VkSwapchainCreateInfoKHR swapchainInfo(const Vulkan& vk, HWND window, bool renderScene)
{
    VkSurfaceCapabilitiesKHR caps{};
    check(VK_CALL(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)(vk.gpu, vk.surface, &caps),
          "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (renderScene) usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if ((caps.supportedUsageFlags & usage) != usage)
        throw std::runtime_error("The Vulkan surface does not support the required swapchain image usage.");
    // OG-138 validation framebuffer dumps read the presented image back when the surface allows it.
    if (renderScene) usage |= caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

    uint32_t count = 0;
    const auto getFormats = VK_CALL(vkGetPhysicalDeviceSurfaceFormatsKHR);
    check(getFormats(vk.gpu, vk.surface, &count, nullptr), "vkGetPhysicalDeviceSurfaceFormatsKHR");
    std::vector<VkSurfaceFormatKHR> formats(count);
    check(getFormats(vk.gpu, vk.surface, &count, formats.data()), "vkGetPhysicalDeviceSurfaceFormatsKHR");
    const auto selected = std::find_if(formats.begin(), formats.end(), [&](VkSurfaceFormatKHR format) {
        if (format.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ||
            (format.format != VK_FORMAT_B8G8R8A8_UNORM && format.format != VK_FORMAT_B8G8R8A8_SRGB &&
             format.format != VK_FORMAT_R8G8B8A8_UNORM && format.format != VK_FORMAT_R8G8B8A8_SRGB))
            return false;
        VkFormatProperties properties{};
        VK_CALL(vkGetPhysicalDeviceFormatProperties)(vk.gpu, format.format, &properties);
        constexpr auto blit = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
        return (properties.optimalTilingFeatures & blit) == blit;
    });
    if (selected == formats.end()) throw std::runtime_error("No Vulkan surface format supports sprite blits.");

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        RECT rect{};
        if (!GetClientRect(window, &rect)) throw std::runtime_error("Could not measure the Win32 window.");
        extent.width = std::clamp(static_cast<uint32_t>(rect.right), caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(static_cast<uint32_t>(rect.bottom), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (!extent.width || !extent.height) throw std::runtime_error("The Vulkan surface has no drawable extent.");
    const auto alpha = caps.supportedCompositeAlpha;
    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = vk.surface;
    info.minImageCount = caps.minImageCount;
    info.imageFormat = selected->format;
    info.imageColorSpace = selected->colorSpace;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = usage;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(alpha & (~alpha + 1u));
    info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    info.clipped = VK_TRUE;
    return info;
}

VkDeviceMemory allocate(const Vulkan& vk, const VkMemoryRequirements& requirements, VkMemoryPropertyFlags flags)
{
    VkPhysicalDeviceMemoryProperties memory{};
    VK_CALL(vkGetPhysicalDeviceMemoryProperties)(vk.gpu, &memory);
    uint32_t index = 0;
    while (index < memory.memoryTypeCount &&
           (!(requirements.memoryTypeBits & (1u << index)) || (memory.memoryTypes[index].propertyFlags & flags) != flags))
        ++index;
    if (index == memory.memoryTypeCount) throw std::runtime_error("No compatible Vulkan memory type.");

    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = index;
    VkDeviceMemory block = VK_NULL_HANDLE;
    check(VK_CALL(vkAllocateMemory)(vk.device, &allocation, nullptr, &block), "vkAllocateMemory");
    return block;
}

void prepareUpload(Vulkan& vk, VkFormat format, VkExtent2D size)
{
    VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bufferInfo.size = static_cast<VkDeviceSize>(size.width) * size.height * sizeof(uint32_t);
    bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    check(VK_CALL(vkCreateBuffer)(vk.device, &bufferInfo, nullptr, &vk.upload), "vkCreateBuffer");
    VkMemoryRequirements requirements{};
    VK_CALL(vkGetBufferMemoryRequirements)(vk.device, vk.upload, &requirements);
    constexpr auto host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    vk.memory = allocate(vk, requirements, host);
    check(VK_CALL(vkBindBufferMemory)(vk.device, vk.upload, vk.memory, 0), "vkBindBufferMemory");

    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = format;
    image.extent = {size.width, size.height, 1};
    image.mipLevels = 1;
    image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    check(VK_CALL(vkCreateImage)(vk.device, &image, nullptr, &vk.texture), "vkCreateImage");
    VK_CALL(vkGetImageMemoryRequirements)(vk.device, vk.texture, &requirements);
    vk.textureMemory = allocate(vk, requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(VK_CALL(vkBindImageMemory)(vk.device, vk.texture, vk.textureMemory, 0), "vkBindImageMemory");
}

void uploadImage(Vulkan& vk, const VkSwapchainCreateInfoKHR& info, const Image& image)
{
    const auto bytes = static_cast<VkDeviceSize>(image.bgra.size()) * sizeof(uint32_t);
    void* mapped = nullptr;
    check(VK_CALL(vkMapMemory)(vk.device, vk.memory, 0, bytes, 0, &mapped), "vkMapMemory");
    auto* pixels = static_cast<uint32_t*>(mapped);
    const bool rgba = info.imageFormat == VK_FORMAT_R8G8B8A8_UNORM ||
                      info.imageFormat == VK_FORMAT_R8G8B8A8_SRGB;
    for (uint32_t color : image.bgra) {
        if (rgba) color = (color & 0x0000ff00) | ((color & 0x00ff0000) >> 16) | ((color & 0xff) << 16);
        *pixels++ = color | 0xff000000;
    }
    VK_CALL(vkUnmapMemory)(vk.device, vk.memory);
}

void prepareFrames(Vulkan& vk)
{
    uint32_t count = 0;
    check(VK_CALL(vkGetSwapchainImagesKHR)(vk.device, vk.swapchain, &count, nullptr), "vkGetSwapchainImagesKHR");
    vk.images.resize(count);
    check(VK_CALL(vkGetSwapchainImagesKHR)(vk.device, vk.swapchain, &count, vk.images.data()), "vkGetSwapchainImagesKHR");
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    check(VK_CALL(vkCreateSemaphore)(vk.device, &semaphore, nullptr, &vk.acquired), "vkCreateSemaphore");
    // Presentation consumes a semaphore separately from command execution.
    // Reacquiring its image proves that semaphore is safe to use again.
    vk.rendered.resize(count);
    for (auto& complete : vk.rendered)
        check(VK_CALL(vkCreateSemaphore)(vk.device, &semaphore, nullptr, &complete), "vkCreateSemaphore");
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.queueFamilyIndex = vk.family;
    check(VK_CALL(vkCreateCommandPool)(vk.device, &poolInfo, nullptr, &vk.pool), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocation.commandPool = vk.pool;
    allocation.commandBufferCount = 1;
    check(VK_CALL(vkAllocateCommandBuffers)(vk.device, &allocation, &vk.command), "vkAllocateCommandBuffers");
}

uint32_t beginFrame(Vulkan& vk)
{
    uint32_t index = 0;
    check(VK_CALL(vkAcquireNextImageKHR)(vk.device, vk.swapchain, UINT64_MAX, vk.acquired, VK_NULL_HANDLE, &index),
          "vkAcquireNextImageKHR");
    check(VK_CALL(vkResetCommandPool)(vk.device, vk.pool, 0), "vkResetCommandPool");
    const auto command = vk.command;
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(VK_CALL(vkBeginCommandBuffer)(command, &begin), "vkBeginCommandBuffer");
    return index;
}

void finishFrame(Vulkan& vk, uint32_t index, VkPipelineStageFlags waitStage)
{
    check(VK_CALL(vkEndCommandBuffer)(vk.command), "vkEndCommandBuffer");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &vk.acquired;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &vk.command;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &vk.rendered.at(index);
    check(VK_CALL(vkQueueSubmit)(vk.queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit");
    VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &vk.rendered.at(index);
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &vk.swapchain;
    presentInfo.pImageIndices = &index;
    check(VK_CALL(vkQueuePresentKHR)(vk.queue, &presentInfo), "vkQueuePresentKHR");
    check(VK_CALL(vkQueueWaitIdle)(vk.queue), "vkQueueWaitIdle");
}

void present(Vulkan& vk, VkExtent2D source, VkExtent2D canvas, VkRect2D viewport,
             const std::vector<SpriteRegion>& regions, const VkClearColorValue* clear)
{
    const auto index = beginFrame(vk);
    const auto command = vk.command;
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barrier.image = vk.texture;
    VK_CALL(vkCmdPipelineBarrier)(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &barrier);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {source.width, source.height, 1};
    VK_CALL(vkCmdCopyBufferToImage)(command, vk.upload, vk.texture, barrier.newLayout, 1, &copy);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VK_CALL(vkCmdPipelineBarrier)(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &barrier);

    barrier.srcAccessMask = 0;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.image = vk.images.at(index);
    VK_CALL(vkCmdPipelineBarrier)(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &barrier);

    // The atlas parts can overlap. Preserve the frame's draw order and the white clear.
    const auto afterWrite = [&] {
        VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        memory.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        memory.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        VK_CALL(vkCmdPipelineBarrier)(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                      0, 1, &memory, 0, nullptr, 0, nullptr);
    };
    if (clear) {
        VK_CALL(vkCmdClearColorImage)(command, barrier.image, barrier.newLayout, clear, 1,
                                      &barrier.subresourceRange);
        afterWrite();
    }
    const auto screenX = [&](uint32_t x) {
        return viewport.offset.x + int32_t(uint64_t(x) * viewport.extent.width / canvas.width);
    };
    const auto screenY = [&](uint32_t y) {
        return viewport.offset.y + int32_t(uint64_t(y) * viewport.extent.height / canvas.height);
    };
    for (const auto& rect : regions) {
        VkImageBlit blit{};
        blit.srcSubresource = blit.dstSubresource = copy.imageSubresource;
        blit.srcOffsets[0] = {int32_t(rect.sourceX), int32_t(rect.sourceY), 0};
        blit.srcOffsets[1] = {int32_t(rect.sourceX + rect.width), int32_t(rect.sourceY + rect.height), 1};
        if (rect.flipX) std::swap(blit.srcOffsets[0].x, blit.srcOffsets[1].x);
        if (rect.flipY) std::swap(blit.srcOffsets[0].y, blit.srcOffsets[1].y);
        blit.dstOffsets[0] = {screenX(rect.targetX), screenY(rect.targetY), 0};
        blit.dstOffsets[1] = {screenX(rect.targetX + rect.width), screenY(rect.targetY + rect.height), 1};
        if (blit.dstOffsets[0].x == blit.dstOffsets[1].x || blit.dstOffsets[0].y == blit.dstOffsets[1].y)
            continue;
        VK_CALL(vkCmdBlitImage)(command, vk.texture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               barrier.image, barrier.newLayout, 1, &blit, VK_FILTER_NEAREST);
        afterWrite();
    }

    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = barrier.newLayout;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VK_CALL(vkCmdPipelineBarrier)(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &barrier);
    finishFrame(vk, index, VK_PIPELINE_STAGE_TRANSFER_BIT);
}

struct CityTexture {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet descriptor = VK_NULL_HANDLE;
    TextureBaseFormat baseFormat = TextureBaseFormat::rgba;
    bool enabled = true;
};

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

struct CityFragmentConstants {
    std::array<float, 4> tintAndCutoff;
    float brightness;
    uint32_t materialMode = 0;
    float diffuseAlpha = 1;
    uint32_t stageState = 0;
};

// OG-237: city.frag stageState bit for GL_FOG (setBasicRenderStates from flags40 & 0x10).
constexpr uint32_t cityFogStageBit = 64u;
// The stageState bits cityFragment derives from the material; the draw paths add the texture bits.
constexpr uint32_t cityMaterialStageBits = 48u | cityFogStageBit;

CityFragmentConstants cityFragment(const CitySurface& surface, float brightness,
                                   const RetailMaterialState* replacement = nullptr)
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

using CityTextureBinding = std::tuple<std::string, std::string,
    CityTextureTransform, CityTextureTransform>;
CityTextureBinding cityTextureBinding(const CitySurface& surface)
{
    return {surface.texture, surface.additionalTextures.empty() ? std::string{} : surface.additionalTextures[0],
            surface.textureTransforms[0], surface.textureTransforms[1]};
}
using CityUvConstants = std::array<std::array<float, 4>, 4>;
CityUvConstants cityUvConstants(const CityTextureTransform& first, const CityTextureTransform& second)
{
    return {{{first[0], first[1], first[2], 0}, {first[3], first[4], first[5], 0},
             {second[0], second[1], second[2], 0}, {second[3], second[4], second[5], 0}}};
}

struct CityVehicleEffect {
    CityScene scene;
    CityAnimationClip clip{};
    size_t node = 0;
    std::optional<RetailParticleSystem> simulation; // original irr::ps port (OG-152)
    double clockMs = 0;                              // OnAnimate timeMs source (integer ms)
    std::array<float, 16> world{};                   // node AbsoluteTransformation
    std::vector<CityParticle> particles;             // city billboard view of simulation
    std::string texture;
    uint32_t firstVertex = 0;
    float elapsedMs = 0;
    CitySurface surface{};
};

constexpr int skipArtworkWidth = 90;
constexpr int skipWidth = 180;
constexpr int skipHeight = 74;
constexpr int skipLeft = 480 - skipWidth;

// OG-138 validation instrumentation: per-frame CPU recording time, GPU render-pass time
// (timestamp queries) and optional framebuffer dumps selected by OPENGANGSTAR_FRAME_DUMP
// ("<directory>|<presentCity index>,<index>..."). None of it changes what is drawn.
struct CityFrameProbe {
    VkQueryPool timestamps = VK_NULL_HANDLE;
    double timestampPeriodNs = 0;
    bool timestampsValid = false;
    std::vector<double> cpuMs, gpuMs;
    uint32_t presented = 0;
    bool configured = false;
    std::string dumpDirectory;
    std::set<uint32_t> dumpFrames;
    VkBuffer readback = VK_NULL_HANDLE;
    VkDeviceMemory readbackMemory = VK_NULL_HANDLE;
    VkDeviceSize readbackSize = 0;
};

// OG-179: the script commands one cinematic run has executed: its MoveTo(Player) placements and
// (OG-232) its MissionOver. A script command runs once, also while the run's clock stays on or
// past its time (a dialogue hold, the frames after the command). A new run is another scene, or
// the same scene with its clock restarted.
struct CityCinematicRun {
    const void* scene = nullptr;
    double lastMs = 0;
    std::set<const void*> applied;
    void frame(const void* run, double elapsedMs)
    {
        if (run != scene || elapsedMs < lastMs) applied.clear();
        scene = run;
        lastMs = elapsedMs;
    }
    bool first(const CityCinematicPlacement& cue) { return applied.insert(&cue).second; }
    // command: the scene field that holds the command's time (missionOverMs and the route copies).
    bool firstCommand(const void* command) { return applied.insert(command).second; }
};

struct CityRender;

// OG-294: the production mission car's Vehicle explosion stage (RetailVehicleExplosionStage, the one
// RetailVehicle::explode / postExplosion share): Vehicle +900 / +901 and the car's loadExplosion
// 0x309045 animator. updateCityMissionCarExplosion drives it; Vehicle +901 of the car
// (bindRetailScriptWorld's travel.vehicleExplosionFinished, WaitKilled 0x33a526) is its byte.
// postExplosion's callees: Vehicle::immobilize 0x30a230 through the production CityPlayerCarHost, and
// Vehicle::hideWheels 0x3090b0 as wheelsHidden, which presentCity applies to the car's wheel vertices.
// OG-323: also the car's RetailStageExplodeHost, the callees of Vehicle::explode 0x3130a1 both production
// callers (the timer and RetailMissionHooks::explodeVehicle) reach through explodeCityMissionCar.
struct CityMissionCarExplosion final : RetailVehicleExplosionStage::Host, RetailStageExplodeHost {
    CityMissionCarExplosion(CityRender& owner, std::string name, std::shared_ptr<RetailColladaAnimator> animator)
        : city(owner), vehicle(std::move(name)), stage(std::move(animator), *this) {}
    void immobilize() override;
    void hideWheels() override { wheelsHidden = true; }
    bool exploding() override { return stage.state().exploding; }
    bool owns(RetailStageExplodeCallee) override;
    void call(RetailStageExplodeCallee) override;

    CityRender& city;
    const std::string vehicle; // the opening vehicle actor this car is
    RetailVehicleExplosionStage stage;
    bool exploded = false;     // CityVehiclePose::exploded seen (the stage's explode call)
    bool wheelsHidden = false; // Vehicle::hideWheels 0x3090b0
    double deviceMs = 0;       // the scene's OnAnimate time over the frames since Vehicle::Load
};

struct CityRender {
    explicit CityRender(Vulkan& context) : context(context) {}
    CityRender(const CityRender&) = delete;
    CityRender& operator=(const CityRender&) = delete;
    ~CityRender()
    {
        // OG-162: the world unload's WantedLevelManager::clean 0x342ad5 (detach 22/16/19).
        if (wantedHost) wanted.manager().clean(*wantedHost);
        auto& vk = context;
        VK_CALL(vkDeviceWaitIdle)(vk.device);
        if (probe.timestamps) VK_CALL(vkDestroyQueryPool)(vk.device, probe.timestamps, nullptr);
        if (probe.readback) VK_CALL(vkDestroyBuffer)(vk.device, probe.readback, nullptr);
        if (probe.readbackMemory) VK_CALL(vkFreeMemory)(vk.device, probe.readbackMemory, nullptr);
        for (size_t mode = 1; mode < materialPipelines.size(); ++mode)
            for (auto handle : materialPipelines[mode])
                if (handle) VK_CALL(vkDestroyPipeline)(vk.device, handle, nullptr);
        if (captionPipeline) VK_CALL(vkDestroyPipeline)(vk.device, captionPipeline, nullptr);
        if (skyPipeline) VK_CALL(vkDestroyPipeline)(vk.device, skyPipeline, nullptr);
        if (sunGlowPipeline) VK_CALL(vkDestroyPipeline)(vk.device, sunGlowPipeline, nullptr);
        if (vehicleExteriorPipeline) VK_CALL(vkDestroyPipeline)(vk.device, vehicleExteriorPipeline, nullptr);
        if (pipeline) VK_CALL(vkDestroyPipeline)(vk.device, pipeline, nullptr);
        if (layout) VK_CALL(vkDestroyPipelineLayout)(vk.device, layout, nullptr);
        if (uvBuffer) VK_CALL(vkDestroyBuffer)(vk.device, uvBuffer, nullptr);
        if (uvMemory) VK_CALL(vkFreeMemory)(vk.device, uvMemory, nullptr);
        if (texturePool) VK_CALL(vkDestroyDescriptorPool)(vk.device, texturePool, nullptr);
        if (textureLayout) VK_CALL(vkDestroyDescriptorSetLayout)(vk.device, textureLayout, nullptr);
        if (sampler) VK_CALL(vkDestroySampler)(vk.device, sampler, nullptr);
        if (districtSampler) VK_CALL(vkDestroySampler)(vk.device, districtSampler, nullptr);
        if (minimapSampler) VK_CALL(vkDestroySampler)(vk.device, minimapSampler, nullptr);
        const auto destroyTexture = [&](const CityTexture& texture) {
            if (texture.view) VK_CALL(vkDestroyImageView)(vk.device, texture.view, nullptr);
            if (texture.image) VK_CALL(vkDestroyImage)(vk.device, texture.image, nullptr);
            if (texture.memory) VK_CALL(vkFreeMemory)(vk.device, texture.memory, nullptr);
        };
        for (const auto& entry : textures) destroyTexture(entry.second);
        for (const auto& caption : captions) destroyTexture(caption);
        for (const auto& entry : portraits) destroyTexture(entry.second);
        for (const auto& frame : failureTextures) destroyTexture(frame);
        for (const auto& title : missionTitles) {
            for (const auto& frame : title.textures) destroyTexture(frame);
        }
        destroyTexture(hummerTutorial);
        destroyTexture(repairTutorial);
        destroyTexture(repairPaymentPrompt);
        destroyTexture(basketballTutorial);
        destroyTexture(weaponShopTutorial);
        for (const auto& texture : weaponShopInventory) destroyTexture(texture);
        for (const auto& texture : weaponShopConfirmation) destroyTexture(texture);
        destroyTexture(weaponShopInsufficientCash);
        for (const auto& gauge : statusGauges)
            for (const auto& texture : gauge.layers) destroyTexture(texture);
        for (const auto& texture : wantedStars) destroyTexture(texture);
        for (const auto& texture : cashGlyphs) destroyTexture(texture);
        destroyTexture(failureTitle);
        destroyTexture(menuTextLayer);
        for (const auto& texture : missionRewardCash) destroyTexture(texture);
        for (const auto& frame : missionRewardFrames) destroyTexture(frame);
        for (const auto& frame : hudMessageFrames) destroyTexture(frame.texture);
        for (const auto& frame : spyGaugeFrames) destroyTexture(frame.texture);
        destroyTexture(failurePrompt);
        destroyTexture(cinematicBars);
        destroyTexture(cinematicSkip);
        for (const auto& layer : minimapTextures) destroyTexture(layer);
        for (const auto& layer : minimapCheckpointTextures) destroyTexture(layer);
        for (auto frame : frames) VK_CALL(vkDestroyFramebuffer)(vk.device, frame, nullptr);
        for (auto view : colorViews) VK_CALL(vkDestroyImageView)(vk.device, view, nullptr);
        if (renderPass) VK_CALL(vkDestroyRenderPass)(vk.device, renderPass, nullptr);
        if (depthView) VK_CALL(vkDestroyImageView)(vk.device, depthView, nullptr);
        if (depth) VK_CALL(vkDestroyImage)(vk.device, depth, nullptr);
        if (depthMemory) VK_CALL(vkFreeMemory)(vk.device, depthMemory, nullptr);
        if (geometry) VK_CALL(vkDestroyBuffer)(vk.device, geometry, nullptr);
        if (geometryMemory) VK_CALL(vkFreeMemory)(vk.device, geometryMemory, nullptr);
        if (batchIndexBuffer) VK_CALL(vkDestroyBuffer)(vk.device, batchIndexBuffer, nullptr);
        if (batchIndexMemory) VK_CALL(vkFreeMemory)(vk.device, batchIndexMemory, nullptr);
        if (actorBuffer) VK_CALL(vkDestroyBuffer)(vk.device, actorBuffer, nullptr);
        if (actorMemory) VK_CALL(vkFreeMemory)(vk.device, actorMemory, nullptr);
    }

    Vulkan& context;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipeline captionPipeline = VK_NULL_HANDLE;
    VkPipeline vehicleExteriorPipeline = VK_NULL_HANDLE;
    std::array<std::array<VkPipeline, 2>, 26> materialPipelines{};
    VkImage depth = VK_NULL_HANDLE;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkDeviceMemory depthMemory = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;
    VkBuffer geometry = VK_NULL_HANDLE;
    VkDeviceMemory geometryMemory = VK_NULL_HANDLE;
    VkDeviceSize indexOffset = 0;
    uint32_t indexCount = 0;
    uint32_t captionVertex = 0;
    uint32_t weaponShopInventoryVertex = 0;
    uint32_t cinematicBarsVertex = 0;
    uint32_t cinematicSkipVertex = 0;
    uint32_t failureTitleVertex = 0;
    uint32_t failurePromptVertex = 0;
    uint32_t routeArrowVertex = 0;
    VkSampler sampler = VK_NULL_HANDLE;
    VkSampler districtSampler = VK_NULL_HANDLE;
    VkSampler minimapSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout textureLayout = VK_NULL_HANDLE;
    VkDescriptorPool texturePool = VK_NULL_HANDLE;
    std::map<std::string, CityTexture> textures;
    struct Binding { VkDescriptorSet descriptor = VK_NULL_HANDLE; VkDeviceSize offset = 0; };
    std::map<CityTextureBinding, Binding> materialBindings;
    VkBuffer uvBuffer = VK_NULL_HANDLE;
    VkDeviceMemory uvMemory = VK_NULL_HANDLE;
    std::vector<CityTexture> captions;
    std::map<int32_t, CityTexture> portraits;
    std::vector<CityTexture> failureTextures;
    struct HudAnimation {
        std::vector<CityTexture> textures;
        std::vector<uint32_t> frameEnds;
    };
    std::array<HudAnimation, 13> missionTitles;
    size_t missionTitleIndex = 0;
    std::optional<double> nextMissionFadeMs;
    CityTexture hummerTutorial;
    bool postLcIntroFinished = false;
    bool postLcAmbushFinished = false;
    std::optional<RetailScriptExecution> postLcWalkScript;
    std::optional<RetailScriptExecution> postLcFightScript;
    std::optional<RetailScriptExecution> taggedFightScript;
    const CityMissionCinematic* taggedFightNextScene = nullptr;
    std::optional<RetailScriptExecution> postBasketballEscapeScript, repairDriveScript, deliveryScript;
    CityTexture repairTutorial;
    std::optional<RetailScriptExecution> elToroDestinationScript, elToroDriveScript;
    std::optional<RetailScriptExecution> vanProtectionScript, vanHandshakeScript, vanPoliceWaitScript, vanPoliceEscapeScript;
    bool script32Unlocked = false;
    bool script36Travel = false;
    bool script36SecondFight = false;
    std::optional<CityMissionCinematic> script36Debrief;
    std::optional<RetailScriptExecution> script36PickupScript;
    double script36PickupMs = 0;
    std::optional<RetailScriptExecution> script20RetreatScript;
    // OG-293: LevelObject +0x14 (the highlight node; showHighlight 0x316d09 icon 0 shows it, -1 hides it)
    // and +4 bit 0x20 (ScriptManager::displayOnMinimap 0x33e975) of the playback objects a WaitEscape
    // program (scripts 20, 25, 26, 29) marked. An object without an entry has the state its kill tag
    // gave it (NPC::tagForKill 0x2fd661 shows both). Kept only while one of those programs runs.
    struct EscapeMarks { bool highlight = false, minimap = false; };
    std::map<std::string, EscapeMarks, std::less<>> escapeMarks;
    std::optional<RetailScriptExecution> missionCarDriveScript;
    std::optional<double> missionCarDriveMarker, script19ReturnMarker;
    bool missionCarDriveObjectiveActive = false, script19FightObjectiveActive = false;
    std::optional<double> script19FightFadeMs;
    struct SpawnPose {
        CityPlayerPose motion;
        std::array<float, 3> rotation;
        int32_t groupType, objectType;
        CityPedestrianWalk walk;
        CityAmbientDrive drive;
        bool pursuing = false;
    };
    std::optional<CitySpawnScheduler> spawnScheduler;
    std::vector<CitySpawnMesh> spawnMeshes;
    std::vector<std::optional<SpawnPose>> spawnPoses;
    // OG-332: each SpawnPoint car metatype as the player's car (loadCitySpawnCars: its Structs::Car record and
    // the player's car clips), its CityActor appended to opening.actors after prepareCityView (no opening
    // surface or skin range refers to it: the spawn slot's mesh draws the car).
    struct SpawnCar {
        size_t actor;
        std::optional<CityAnimationClip> seated;
        std::optional<std::array<CityVehicleCharacterClips, 2>> clips;
    };
    std::map<uint8_t, SpawnCar> spawnCars;
    // OG-332: the SpawnPoint car that is the CityPlayback car (the player entered it), and the playback car
    // binding it replaced. While bound, the slot's SpawnPose follows CityPlayback::vehicle.
    struct SpawnPlaybackCar {
        size_t slot, actor;
        std::optional<size_t> previousActor;
        std::optional<CityAnimationClip> previousSeated;
        std::optional<std::array<CityVehicleCharacterClips, 2>> previousClips;
        CityTerrain::VehicleFootprint previousFootprint;
    };
    std::optional<SpawnPlaybackCar> spawnPlaybackCar;
    // OG-332 / OG-345: libc lrand48's one stream (the application-lifetime RetailRandom48 gameRandom48 in
    // presentImages, seeded at Application::Init), drawn by PlayerTest, the camera shake (camera.random) and the
    // pedestrian walk (PhysicAttributes::GetNextRandomPos 0x31d026). SpawnPoint draws irr::os::Randomizer instead.
    RetailRandom48* random48 = nullptr;
    RetailWantedState wanted;
    // OG-162: the production RetailWantedHost of `wanted` (CityWantedHost) and CHudManager +164
    // WantedMeter(huds.bsprite, 1) (retail_hud.h), whose STAR_01..05 / EMPTY frames are drawn with
    // the wantedStars textures.
    std::unique_ptr<RetailWantedHost> wantedHost;
    std::optional<RetailHudWantedMeter> wantedMeter;
    std::array<int32_t, 5> wantedStarFrames{-1, -1, -1, -1, -1};
    int32_t wantedEmptyFrame = -1;
    bool vanEnteredForEscape = false, vanEscapeCleared = false;
    double vanProtectionMs = 0;
    std::optional<RetailScriptExecution> vanAcquisitionScript, vanDriveScript, vanReentryScript;
    std::optional<double> vanDriveMarker;
    unsigned vanDriveLeg = 0;
    std::optional<double> elToroDestinationMarker, elToroDriveMarker;
    bool repairTutorialVisible = false;
    enum class RepairShop { inactive, approach, entrance, confirm, repairing };
    RepairShop repairShop = RepairShop::inactive;
    CityTexture repairPaymentPrompt;
    int32_t repairQuote = 0;
    double repairElapsedMs = 0;
    CityTexture basketballTutorial;
    std::optional<RetailScriptExecution> basketballRouteScript, postBasketballRouteScript, postBasketballVehicleScript;
    std::optional<double> basketballMarker, postBasketballMarker, repairDriveMarker, repairShopMarker, deliveryMarker;
    bool basketballTutorialVisible = false;
    bool locoCooperPending = false;
    std::optional<CityVehiclePose> locoCooper;
    std::optional<RetailScriptExecution> locoCooperScript;
    bool cooperRemovalPending = false;
    // OG-320: hummerRemovalPending is the mission car's LevelObject +4 bit 0x400 (Release, Script case 23);
    // GS3DStuff::checkForDespawn (cityReleasedCarCheck) decides its despawn, which hummerRemovalReady applies
    // at the next update. LevelObject::enable clears the bit (the script Enable sites reset both).
    bool hummerRemovalPending = false;
    bool hummerRemovalReady = false;
    // OG-320: Vehicle +240 of each named level car (Vehicle::Load 0x310078: Structs::Vehicle +72 of its level
    // record), read by GS3DStuff::checkForDespawn 0x2dd290.
    std::map<std::string, int32_t, std::less<>> levelVehicleKind240;
    std::optional<CityVehicleGeometry> cooperGeometry;
    std::optional<CityTerrain::VehicleFootprint> cooperFootprint;
    std::optional<size_t> cooperActor;
    std::vector<CityVertex> cooperVertices;
    std::optional<RetailScriptExecution> locoGuardScript;
    // OG-261: script 26 command 32 WaitKilled(LocoGuard_00) 0x33a526: showHighlight(guard, 0) and
    // displayOnMinimap(guard, true) while it lives, showHighlight(-1) / displayOnMinimap(false) when dead.
    bool locoGuardMarked = false;
    struct WalkingMarker { size_t index; double startMs; };
    std::optional<WalkingMarker> postLcWalkMarker;
    std::optional<double> postLcTailMs;
    std::optional<double> hummerArrivalFadeMs;
    CityTexture weaponShopTutorial;
    std::array<CityTexture, 2> weaponShopInventory;
    std::array<CityTexture, 2> weaponShopConfirmation;
    CityTexture weaponShopInsufficientCash;
    struct StatusGauge {
        std::array<CityTexture, 3> layers;
        std::array<uint32_t, 3> vertices{};
        uint32_t fillWidth = 0;
    };
    std::array<StatusGauge, statusGaugeCount> statusGauges;
    std::array<CityTexture, 5> wantedStars;
    std::array<uint32_t, 5> wantedStarVertices{};
    RetailHealthBlink healthBlink;
    std::array<CityTexture, retailCashCharacters.size()> cashGlyphs;
    std::array<uint32_t, retailCashCharacters.size()> cashGlyphVertices{}, cashGlyphWidths{};
    RetailLanguage cashLanguage = RetailLanguage::english;
    int32_t displayedCash = -1;
    std::string cashLabel;
    // OG-147: the slot-9 completion text (Mission::end's message172 request) of each title.
    // OG-150: the menu runtime in game (newmenu.swf with every widget hidden). MenuManager text
    // slot 9 (message172, Mission::end) goes to its setText, and its Texts clip is drawn as one
    // layer after the HUD.
    std::unique_ptr<MenuRuntime> menu;
    // The slot 2, 9 and 11 requests last given to MenuManager::setText.
    std::array<std::optional<RetailHudText>, 3> menuSlots;
    std::optional<bool> menuDialogArrow;   // the dialogArrow visibility last given to the menu
    CityTexture menuTextLayer;
    bool menuTextLayerVisible = false;
    // OG-123: CHudManager::message172 (retail_hud Message port), fed by scriptMissionText.hud. Its
    // draw2d paints whole huds.bsprite frames at (0, 0); each frame is uploaded as a full-screen layer.
    struct HudSpriteFrame {
        int32_t frame = -1;
        CityTexture texture;
    };
    std::optional<RetailSprite> hudSprite;
    RetailHudMessage hudMessage{9, 12, 14};
    uint32_t hudMessageRequests = 0;
    uint32_t hudMessageClears = 0;   // OG-147: Message::clearMessage calls already presented
    double hudMessageStepMs = 0;
    std::vector<HudSpriteFrame> hudMessageFrames;
    uint32_t hudMessageVertex = 0;
    // OG-264: the application CHudManager over hudSprite. Production reaches its +152 SpyGauge only
    // (RetailSpyGaugeHud: playback.missionConditions and the Script VM sites bind it, bindCitySpyGauge);
    // the other components are still CityRender's own (wantedMeter, hudMessage, statusGauges: OG-264
    // notes). SpyGauge::draw2d's PaintFrame frames (frame, the three backgrounds, overlay, cursor) are
    // full-screen layers drawn at their commands' x, like hudMessageFrames.
    std::optional<RetailHud> hud;
    std::vector<HudSpriteFrame> spyGaugeFrames;
    // OG-147: the MISSION_END steps of huds.bsprite (Reward animation 13, one texture per AFrame)
    // and the rasterised Cash::SetCash amount of each title's reward.
    std::vector<CityTexture> missionRewardFrames;
    std::array<CityTexture, 13> missionRewardCash;
    size_t missionRewardIndex = 0; // the title whose PlayerTest::addCash the reward shows
    CityTexture failureTitle;
    CityTexture failurePrompt;
    std::vector<uint32_t> failureFrameEnds;
    int32_t retailFrameRate = 30;
    bool restoreVehicleGeometry = false;
    bool failureAnimationFinished(double elapsedMs) const
    {
        return failureFrameEnds.empty() || elapsedMs * retailFrameRate / 2000 + 0.5 >= failureFrameEnds.back();
    }
    CityTexture cinematicBars;
    CityTexture cinematicSkip;
    bool skipArmed = false;
    // OG-124: 0 MINIMAP_BG, 1 the map, 2 MINIMAP_PLAYER, 3 MINIMAP_NORTH.
    std::array<CityTexture, 4> minimapTextures;
    std::array<uint32_t, 4> minimapVertices{};
    // OG-124: the original MiniMap with the Map and TargetMarker singletons it writes.
    std::optional<RetailMiniMap> retailMinimap;
    RetailMapState retailMap;
    RetailTargetMarker retailTargetMarker;
    int32_t minimapCheckpointIcon = -1;
    std::array<float, 2> minimapCenter{};
    bool minimapReported = false;
    std::vector<CityTexture> minimapCheckpointTextures;
    std::vector<uint32_t> minimapCheckpointVertices;
    std::vector<RetailMinimapStep> minimapCheckpointAnimation;
    enum class MinimapTarget { walkingCheckpoint, vehicle, payphone, fightActor, nextMission, nextVehicle, hummerRoute, postLcWalk, basketball, postBasketball, repairDrive, repairShop, delivery, elToroDestination, elToroDrive, vanDrive, missionCarDrive, script19Return };
    std::optional<MinimapTarget> lastMinimapTarget;
    bool trackOpeningVehicle = false;
    double minimapTargetStartMs = 0;
    uint32_t minimapWidth = 0, minimapHeight = 0;
    float minimapHalfWidth = 0, minimapHalfHeight = 0;
    std::array<float, 2> minimapMarkerLimits{};
    std::vector<CitySurface> surfaces;
    // OG-138: surfaces [0, districtSurfaceCount) are the placed static city, drawn only through
    // the compiled batch grid. Batch surfaces carry the batch materials; their per-frame u16
    // index lists live in batchIndexBuffer (one region per batch, persistently mapped).
    size_t districtSurfaceCount = 0;
    std::unique_ptr<CityStaticBatches> staticBatches;
    // OG-172: actors whose state lives in RetailActorScene, drawn each frame through the city
    // material pipelines from retailActorSceneDrawList (ACTOR_RENDERING.md). Production adds
    // none yet: no production owner constructs a RetailActorScene before the session world load
    // (OG-151), so every current actor stays on city_view's path (CityOpening/CitySkinRange).
    struct RetailActorDraw {
        std::shared_ptr<RetailActorScene> scene;
        std::shared_ptr<RetailActorDeformationPipeline> deformation;
        std::shared_ptr<const RetailMaterialRendererRegistry> registry;
    };
    std::vector<RetailActorDraw> retailActors;
    RetailActorDrawList actorFrame; // This frame's combined lists; queued draws point into it.
    VkBuffer actorBuffer = VK_NULL_HANDLE; // Host-visible vertices then 32-bit indices.
    VkDeviceMemory actorMemory = VK_NULL_HANDLE;
    VkDeviceSize actorCapacity = 0;
    VkBuffer batchIndexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory batchIndexMemory = VK_NULL_HANDLE;
    uint16_t* batchIndices = nullptr;
    uint32_t batchTick = 0;
    std::chrono::steady_clock::time_point batchClock = std::chrono::steady_clock::now();
    struct StaticFrameRecord {
        uint64_t drawListDigest = 0, renderableDigest = 0;
        uint64_t billboardDigest = 0; // OG-383: CityStaticBatches::Frame::billboardDigest
        size_t billboardDraws = 0;
        size_t registrations = 0, draws = 0, indices = 0, renderables = 0, animatedBillboards = 0;
        std::array<uint32_t, 10> cameraBits{}; // eye, target, aspect, fov, near, far
    };
    std::optional<StaticFrameRecord> firstStaticFrame;
    StaticFrameRecord lastStaticFrame;
    std::optional<RetailAchievementState> achievements;
    std::optional<size_t> checkpointFirstSurface;
    std::optional<size_t> payphoneFirstSurface;
    std::optional<size_t> vehicleObjectiveFirstSurface;
    std::optional<size_t> nextMissionFirstSurface;
    std::optional<size_t> hummerRouteFirstSurface;
    std::optional<size_t> weaponShopDriveFirstSurface;
    std::optional<size_t> weaponShopApproachFirstSurface;
    std::optional<size_t> weaponShopEntranceFirstSurface;
    std::optional<size_t> returnToLcFirstSurface;
    std::optional<size_t> postLcDriveFirstSurface, cooperNextDriveFirstSurface, basketballFirstSurface, postBasketballFirstSurface, repairDriveFirstSurface, repairShopFirstSurface, deliveryFirstSurface, elToroFirstSurface, elToroDestinationFirstSurface, elToroDriveFirstSurface, vanDriveFirstSurface, vanSecondDriveFirstSurface, vanThirdDriveFirstSurface, vanFourthDriveFirstSurface, script19DriveFirstSurface, script19ReturnFirstSurface, script20DriveFirstSurface, script32FirstSurface, script33FirstSurface, script33DriveFirstSurface, script33RaceFirstSurface;
    std::array<std::optional<size_t>, 2> script33UnlockedFirstSurfaces;
    std::optional<size_t> script36TravelFirstSurface, script37FirstSurface;
    std::array<std::optional<size_t>, 3> postLcWalkFirstSurfaces;
    std::vector<CitySkinRange> skins;
    std::vector<CityVertex> vertices;
    std::vector<CityVertex> vehicleVertices;
    std::vector<CityNodePlacement> vehicleNodes;
    std::vector<CityVehicleLightMesh> vehicleLights;
    // OG-132: the car-light materials' original diffuse alpha tracks (one per light effect).
    std::vector<CityColorAnimationTrack> vehicleLightTracks;
    // OG-132: CustomSkyBoxSceneNode (step 7) and the step-8 sun glow (retail_sky.h, SKY.md).
    std::optional<RetailSkyBox> sky;
    RetailSkyTextureState skyTextureState;
    RetailSceneMatrix skyAbsolute = retailSceneIdentity;
    RetailBillboardPoint sunAnchor{};
    uint32_t skyFirstVertex = 0;
    CitySurface skySurface{};
    std::optional<RetailSunGlow> sunGlow;
    uint32_t sunGlowFirstVertex = 0;
    // OG-237: the driver fog after GS3DStuff::load step 12 (RetailVideoDriverFog, OG-191; FOG.md);
    // the city pipelines take its GL start, end and color as specialization constants.
    std::optional<RetailVideoDriverFog> fog;
    CitySurface sunGlowSurface{};
    VkPipeline skyPipeline = VK_NULL_HANDLE, sunGlowPipeline = VK_NULL_HANDLE;
    std::array<CityVehicleEffect, 3> vehicleEffects;
    std::vector<CityWheelRange> wheels;
    std::vector<CityVehicleMorphRange> vehicleMorphs;
    std::optional<CityVehicleGeometry> nextVehicleGeometry, postBasketballVehicleGeometry, vanGeometry, lincolnGeometry, raceRivalGeometry, pickupGeometry;
    std::optional<size_t> raceRivalActor;
    std::vector<CityVertex> raceRivalVertices;
    std::optional<CityTerrain::VehicleFootprint> vanFootprint, lincolnFootprint, pickupFootprint;
    std::optional<CityTerrain::VehicleFootprint> nextVehicleFootprint, postBasketballVehicleFootprint;
    std::array<std::vector<CityCheckpointMesh>, 37> checkpointMeshes;
    // OG-147: the Checkpoint level object of each marker (LevelObject +4 bit 2: shown), updated by
    // Checkpoint::Update while the marker is enabled.
    std::array<RetailCheckpoint, 37> checkpointMarkers;
    uint32_t vehicleFirstVertex = 0;
    CityTerrain terrain;
    CityOpening opening{};
    std::optional<CityStartupPlayback> startup;
    std::optional<CityPayphonePlayback> payphoneCinematic;
    std::optional<CityPayphonePlayback> postFightCinematic;
    const CityMissionCinematic* activeMissionCinematic = nullptr;
    std::map<const CityMissionCinematic*, size_t> missionCaptionBases;
    // OG-115: retail level records the Script VM reads (categories, metatypes, checkpoint data).
    std::optional<RetailScriptObjectIndex> scriptObjects;
    // OG-115: the one Mission's message/objective state and the one PlayerTest's +312/+368, shared
    // by every script execution (the original singletons).
    RetailMissionTextState scriptMissionText;
    // OG-147: the one Mission (ScriptManager::loadMissions over Missions.gmap) and its host, the
    // ScriptManager::update statements that reach it, the intro animation, the MenuManager text
    // slots, CHudManager::reward (+180, Reward(huds, 13)) and the Revive in progress (MISSIONS.md).
    RetailMission mission{scriptMissionText};
    RetailMissionManager missionManager;
    std::optional<RetailMissionClock> missionClock;
    RetailMissionIntro missionIntro;
    RetailMenuTexts menuTexts;
    std::array<const CityMissionTitle*, 13> missionTitleSources{};
    std::unique_ptr<RetailMissionHost> missionHost;
    RetailMissionManagerHost* missionManagerHost = nullptr; // the same CityMissionHost object
    RetailMissionConditionSlots missionConditionSlots{playback.missionConditions};
    // OG-149: Mission::failureCount already presented as a production failure (frame tail).
    int32_t missionFailuresPresented = 0;
    struct MissionDraw {            // what this frame's Mission::draw issued
        std::optional<uint8_t> rectangleAlpha; // draw2DRectangle(SColor(alpha, 0, 0, 0), screen)
        std::optional<int32_t> introFrame;     // introAnimation.Draw's AFrame
    } missionDraw;
    bool missionScreenPressed = false; // ScriptManager::checkScreenPress of the current game update
    bool scriptInCutscene = false;     // ScriptManager::bIsInCutscene (store)
    bool touchScreenInputs = true;     // CameraManager::touchScreenInputs (store)
    bool hudVisible = true;            // CHudManager::isVisible (store)
    bool weaponSwitchLocked = false;   // PlayerTest weapon-switch lock (store)
    bool playerDeathFailure = false;   // PlayerTest flags240 0x4000 as production detects death
    RetailReward reward{13};
    RetailAnimObject rewardAnimation;  // Reward::animation over huds.bsprite
    struct HudCash {                   // a Cash widget: SetCash/GetCash and show/hide
        int32_t amount = 0;
        bool visible = false;
    } rewardCash, reviveCash;
    std::unique_ptr<RetailRewardHost> rewardHost;
    std::optional<RetailRevive> revive;
    std::unique_ptr<RetailReviveHost> reviveHost;
    std::array<RetailAnimObject, 2> reviveAnimations; // Revive::cashLost, Revive::cashRemaining
    // Host callees without a production backend, by original callee (MISSIONS.md lists them).
    std::map<std::string, uint32_t, std::less<>> missionUnboundCalls;
    RetailPlayerScriptState scriptPlayer;
    // OG-181: Factions::s_factions, the ONE production table (the Script VM's setFactionAsEnemy
    // and its NPC +424 reads bind it at every script site, bindRetailScriptWorld).
    RetailFactions factions;
    // OG-140: the one PlayerTest's car-interaction state (+372), fed by the native door animation.
    RetailPlayer scriptPlayerCar;
    RetailPlayerDoorFeed scriptPlayerDoorFeed;
    std::unique_ptr<RetailPlayerHost> scriptPlayerCarHost;
    // OG-320: PlayerTest +316 (unknown316, setLastUsedVehicle 0x301ebd): the last car the player drove. Only
    // the PlayerTest constructor and Respawn (with a vehicle) clear it; leaving a car keeps it.
    RetailPlayerObjectWord scriptPlayerLastUsedVehicle;
    // OG-294: CColladaDatabase over the retail resources (Vehicle::loadExplosion's constructAnimator)
    // and the current mission car's explosion stage.
    std::optional<RetailColladaAnimatorDatabase> animatorDatabase;
    std::unique_ptr<CityMissionCarExplosion> missionCarExplosion;
    // OG-255: the RetailPlayer object words of the production car interaction. Its objects are the
    // opening actors, known here by name: word i + 1 is scriptPlayerObjectNames[i]. This name interning
    // is the opening playback's stand-in (no LevelObjects here), not the session's identity store: a
    // recorded consolidation target with the session Player hosts (port/build/reviews/OG-255/notes.md).
    std::vector<std::string> scriptPlayerObjectNames;
    // OG-306: LevelObject::loadHighlights 0x316a85 (GS3DStuff::load step 11, "./Highlights.array"): the
    // SceneNodeManager pools of the highlight scenes (CGameFactory constructions) and LevelObject::
    // s_highlights / s_highlightsIcons. Loaded with the city.
    struct LevelObjectHighlights {
        explicit LevelObjectHighlights(RetailColladaAnimatorDatabase& animators, FileSystemBase& files)
            : gameFactory(files, animators, RetailColladaSceneFactory::Kind::gameFactory), pools(graph, timer) {}
        RetailActorGraph graph;
        RetailDeviceTimer timer;
        RetailColladaSceneFactory gameFactory;
        RetailScenePoolManager pools;
        RetailLevelObjectHighlights tables;
    };
    std::unique_ptr<LevelObjectHighlights> levelObjectHighlights;
    // OG-306: the LevelObject words WaitKilled (87) writes on the production mission car (+44 icon, +20
    // highlight, +4 bit 0x20 and its MiniMap registration), kept for the car they were written on.
    std::string missionCarMarksVehicle;
    RetailMissionCarMarks missionCarMarks;
    bool scriptPlayerCinematic = false; // ScriptManager::isInCinematic as the frame loop knows it
    CityCinematicRun payphoneTeleports, missionCommands; // OG-179, OG-232
    std::optional<RetailScriptExecution> nextMissionScript;
    std::optional<RetailScriptExecution> hummerRouteScript;
    bool hummerTutorialVisible = false;
    std::optional<double> hummerRouteMarker;
    const CityMissionCinematic* pendingHummerCinematic = nullptr;
    bool weaponShopDrive = false;
    bool returningToLc = false;
    std::optional<double> returnToLcFadeMs;
    bool weaponShopApproach = false;
    bool weaponShopUnlocked = false;
    bool weaponShopTutorialVisible = false;
    bool weaponShopOpen = false;
    bool weaponShopConfirmPurchase = false;
    bool weaponShopPurchaseDenied = false;
    std::array<uint32_t, 2> weaponShopServicePrices{};
    size_t weaponShopSelection = 0;
    std::optional<double> nextMissionMarker;
    std::optional<double> payphoneGameplayMs;
    std::optional<double> payphoneRevealMs;
    std::optional<RetailScriptExecution> payphoneLockScript;
    const CityCinematicPlacement* payphoneLockTarget = nullptr;
    const CityCinematicPlacement* payphoneLockMarker = nullptr;
    bool payphoneTargetLocked = false;
    std::unique_ptr<RetailAudio> audio;
    std::unique_ptr<RadioPlayback> radio;
    size_t nextAudio = 0;
    bool fireSoundActive = false;
    std::chrono::steady_clock::time_point lastTick;
    CityPlayback playback;
    // OG-148: the world's CameraManager (CAMERA.md). cityCameraLoad runs once the world exists;
    // stepCityCamera performs each frame's CameraManager::update before updateVisibility.
    CityCameraWorld camera;
    CityCameraTimeline openingCameraTimeline, sceneCameraTimeline;
    bool cameraLoaded = false;
    bool cameraUpdating = false;     // set by the first gameplay-loop frame (GS3DStuff::update)
    double cameraElapsedMs = 0;      // the frame's elapsed time, consumed by the next update
    std::vector<CityScriptCamera> startupCameraCommands;  // the last startup frame's VM commands
    bool cameraDragHeld = false;     // a drag touch is down (cityCameraTouch since the release)
    std::vector<VkImageView> colorViews;
    std::vector<VkFramebuffer> frames;
    CityFrameProbe probe;
};

VkImageView imageView(const Vulkan& vk, VkImage image, VkFormat format, VkImageAspectFlags aspect,
                      uint32_t mipLevels = 1)
{
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = image;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = format;
    info.subresourceRange = {aspect, 0, mipLevels, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    check(VK_CALL(vkCreateImageView)(vk.device, &info, nullptr, &view), "vkCreateImageView");
    return view;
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
    check(VK_CALL(vkQueueSubmit)(vk.queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit (city texture)");
    check(VK_CALL(vkQueueWaitIdle)(vk.queue), "vkQueueWaitIdle (city texture)");
}

void drawHighlightedCaption(HDC dc, const std::wstring& text, const std::vector<bool>& highlighted,
                             int width, int height)
{
    TEXTMETRICW metrics{};
    if (!GetTextMetricsW(dc, &metrics)) throw std::runtime_error("Could not measure retail caption text.");
    struct Line { size_t first, length; };
    std::vector<Line> lines;
    const int limit = width - 24;
    for (size_t first = 0; first < text.size();) {
        const auto newline = text.find(L'\n', first);
        const auto end = newline == std::wstring::npos ? text.size() : newline;
        if (end == first) {
            lines.push_back({first++, 0});
            continue;
        }
        int fit = 0;
        SIZE extent{};
        if (!GetTextExtentExPointW(dc, text.data() + first, static_cast<int>(end - first), limit,
                                   &fit, nullptr, &extent))
            throw std::runtime_error("Could not wrap retail caption text.");
        size_t stop = first + std::max(1, fit);
        if (stop < end) {
            const auto space = text.rfind(L' ', stop);
            if (space != std::wstring::npos && space > first) stop = space;
        }
        lines.push_back({first, stop - first});
        first = stop;
        while (first < end && text[first] == L' ') ++first;
        if (first == newline) ++first;
    }
    const auto lineHeight = static_cast<int>(metrics.tmHeight);
    int y = std::max(0, (height - static_cast<int>(lines.size()) * lineHeight) / 2);
    for (const auto& line : lines) {
        if (line.length) {
            SIZE extent{};
            std::vector<int> advances(line.length);
            if (!GetTextExtentExPointW(dc, text.data() + line.first, static_cast<int>(line.length),
                                       width, nullptr, advances.data(), &extent))
                throw std::runtime_error("Could not position retail caption text.");
            const int left = (width - extent.cx) / 2;
            size_t start = 0;
            while (start < line.length) {
                const bool yellow = highlighted[line.first + start];
                size_t end = start + 1;
                while (end < line.length && highlighted[line.first + end] == yellow) ++end;
                SetTextColor(dc, yellow ? RGB(255, 255, 51) : RGB(255, 255, 255));
                TextOutW(dc, left + (start ? advances[start - 1] : 0), y,
                         text.data() + line.first + start, static_cast<int>(end - start));
                start = end;
            }
        }
        y += lineHeight;
    }
}

void writeCityTextureDescriptor(CityRender& city, const CityTexture& texture, VkSampler sampler);

void allocateCityTextureDescriptor(CityRender& city, CityTexture& texture, VkDescriptorPool pool, VkSampler sampler)
{
    auto& vk = city.context;
    VkDescriptorSetAllocateInfo descriptor{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    descriptor.descriptorPool = pool;
    descriptor.descriptorSetCount = 1;
    descriptor.pSetLayouts = &city.textureLayout;
    check(VK_CALL(vkAllocateDescriptorSets)(vk.device, &descriptor, &texture.descriptor), "vkAllocateDescriptorSets");
    writeCityTextureDescriptor(city, texture, sampler);
}

void writeCityTextureDescriptor(CityRender& city, const CityTexture& texture, VkSampler sampler)
{
    auto& vk = city.context;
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

// The port's raster for the captions no ported widget lays out (the tutorials, the failure screen,
// the skip button and the shop and repair panels; the dialogue, objective and title texts are
// MenuManager slots). Its text is StringManager output (retailStringSheetText): the colour tags
// <font color="#FFFF33"> and </font> select yellow, "&nbsp;" is U+00A0 and the auto line feed
// (byte 17, a zero-width break opportunity) is dropped. A newline character comes only from the
// port's own panel layouts; StringManager drops the "\n" escape like the original.
Image rasterCaption(const CityDialogue& dialogue, bool title = false,
                    int width = 432, int height = 68, const wchar_t* retailFace = nullptr,
                    bool transparent = false)
{
    static constexpr std::string_view fontOpen = "<font color=\"#FFFF33\">";
    static constexpr std::string_view fontClose = "</font>";
    static constexpr std::string_view nbsp = "&nbsp;";
    const auto line = dialogue.speaker.empty() ? dialogue.text : dialogue.speaker + ": " + dialogue.text;
    std::string plain;
    std::vector<bool> yellowBytes;
    bool yellow = false;
    for (size_t i = 0; i < line.size();) {
        const auto at = [&](std::string_view token) { return line.compare(i, token.size(), token) == 0; };
        if (at(fontOpen) || at(fontClose)) {
            yellow = at(fontOpen);
            i += yellow ? fontOpen.size() : fontClose.size();
        } else if (at(nbsp)) {
            plain += "\xc2\xa0";
            yellowBytes.insert(yellowBytes.end(), 2, yellow);
            i += nbsp.size();
        } else if (line[i] == retailAutoLineFeed) {
            ++i;
        } else {
            plain += line[i++];
            yellowBytes.push_back(yellow);
        }
    }
    std::wstring text;
    std::vector<bool> highlighted;
    for (size_t i = 0; i < plain.size();) {
        const auto lead = static_cast<unsigned char>(plain[i]);
        const size_t units = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        wchar_t encoded[2]{};
        const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, plain.data() + i,
                                               static_cast<int>(std::min(units, plain.size() - i)), encoded, 2);
        if (!count) throw std::runtime_error("Invalid retail caption encoding.");
        text.append(encoded, static_cast<size_t>(count));
        highlighted.insert(highlighted.end(), static_cast<size_t>(count), yellowBytes[i]);
        i += units;
    }
    const auto length = static_cast<int>(text.size());
    Image image{static_cast<uint32_t>(width), static_cast<uint32_t>(height),
                std::vector<uint32_t>(static_cast<size_t>(width) * height)};
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    struct Raster {
        HDC dc = CreateCompatibleDC(nullptr);
        HBITMAP bitmap = nullptr;
        HFONT font = nullptr;
        ~Raster() {
            if (dc) DeleteDC(dc);
            if (bitmap) DeleteObject(bitmap);
            if (font) DeleteObject(font);
        }
    } raster;
    void* pixels = nullptr;
    raster.bitmap = CreateDIBSection(raster.dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    raster.font = CreateFontW(title ? -28 : -16, 0, 0, 0, retailFace ? FW_NORMAL : FW_SEMIBOLD,
                              FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                              DEFAULT_PITCH, retailFace ? retailFace : L"Segoe UI");
    if (!raster.dc || !raster.bitmap || !raster.font)
        throw std::runtime_error("Could not allocate the retail dialogue caption.");
    SelectObject(raster.dc, raster.bitmap);
    SelectObject(raster.dc, raster.font);
    if (retailFace) {
        wchar_t selected[LF_FACESIZE]{};
        auto visibleText = text;
        visibleText.erase(std::remove_if(visibleText.begin(), visibleText.end(), [](wchar_t code) {
            return code == L'\n' || code == L'\r' || code == L'\t';
        }), visibleText.end());
        std::vector<WORD> glyphs(visibleText.size());
        if (!GetTextFaceW(raster.dc, LF_FACESIZE, selected) || _wcsicmp(selected, retailFace) != 0 ||
            (!visibleText.empty() && GetGlyphIndicesW(raster.dc, visibleText.data(), static_cast<int>(visibleText.size()),
                glyphs.data(), GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR) ||
            std::find(glyphs.begin(), glyphs.end(), 0xffff) != glyphs.end())
            throw std::runtime_error("Could not select all retail caption glyphs.");
    }
    std::memset(pixels, 0, image.bgra.size() * sizeof(uint32_t));
    SetTextColor(raster.dc, RGB(255, 255, 255));
    SetBkMode(raster.dc, TRANSPARENT);
    RECT bounds{12, 0, width - 12, height};
    const auto flags = DT_CENTER | DT_WORDBREAK | DT_NOPREFIX;
    if (std::find(highlighted.begin(), highlighted.end(), true) != highlighted.end()) {
        drawHighlightedCaption(raster.dc, text, highlighted, width, height);
    } else {
        const auto textHeight = DrawTextW(raster.dc, text.data(), length, &bounds, flags | DT_CALCRECT);
        bounds = {12, std::max(0, (height - textHeight) / 2), width - 12, height};
        DrawTextW(raster.dc, text.data(), length, &bounds, flags);
    }
    GdiFlush();
    const auto* textPixels = static_cast<const uint32_t*>(pixels);
    for (size_t i = 0; i < image.bgra.size(); ++i) {
        const auto level = (textPixels[i] >> 16) & 255;
        const auto alpha = title || transparent ? level : 176u + level * 79u / 255u;
        auto pixel = alpha << 24;
        if (alpha)
            for (unsigned channel = 0; channel < 24; channel += 8)
                pixel |= (((textPixels[i] >> channel) & 255u) * 255u / alpha) << channel;
        image.bgra[i] = pixel;
    }
    return image;
}

// IParticleSystem::init: the effect restarts with its original seed and no particles.
void resetVehicleEffect(CityVehicleEffect& effect)
{
    if (effect.simulation) effect.simulation->init();
    effect.clockMs = 0;
    effect.particles.clear();
}

void prepareVehicleEffects(CityRender& city, FileSystemBase& assets, CityDrawData& draw)
{
    if (!city.opening.vehicleActor) return;
    // OG-393: the original's resource names (.rodata 0x41f6dc / 0x41f6f0, SceneNodeManager::findOrCreatePool;
    // 0x4271cc, Explosion::loadExplosion), which also key the effect libraries in the load's owner.
    constexpr std::array<const char*, 3> paths{"./p_smoke_00.bdae", "./p_fire_00.bdae", "./p_explosion_00.bdae"};
    if (!city.animatorDatabase)
        throw std::logic_error("Vehicle effect scenes without the load's CColladaDatabase resources.");
    for (size_t i = 0; i < paths.size(); ++i) {
        CityScene scene;
        try {
            scene = loadCityScene(assets, paths[i]);
        } catch (const std::runtime_error& error) {
            std::cerr << error.what() << '\n';
            continue;
        }
        auto texture = cityParticleTexture(scene);
        if (scene.particleEmitters.size() != 1 || texture.empty()) {
            std::cerr << "Could not bind particle scene " << paths[i] << '\n';
            continue;
        }
        if (scene.materials.size() != 1)
            throw std::runtime_error(std::string("Vehicle particle scene requires exactly one resolved material: ") + paths[i]);
        // OG-238: s_explosion's Explosion::loadExplosion flags (cityLoadExplosionMaterialFlags).
        // OG-263: the p_smoke_00 / p_fire_00 pool scenes get Vehicle::grabSceneNode's child flags for
        // the opening vehicle's first grab of its pooled scene (cityVehicleEffectChildFlags with no
        // later grab): no flag 16.
        auto& effectState = scene.materials.begin()->second.state;
        if (i == 2) cityLoadExplosionMaterialFlags(effectState);
        else cityVehicleEffectChildFlags(effectState, i == 0 ? CityVehicleEffectChild::smoke : CityVehicleEffectChild::fire, {});
        auto& emitter = scene.particleEmitters.front();
        const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(), [&](const CityNode& entry) {
            return std::find(entry.particleEmitters.begin(), entry.particleEmitters.end(), emitter.name) !=
                   entry.particleEmitters.end();
        });
        if (node == scene.nodes.end()) {
            std::cerr << "Could not locate emitter node in " << paths[i] << '\n';
            continue;
        }
        const auto track = emitter.tracks.find(CityParticleParameter::birthRate);
        if (!emitter.maxParticles || emitter.type > 2 || track == emitter.tracks.end() ||
            track->second.empty() || !track->second.back().timeMs ||
            emitter.maxParticles > (UINT32_MAX - draw.vertices.size()) / 6)
            throw std::runtime_error(std::string("Invalid city particle definition ") + paths[i]);
        auto& effect = city.vehicleEffects[i];
        effect.clip = readCityParticleClip(*city.animatorDatabase, scene); // OG-393: the load's one decode
        effect.node = static_cast<size_t>(node - scene.nodes.begin());
        effect.texture = std::move(texture);
        effect.firstVertex = static_cast<uint32_t>(draw.vertices.size());
        effect.surface.texture = effect.texture;
        effect.surface.tintAndCutoff = {1, 1, 1, -2};
        effect.surface.materialMode = cityParticleMaterialMode(scene.materials.begin()->second.mode);
        effect.surface.additionalTextures = scene.materials.begin()->second.additionalTextures;
        effect.surface.textureTransforms = scene.materials.begin()->second.textureTransforms;
        if (!cityMaterialModeSupported(effect.surface.materialMode))
            throw std::runtime_error(std::string("Unsupported particle material mode in ") + paths[i]);
        effect.surface.firstIndex = effect.firstVertex; // Nonindexed particle vertex range.
        effect.surface.node = std::make_shared<CitySurfaceNode>();
        draw.vertices.resize(draw.vertices.size() + size_t(emitter.maxParticles) * 6);
        effect.scene = std::move(scene);
        effect.simulation.emplace(cityParticleSystem(effect.scene));
    }
}

// OG-132: GS3DStuff::load steps 4, 7 and 8. sunNode is the city's "sun_dummy-node" (its
// getPosition is the SNode translation); the sky box and the sun glow are camera-relative and
// are posed every frame (updateCitySky). Both get vertex and index ranges in the city buffers.
void prepareCitySky(CityRender& city, FileSystemBase& assets, CityDrawData& draw)
{
    const auto scene = loadCityScene(assets, "santa_monica.bdae");
    const auto sun = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                                  [](const CityNode& node) { return node.name == retailSunNodeUid; });
    if (sun == scene.nodes.end()) throw std::runtime_error("santa_monica.bdae has no sun_dummy-node.");
    city.sunAnchor = sun->translation;
    // Opaque texture identities: 1 = backgroundTex.tga, 2 = add-sun.tga, 3 = add-glow.tga.
    city.sky.emplace(1, city.skyTextureState, 2, city.sunAnchor);
    city.skyAbsolute = retailSkyBoxRelative();
    city.skyFirstVertex = static_cast<uint32_t>(draw.vertices.size());
    draw.vertices.resize(draw.vertices.size() + retailSkyBoxVertexCount);
    city.skySurface.firstIndex = static_cast<uint32_t>(draw.indices.size());
    city.skySurface.indexCount = static_cast<uint32_t>(city.sky->indices().size());
    for (auto index : city.sky->indices()) draw.indices.push_back(city.skyFirstVertex + index);
    city.skySurface.texture = "backgroundTex.tga";
    city.skySurface.material = city.sky->material().state;
    city.skySurface.primaryStreamPresent = true; // S3DVertex color, EVT_STANDARD
    city.skySurface.node = std::make_shared<CitySurfaceNode>();

    city.sunGlow = retailCreateSunGlow(3, city.sunAnchor);
    city.sunGlowFirstVertex = static_cast<uint32_t>(draw.vertices.size());
    draw.vertices.resize(draw.vertices.size() + 4);
    city.sunGlowSurface.firstIndex = static_cast<uint32_t>(draw.indices.size());
    city.sunGlowSurface.indexCount = 6;
    for (auto index : city.sunGlow->billboard.indices()) draw.indices.push_back(city.sunGlowFirstVertex + index);
    city.sunGlowSurface.texture = "add-glow.tga";
    city.sunGlowSurface.materialMode = CityMaterialMode::additive; // trans_add, type 13
    city.sunGlowSurface.material = city.sunGlow->billboard.material().state;
    city.sunGlowSurface.primaryStreamPresent = true;
    city.sunGlowSurface.node = std::make_shared<CitySurfaceNode>();
    city.sunGlowSurface.node->renderingLayer = city.sunGlow->renderingLayer;
}

CityVertex citySkyVertex(const RetailBillboardVertex& source, const std::array<float, 3>& position)
{
    CityVertex vertex{position, source.texture};
    vertex.color = retailMaterialRgba(source.color);
    vertex.normal = source.normal;
    return vertex;
}

// Per frame: CustomSkyBoxSceneNode::render 0x2f9591 (world = absolute with the camera's
// absolute position as translation; the hidden sky-box sun is updated, not drawn) and the sun
// glow's ISceneNode::updateAbsolutePosition under the parentless camera plus
// CBillboardSceneNode::render 0x252759. The vertices are transformed by that world matrix here.
void updateCitySky(CityRender& city, const CityCameraPose& pose)
{
    if (!city.sky) return;
    RetailSkyBox::RenderInput in;
    in.absolute = city.skyAbsolute;
    in.cameraPosition = pose.eye;
    in.cameraTarget = pose.target;
    in.cameraUp = {0, 0, 1};
    for (size_t i = 0; i < 3; ++i) in.cameraAbsolute[12 + i] = pose.eye[i];
    in.anchorPosition = city.sunAnchor;
    const auto result = city.sky->render(in);
    const auto& m = result.world;
    for (size_t i = 0; i < city.sky->vertices().size(); ++i) {
        const auto& p = city.sky->vertices()[i].position;
        const std::array<float, 3> world{m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12],
                                         m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
                                         m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
        city.vertices[city.skyFirstVertex + i] = citySkyVertex(city.sky->vertices()[i], world);
    }
    auto& glow = *city.sunGlow;
    const auto absolute = retailCameraChildAbsolute(in.cameraAbsolute, glow.position);
    RetailIrrBillboard::RenderInput billboard;
    billboard.position = {absolute[12], absolute[13], absolute[14]};
    billboard.cameraPosition = pose.eye;
    billboard.cameraTarget = pose.target;
    billboard.cameraUp = {0, 0, 1};
    glow.billboard.render(billboard);
    city.sunGlowSurface.node->origin = billboard.position;
    for (size_t i = 0; i < 4; ++i)
        city.vertices[city.sunGlowFirstVertex + i] =
            citySkyVertex(glow.billboard.vertices()[i], glow.billboard.vertices()[i].position);
}

void updateVehicleEffects(CityRender& city, double deltaMs)
{
    if (!city.playback.vehicle) return;
    const auto& vehicle = *city.playback.vehicle;
    const auto& actor = city.opening.actors[*city.opening.vehicleActor];
    const auto damage = vehicle.damageEffect();
    const auto anchor = cityVehicleSmokeFrame(actor, vehicle);
    const std::array active{anchor.has_value() && damage != CityVehiclePose::DamageEffect::none,
                            anchor.has_value() && damage == CityVehiclePose::DamageEffect::fire, vehicle.exploded};
    const auto ms = static_cast<float>(std::clamp(deltaMs, 0., 50.));
    for (size_t i = 0; i < active.size(); ++i) {
        auto& effect = city.vehicleEffects[i];
        if (effect.texture.empty()) continue;
        const bool burst = i == 2;
        if (active[i]) effect.elapsedMs += ms;
        const auto duration = static_cast<float>(effect.clip.durationMs);
        if (!burst && effect.elapsedMs >= duration) effect.elapsedMs = std::fmod(effect.elapsedMs, duration);
        const auto animation = std::min(effect.elapsedMs, duration);
        const bool emit = active[i] && (!burst || animation < duration);
        const CityParticleFrame vehicleRoot{vehicle.position};
        const auto frame = cityParticleFrame(effect.scene, effect.node, effect.clip, animation,
                                             burst ? vehicleRoot : anchor.value_or(vehicleRoot));
        effect.surface.node->origin = frame.origin;
        effect.world = cityParticleWorld(frame);
        // The original track takes integer ms (CAnimationTrack::applyValue(int, ...), OG-160).
        effect.simulation->settings.birthRate =
            emit ? cityParticleBirthRate(effect.scene.particleEmitters.front(), static_cast<int32_t>(animation)) : 0.f;
        // collada::CParticleSystemSceneNode::OnAnimate 0x2a7189: update((float)timeMs / 1000).
        effect.clockMs += ms;
        effect.simulation->worldMatrix = &effect.world;
        effect.simulation->onAnimate(static_cast<uint32_t>(effect.clockMs));
        effect.particles = cityParticles(*effect.simulation);
        if (!active[i]) effect.elapsedMs = 0;
    }
}

// OG-264: Application::GetInstance()->GetHudManager() as the condition objects of CityPlayback::
// missionConditions reach it: CityRender::hud. Run when the HUD is created and after every rebuild of
// city.playback (the binding is a pointer into this CityRender).
void bindCitySpyGauge(CityRender& city)
{
    if (!city.hud) throw std::logic_error("CityPlayback::missionConditions bound before CHudManager was loaded.");
    city.playback.missionConditions.bindSpyGauge(&*city.hud);
}

// CHudManager +152 SpyGauge flag 1: shown by a StayBetween / DriveWell ctor, hidden by its destructor.
bool citySpyGaugeShown(const CityRender& city) { return city.hud && city.hud->spyGauge.isVisible(); }

void prepareCityTextures(CityRender& city, FileSystemBase& assets, const CityDrawData& draw,
                         const RetailMinimapAssets* minimap, const RetailStatusHud* statusHud,
                         RetailLanguage language)
{
    auto& vk = city.context;
    const auto reserveMaterial = [&](const CitySurface& surface) {
        city.textures.try_emplace(surface.texture);
        const auto second = surface.additionalTextures.empty() ? std::string{} : surface.additionalTextures[0];
        if (!second.empty()) city.textures.try_emplace(second);
        if (!second.empty() || surface.textureTransforms[0] != cityIdentityTextureTransform ||
            surface.textureTransforms[1] != cityIdentityTextureTransform)
            city.materialBindings.try_emplace(cityTextureBinding(surface));
    };
    for (const auto& surface : draw.surfaces) reserveMaterial(surface);
    for (const auto& effect : city.vehicleEffects) reserveMaterial(effect.surface);
    if (city.sky) {
        reserveMaterial(city.skySurface);
        reserveMaterial(city.sunGlowSurface);
    }
    if (city.opening.payphone) city.textures.try_emplace("");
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
    const auto& checkpoint = city.opening.checkpoint;
    const auto tutorialCount = (checkpoint ? 2 : 0) + (city.opening.payphone ? 2 : 0);
    const auto* payphoneLines = city.opening.payphone ? &city.opening.payphone->cinematicDialogue : nullptr;
    const auto payphoneCount = payphoneLines ? payphoneLines->size() : 0;
    const auto* postFightLines = city.opening.payphone ? &city.opening.payphone->postFight.dialogue : nullptr;
    const auto postFightCount = postFightLines ? postFightLines->size() : 0;
    const auto* missionLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->cinematic.dialogue : nullptr;
    const auto missionLineCount = missionLines ? missionLines->size() : 0;
    const auto* pierLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->pierCinematic.dialogue : nullptr;
    const auto pierLineCount = pierLines ? pierLines->size() : 0;
    const auto* shopLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->weaponShopCinematic.dialogue : nullptr;
    const auto shopLineCount = shopLines ? shopLines->size() : 0;
    const auto* closingLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->lcClosingCinematic.dialogue : nullptr;
    const auto closingLineCount = closingLines ? closingLines->size() : 0;
    const auto* postLcLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->postLcIntro.dialogue : nullptr;
    const auto postLcLineCount = postLcLines ? postLcLines->size() : 0;
    const auto* ambushLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->postLcAmbush.dialogue : nullptr;
    const auto ambushLineCount = ambushLines ? ambushLines->size() : 0;
    const auto* confrontationLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->postLcConfrontation.dialogue : nullptr;
    const auto confrontationLineCount = confrontationLines ? confrontationLines->size() : 0;
    const auto* phoneLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->postLcPhone.dialogue : nullptr;
    const auto phoneLineCount = phoneLines ? phoneLines->size() : 0;
    const auto* fightIntroLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->postLcFightIntro.dialogue : nullptr;
    const auto fightIntroLineCount = fightIntroLines ? fightIntroLines->size() : 0;
    const auto* locoNextLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->locoNextIntro.dialogue : nullptr;
    const auto locoNextLineCount = locoNextLines ? locoNextLines->size() : 0;
    const auto* cooperLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->locoCooperIntro.dialogue : nullptr;
    const auto cooperLineCount = cooperLines ? cooperLines->size() : 0;
    const auto* cooperNextLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->cooperNextIntro.dialogue : nullptr;
    const auto cooperNextLineCount = cooperNextLines ? cooperNextLines->size() : 0;
    const auto* cooperArrivalLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->cooperNextArrival.dialogue : nullptr;
    const auto cooperArrivalLineCount = cooperArrivalLines ? cooperArrivalLines->size() : 0;
    const auto* cooperClosingLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->cooperNextClosing.dialogue : nullptr;
    const auto cooperClosingLineCount = cooperClosingLines ? cooperClosingLines->size() : 0;
    const auto* brawlNextLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->brawlNextIntro.dialogue : nullptr;
    const auto brawlNextLineCount = brawlNextLines ? brawlNextLines->size() : 0;
    const auto* basketballLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->basketballArrival.dialogue : nullptr;
    const auto basketballLineCount = basketballLines ? basketballLines->size() : 0;
    const auto* basketballClosingLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->basketballClosing.dialogue : nullptr;
    const auto basketballClosingLineCount = basketballClosingLines ? basketballClosingLines->size() : 0;
    const auto* postBasketballLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->postBasketballIntro.dialogue : nullptr;
    const auto postBasketballLineCount = postBasketballLines ? postBasketballLines->size() : 0;
    const auto* ambush29Lines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->postBasketballAmbush.dialogue : nullptr;
    const auto ambush29LineCount = ambush29Lines ? ambush29Lines->size() : 0;
    const auto* briefing29Lines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->postBasketballBriefing.dialogue : nullptr;
    const auto briefing29LineCount = briefing29Lines ? briefing29Lines->size() : 0;
    const auto* repairArrivalLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->repairArrival.dialogue : nullptr;
    const auto repairArrivalLineCount = repairArrivalLines ? repairArrivalLines->size() : 0;
    const auto* deliveryLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->deliveryClosing.dialogue : nullptr;
    const auto deliveryLineCount = deliveryLines ? deliveryLines->size() : 0;
    const auto* elToroLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->elToroIntro.dialogue : nullptr;
    const auto elToroLineCount = elToroLines ? elToroLines->size() : 0;
    const auto* elToroArrivalLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->elToroArrival.dialogue : nullptr;
    const auto elToroArrivalLineCount = elToroArrivalLines ? elToroArrivalLines->size() : 0;
    const auto* elToroInterludeLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->elToroInterlude.dialogue : nullptr;
    const auto elToroInterludeLineCount = elToroInterludeLines ? elToroInterludeLines->size() : 0;
    const auto* elToroDepartureLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->elToroDeparture.dialogue : nullptr;
    const auto elToroDepartureLineCount = elToroDepartureLines ? elToroDepartureLines->size() : 0;
    const auto* elToroClosingLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->elToroClosing.dialogue : nullptr;
    const auto elToroClosingLineCount = elToroClosingLines ? elToroClosingLines->size() : 0;
    const auto* vanIntroLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanMissionIntro.dialogue : nullptr;
    const auto vanIntroLineCount = vanIntroLines ? vanIntroLines->size() : 0;
    const auto* vanBriefingLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanBriefing.dialogue : nullptr;
    const auto vanBriefingLineCount = vanBriefingLines ? vanBriefingLines->size() : 0;
    const auto* vanArrivalLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanArrival.dialogue : nullptr;
    const auto vanArrivalLineCount = vanArrivalLines ? vanArrivalLines->size() : 0;
    const auto* vanReentryLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanReentryBriefing.dialogue : nullptr;
    const auto vanReentryLineCount = vanReentryLines ? vanReentryLines->size() : 0;
    const auto* vanSecondArrivalLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanSecondArrival.dialogue : nullptr;
    const auto vanSecondArrivalLineCount = vanSecondArrivalLines ? vanSecondArrivalLines->size() : 0;
    const auto* vanHandshakeLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanHandshake.dialogue : nullptr;
    const auto vanHandshakeLineCount = vanHandshakeLines ? vanHandshakeLines->size() : 0;
    const auto* vanHandshakeBriefingLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanHandshakeBriefing.dialogue : nullptr;
    const auto vanHandshakeBriefingLineCount = vanHandshakeBriefingLines ? vanHandshakeBriefingLines->size() : 0;
    const auto* vanPoliceLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanPoliceReveal.dialogue : nullptr;
    const auto vanPoliceLineCount = vanPoliceLines ? vanPoliceLines->size() : 0;
    const auto* vanEscapeLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanEscapeDebrief.dialogue : nullptr;
    const auto vanEscapeLineCount = vanEscapeLines ? vanEscapeLines->size() : 0;
    const auto* vanFourthArrivalLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanFourthArrival.dialogue : nullptr;
    const auto vanFourthArrivalLineCount = vanFourthArrivalLines ? vanFourthArrivalLines->size() : 0;
    const auto* vanClosingLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->vanClosing.dialogue : nullptr;
    const auto vanClosingLineCount = vanClosingLines ? vanClosingLines->size() : 0;
    const auto* script19Lines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script19Intro.dialogue : nullptr;
    const auto script19LineCount = script19Lines ? script19Lines->size() : 0;
    const auto* script19ArrivalLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script19Arrival.dialogue : nullptr;
    const auto script19ArrivalLineCount = script19ArrivalLines ? script19ArrivalLines->size() : 0;
    const auto* script19InterludeLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script19Interlude.dialogue : nullptr;
    const auto script19InterludeLineCount = script19InterludeLines ? script19InterludeLines->size() : 0;
    const auto* script19SecondDebriefLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script19SecondDebrief.dialogue : nullptr;
    const auto script19SecondDebriefLineCount = script19SecondDebriefLines ? script19SecondDebriefLines->size() : 0;
    const auto* script19ClosingLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script19Closing.dialogue : nullptr;
    const auto script19ClosingLineCount = script19ClosingLines ? script19ClosingLines->size() : 0;
    const auto* script20Lines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script20Intro.dialogue : nullptr;
    const auto script20LineCount = script20Lines ? script20Lines->size() : 0;
    const auto* script20ArrivalLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script20Arrival.dialogue : nullptr;
    const auto script20ArrivalLineCount = script20ArrivalLines ? script20ArrivalLines->size() : 0;
    const auto* script20InterludeLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script20Interlude.dialogue : nullptr;
    const auto script20InterludeLineCount = script20InterludeLines ? script20InterludeLines->size() : 0;
    const auto* script20RetreatLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script20Retreat.dialogue : nullptr;
    const auto script20RetreatLineCount = script20RetreatLines ? script20RetreatLines->size() : 0;
    const auto* script20ClosingLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script20Closing.dialogue : nullptr;
    const auto script20ClosingLineCount = script20ClosingLines ? script20ClosingLines->size() : 0;
    const auto* script32Lines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script32Intro.dialogue : nullptr;
    const auto script32LineCount = script32Lines ? script32Lines->size() : 0;
    const auto* script33Lines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script33Intro.dialogue : nullptr;
    const auto script33LineCount = script33Lines ? script33Lines->size() : 0;
    const auto* script33ClosingLines = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->script33Closing.dialogue : nullptr;
    const auto script33ClosingLineCount = script33ClosingLines ? script33ClosingLines->size() : 0;
    const auto* route36 = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &*city.opening.payphone->postFight.nextCheckpoint : nullptr;
    const auto* script36Lines = route36 ? &route36->script36Intro.dialogue : nullptr;
    const auto* script36ArrivalLines = route36 ? &route36->script36Arrival.dialogue : nullptr;
    const auto script36LineCount = script36Lines ? script36Lines->size() : 0;
    const auto script36ArrivalLineCount = script36ArrivalLines ? script36ArrivalLines->size() : 0;
    const auto* script36DebriefLines = route36 ? &route36->script36Debrief.dialogue : nullptr;
    const auto script36DebriefLineCount = script36DebriefLines ? script36DebriefLines->size() : 0;
    const auto* script36ReinforcementLines = route36 ? &route36->script36Reinforcements.dialogue : nullptr;
    const auto script36ReinforcementLineCount = script36ReinforcementLines ? script36ReinforcementLines->size() : 0;
    const auto* script36ClosingLines = route36 ? &route36->script36Closing.dialogue : nullptr;
    const auto script36ClosingLineCount = script36ClosingLines ? script36ClosingLines->size() : 0;
    for (const auto* lines : {cooperClosingLines, brawlNextLines, basketballLines, basketballClosingLines,
                             postBasketballLines, ambush29Lines, briefing29Lines, repairArrivalLines, deliveryLines, elToroLines, elToroArrivalLines, elToroInterludeLines, elToroDepartureLines, elToroClosingLines, vanIntroLines, vanBriefingLines, vanArrivalLines, vanReentryLines, vanSecondArrivalLines, vanHandshakeLines,
                             vanHandshakeBriefingLines, vanPoliceLines, vanEscapeLines, vanFourthArrivalLines, vanClosingLines, script19Lines, script19ArrivalLines, script19InterludeLines, script19SecondDebriefLines, script19ClosingLines, script20Lines, script20ArrivalLines, script20InterludeLines, script20RetreatLines, script20ClosingLines, script32Lines, script33Lines, script33ClosingLines, script36Lines, script36ArrivalLines, script36DebriefLines, script36ReinforcementLines, script36ClosingLines})
        if (lines)
            for (const auto& dialogue : *lines)
                if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (cooperArrivalLines)
        for (const auto& dialogue : *cooperArrivalLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (cooperNextLines)
        for (const auto& dialogue : *cooperNextLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (cooperLines)
        for (const auto& dialogue : *cooperLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (locoNextLines)
        for (const auto& dialogue : *locoNextLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (fightIntroLines)
        for (const auto& dialogue : *fightIntroLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (phoneLines)
        for (const auto& dialogue : *phoneLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (confrontationLines)
        for (const auto& dialogue : *confrontationLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    const bool hasBars = city.startup || !city.opening.dialogue.empty();
    for (const auto& dialogue : city.opening.dialogue)
        if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (payphoneLines)
        for (const auto& dialogue : *payphoneLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (postFightLines)
        for (const auto& dialogue : *postFightLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (missionLines)
        for (const auto& dialogue : *missionLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (pierLines)
        for (const auto& dialogue : *pierLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (shopLines)
        for (const auto& dialogue : *shopLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (closingLines)
        for (const auto& dialogue : *closingLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (postLcLines)
        for (const auto& dialogue : *postLcLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    if (ambushLines)
        for (const auto& dialogue : *ambushLines)
            if (dialogue.portrait >= 0) city.portraits.try_emplace(dialogue.portrait);
    std::vector<RetailSpriteRasterStep> failure;
    const auto* next = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &city.opening.payphone->postFight.nextCheckpoint->title : nullptr;
    const auto* nextMission = next ? &*city.opening.payphone->postFight.nextCheckpoint : nullptr;
    const std::array<const CityMissionTitle*, 13> titles{
        city.opening.missionTitle ? &*city.opening.missionTitle : nullptr, next,
        nextMission && nextMission->postLcTitle ? &*nextMission->postLcTitle : nullptr,
        nextMission && nextMission->locoNextTitle ? &*nextMission->locoNextTitle : nullptr,
        nextMission && nextMission->cooperNextTitle ? &*nextMission->cooperNextTitle : nullptr,
        nextMission && nextMission->brawlNextTitle ? &*nextMission->brawlNextTitle : nullptr,
        nextMission && nextMission->postBasketballTitle ? &*nextMission->postBasketballTitle : nullptr,
        nextMission && nextMission->elToroTitle ? &*nextMission->elToroTitle : nullptr,
        nextMission && nextMission->vanMissionTitle ? &*nextMission->vanMissionTitle : nullptr,
        nextMission && nextMission->script19Title ? &*nextMission->script19Title : nullptr,
        nextMission && nextMission->script20Title ? &*nextMission->script20Title : nullptr,
        nextMission && nextMission->script33Title ? &*nextMission->script33Title : nullptr,
        nextMission && nextMission->script36Title ? &*nextMission->script36Title : nullptr};
    std::array<std::vector<RetailSpriteRasterStep>, titles.size()> titleFrames;
    size_t titleTextures = 0;
    for (size_t i = 0; i < titles.size(); ++i) {
        const auto* title = titles[i];
        if (!title) continue;
        const std::unique_ptr<IFileStream> stream(assets.openResource(title->sprite.c_str()));
        if (!stream) throw std::runtime_error("Missing retail mission title sprite.");
        auto sprite = readRetailSprite(*stream);
        const auto& animation = sprite.animations.at(title->animation);
        titleFrames[i] = rasterRetailSpriteAnimation(assets, title->sprite, animation.name, 568, 320);
        if (titleFrames[i].empty()) throw std::runtime_error("Empty retail mission title animation.");
        // OG-147: the textures are drawn by AFrame index of Mission's intro animation, so the
        // rasterised steps must be that animation's AFrames (the first animation of its name).
        const auto named = std::find_if(sprite.animations.begin(), sprite.animations.end(),
                                        [&](const auto& entry) { return entry.name == animation.name; });
        if (size_t(named - sprite.animations.begin()) != title->animation || titleFrames[i].size() != animation.count)
            throw std::runtime_error("Retail mission title steps are not the intro animation's AFrames.");
        titleTextures += titleFrames[i].size();
        city.missionIntro.sprites.try_emplace(title->sprite, std::move(sprite));
    }
    city.missionTitleSources = titles;
    // ScriptManager::loadMissions: Mission::load over Missions.gmap (loadCityMissions, OG-119).
    city.mission.load(loadCityMissions(assets));
    const bool hasFailureTitle = city.opening.vehicleProtection &&
                                 !city.opening.vehicleProtection->failureTitle.empty();
    const bool hasFailurePrompt = city.opening.vehicleProtection &&
                                  !city.opening.vehicleProtection->failurePrompt.empty();
    if (city.opening.vehicleProtection) {
        try {
            failure = rasterRetailSpriteAnimation(assets, "cinematics_hud.bsprite", "FAILED", 480, 320);
        } catch (const std::runtime_error& error) {
            std::cerr << "Could not load retail mission failure animation. " << error.what() << '\n';
        }
    }
    const auto cashLabels = std::count_if(titles.begin(), titles.begin() + city.missionRewardCash.size(), [](const auto* title) {
        return title && title->cashReward > 0;
    });
    std::vector<RetailSpriteRasterStep> rewardFrames;
    if (cashLabels)
        rewardFrames = rasterRetailSpriteAnimation(assets, "huds.bsprite", "MISSION_END", 480, 320, true);
    // OG-123: message172's frames are the OBJECTIVE steps (60..65); OBJECTIVE_END reuses them.
    std::vector<RetailSpriteRasterStep> hudMessageSteps;
    std::vector<Image> spyGaugeImages; // OG-264: one per CityRender::spyGaugeFrames entry
    std::optional<Image> hudAtlas;
    {
        const std::unique_ptr<IFileStream> file(assets.openResource("huds.bsprite"));
        if (!file) throw std::runtime_error("Missing retail HUD sprite.");
        city.hudSprite = readRetailSprite(*file);
        const auto& sprite = *city.hudSprite;
        // OG-162: CHudManager +164 WantedMeter(sprite, 1), shown with the walking HUD at world
        // entry. Its stars paint the STAR_0n frames (wantedStars) and, blinking, the EMPTY frame.
        city.wantedMeter.emplace(sprite, retailHudComponent(hudWanted).args[0]);
        city.wantedMeter->show();
        // OG-264: CHudManager (Application +0x4c) and its +152 SpyGauge(sprite, 140, 141, 143, 109, 177).
        city.hud.emplace(sprite);
        bindCitySpyGauge(city);
        const auto& gauge = city.hud->spyGauge;
        for (const int32_t frame : {gauge.frame, gauge.spyFrame, gauge.driveWellFrame, gauge.driveBadFrame,
                                    gauge.overlayFrame, RetailHudSpyGauge::cursorFrame}) {
            if (frame < 0 || size_t(frame) >= sprite.frames.size())
                throw std::runtime_error("SpyGauge frame " + std::to_string(frame) + " is outside huds.bsprite.");
            city.spyGaugeFrames.push_back({frame, {}});
            // PaintFrame(frame, 0, 0, 0) on the 480x320 screen; draw2d's x translates the layer.
            Image layer{480, 320, std::vector<uint32_t>(size_t(480) * 320)};
            if (!hudAtlas) hudAtlas = loadRetailSpriteAtlas(assets, "huds.bsprite", sprite, true);
            paintRetailSpriteDraws(sprite, *hudAtlas, composeRetailSpriteFrame(sprite, size_t(frame)), layer);
            spyGaugeImages.push_back(std::move(layer));
        }
        const auto frameNamed = [&](const std::string& name) {
            const auto found = std::find_if(sprite.frames.begin(), sprite.frames.end(),
                                            [&](const RetailSpriteFrame& frame) { return frame.name == name; });
            if (found == sprite.frames.end()) throw std::runtime_error("Missing retail HUD frame " + name + ".");
            return static_cast<int32_t>(found - sprite.frames.begin());
        };
        for (size_t i = 0; i < city.wantedStarFrames.size(); ++i)
            city.wantedStarFrames[i] = frameNamed("STAR_0" + std::to_string(i + 1));
        city.wantedEmptyFrame = frameNamed("EMPTY");
        {
            // EMPTY paints one 1x1 module; it is drawn as nothing only while that module is clear.
            Image empty{8, 8, std::vector<uint32_t>(64)};
            paintRetailSpriteDraws(sprite, loadRetailSpriteAtlas(assets, "huds.bsprite", sprite, true),
                                   composeRetailSpriteFrame(sprite, static_cast<size_t>(city.wantedEmptyFrame)), empty);
            if (std::any_of(empty.bgra.begin(), empty.bgra.end(), [](uint32_t pixel) { return pixel >> 24; }))
                throw std::runtime_error("The retail EMPTY HUD frame paints visible pixels.");
        }
        const auto& message = sprite.animations.at(size_t(city.hudMessage.messageAnimation));
        const auto& closing = sprite.animations.at(size_t(city.hudMessage.defaultAnimation));
        if (message.name != "OBJECTIVE" || closing.name != "OBJECTIVE_END")
            throw std::runtime_error("Unexpected retail HUD message animations.");
        // OG-147: CHudManager::reward is Reward(huds, 13); its steps are the MISSION_END AFrames.
        if (sprite.animations.at(size_t(city.reward.rewardAnimation)).name != "MISSION_END" ||
            (!rewardFrames.empty() && rewardFrames.size() != sprite.animations[size_t(city.reward.rewardAnimation)].count))
            throw std::runtime_error("Unexpected retail HUD reward animation.");
        for (size_t i = 0; i < message.count; ++i)
            city.hudMessageFrames.push_back({sprite.animationFrames.at(message.first + i).frame, {}});
        for (size_t i = 0; i < size_t(message.count) + closing.count; ++i) {
            const auto& step = sprite.animationFrames.at(i < message.count ? message.first + i : closing.first + i - message.count);
            if (step.parameters.back() & 15) throw std::runtime_error("Unexpected flipped retail HUD message frame.");
            if (std::none_of(city.hudMessageFrames.begin(), city.hudMessageFrames.end(),
                             [&](const auto& frame) { return frame.frame == step.frame; }))
                throw std::runtime_error("OBJECTIVE_END uses a frame outside OBJECTIVE.");
        }
        hudMessageSteps = rasterRetailSpriteAnimation(assets, "huds.bsprite", "OBJECTIVE", 480, 320, true);
    }
    const auto count = static_cast<uint32_t>(city.textures.size() + city.materialBindings.size() + tutorialCount +
                                             (next ? 10 : 0) +
                                             (statusHud ? statusHud->gauges.size() * statusHud->gauges.front().layers.size() +
                                                          statusHud->cashGlyphs.size() + statusHud->wantedStars.size() : 0) +
                                             (hasBars ? 1 : 0) + (city.startup ? 1 : 0) +
                                             failure.size() + hasFailureTitle + hasFailurePrompt +
                                             rewardFrames.size() + cashLabels + 1 +
                                             hudMessageSteps.size() + spyGaugeImages.size() + titleTextures + city.portraits.size() +
                                             (minimap ? city.minimapTextures.size() + minimap->checkpointAnimation.size() : 0));
    const VkDescriptorPoolSize sizes[]{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count * 2},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = count;
    pool.poolSizeCount = std::size(sizes);
    pool.pPoolSizes = sizes;
    check(VK_CALL(vkCreateDescriptorPool)(vk.device, &pool, nullptr, &city.texturePool), "vkCreateDescriptorPool");

    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.maxLod = VK_LOD_CLAMP_NONE;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    check(VK_CALL(vkCreateSampler)(vk.device, &sampler, nullptr, &city.sampler), "vkCreateSampler");
    VkPhysicalDeviceProperties properties{};
    VK_CALL(vkGetPhysicalDeviceProperties)(vk.gpu, &properties);
    // GS3DStuff::loadCityPart sets the bias on each bound texture object.
    sampler.mipLodBias = -std::min(3.f, properties.limits.maxSamplerLodBias);
    check(VK_CALL(vkCreateSampler)(vk.device, &sampler, nullptr, &city.districtSampler),
          "vkCreateSampler (district)");
    sampler.mipLodBias = 0;
    if (minimap) {
        sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sampler.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
        check(VK_CALL(vkCreateSampler)(vk.device, &sampler, nullptr, &city.minimapSampler), "vkCreateSampler (minimap)");
    }
    const auto upload = [&](CityTexture& texture, const Image& pixels, VkSampler textureSampler = VK_NULL_HANDLE) {
        uploadCityTexture(vk, texture, pixels);
        allocateCityTextureDescriptor(city, texture, city.texturePool, textureSampler ? textureSampler : city.sampler);
    };
    std::set<std::string> districtTextures;
    const auto districtTexture = [&](const CitySurface& surface) {
        if (!surface.texture.empty()) districtTextures.insert(surface.texture);
        for (const auto& second : surface.additionalTextures)
            if (!second.empty()) districtTextures.insert(second);
    };
    for (size_t i = 0; i < draw.districtSurfaceCount; ++i) districtTexture(draw.surfaces[i]);
    if (city.staticBatches)
        for (size_t i = city.staticBatches->firstSurface(); i < city.staticBatches->endSurface(); ++i)
            districtTexture(draw.surfaces[i]);
    for (auto& [path, texture] : city.textures) {
        bool enabled = false;
        Image pixels{1, 1, {0xffffffff}};
        if (!path.empty()) {
            // Original updateExternalResources 0x2adb90 order, from the owning BRES.
            // The texture map is keyed by name, so the first decoded owner is used.
            const auto owners = cityImageOwners(path);
            auto loaded = loadCityBresTexture(assets, owners.empty() ? std::string_view{} : owners.front(), path, true);
            pixels = std::move(loaded.image);
            enabled = loaded.stageEnabled();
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
        upload(texture, pixels, districtTextures.count(path) ? city.districtSampler : city.sampler);
        texture.enabled = enabled;
    }
    for (auto& [key, binding] : city.materialBindings) {
        VkDescriptorSetAllocateInfo descriptor{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        descriptor.descriptorPool = city.texturePool;
        descriptor.descriptorSetCount = 1;
        descriptor.pSetLayouts = &city.textureLayout;
        check(VK_CALL(vkAllocateDescriptorSets)(vk.device, &descriptor, &binding.descriptor), "vkAllocateDescriptorSets (material)");
        const auto& first = std::get<0>(key);
        const auto& second = std::get<1>(key);
        const VkDescriptorImageInfo images[]{
            {districtTextures.count(first) ? city.districtSampler : city.sampler, city.textures.at(first).view,
             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {districtTextures.count(second) ? city.districtSampler : city.sampler, city.textures.at(second.empty() ? first : second).view,
             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
        const VkDescriptorBufferInfo matrix{city.uvBuffer, binding.offset, sizeof(CityUvConstants)};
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
    if (statusHud) {
        for (size_t i = 0; i < statusHud->gauges.size(); ++i) {
            const auto& source = statusHud->gauges[i];
            auto& gauge = city.statusGauges[i];
            for (size_t layer = 0; layer < gauge.layers.size(); ++layer)
                upload(gauge.layers[layer], source.layers[layer].image);
            gauge.fillWidth = source.layers[1].image.width;
        }
        for (size_t i = 0; i < statusHud->wantedStars.size(); ++i)
            upload(city.wantedStars[i], statusHud->wantedStars[i].image);
        city.cashLanguage = language;
        for (size_t i = 0; i < statusHud->cashGlyphs.size(); ++i) {
            upload(city.cashGlyphs[i], statusHud->cashGlyphs[i]);
            city.cashGlyphWidths[i] = statusHud->cashGlyphs[i].width;
        }
    }
    // The raster captions below resolve their text ids through StringManager (TEXT.md).
    RetailStringManager textStrings(assets);
    textStrings.loadPack(retailLanguagePack(language));
    const bool textPack = textStrings.switchPack(retailLanguagePack(language));
    const auto retailString = [&](int32_t id) -> std::string {
        const char* text = textPack ? textStrings.getString(id) : nullptr;
        if (!text) throw std::runtime_error("Missing retail string " + std::to_string(id));
        return text;
    };
    const auto dialogues = city.opening.dialogue.size();
    const RetailCaptionFont font(assets, language);
    if (!font.family()) std::cerr << "Could not load the retail caption font. Using Segoe UI.\n";
    upload(city.menuTextLayer, Image{480, 320, std::vector<uint32_t>(size_t(480) * 320)});
    for (size_t i = 0; i < city.missionRewardCash.size(); ++i) {
        const auto* title = titles[i];
        if (!title) continue;
        if (title->cashReward > 0)
            upload(city.missionRewardCash[i], rasterRetailMissionCash(assets, title->cashReward, language));
    }
    for (size_t i = 0; i < hudMessageSteps.size(); ++i) upload(city.hudMessageFrames.at(i).texture, hudMessageSteps[i].image);
    for (size_t i = 0; i < spyGaugeImages.size(); ++i) upload(city.spyGaugeFrames.at(i).texture, spyGaugeImages[i]);
    if (!rewardFrames.empty()) {
        city.missionRewardFrames.resize(rewardFrames.size());
        for (size_t i = 0; i < rewardFrames.size(); ++i) upload(city.missionRewardFrames[i], rewardFrames[i].image);
    }
    for (size_t titleIndex = 0; titleIndex < titles.size(); ++titleIndex) {
        const auto& frames = titleFrames[titleIndex];
        if (frames.empty()) continue;
        auto& title = city.missionTitles[titleIndex];
        title.textures.resize(frames.size());
        uint32_t ticks = 0;
        for (size_t i = 0; i < frames.size(); ++i) {
            upload(title.textures[i], frames[i].image);
            ticks += frames[i].duration;
            title.frameEnds.push_back(ticks);
        }
    }
    city.failureTextures.resize(failure.size());
    uint32_t end = 0;
    for (size_t i = 0; i < failure.size(); ++i) {
        upload(city.failureTextures[i], failure[i].image);
        end += failure[i].duration;
        city.failureFrameEnds.push_back(end);
    }
    if (hasFailureTitle)
        upload(city.failureTitle, rasterCaption({0, 0, {}, city.opening.vehicleProtection->failureTitle}, true));
    if (hasFailurePrompt)
        upload(city.failurePrompt, rasterCaption({0, 0, {}, city.opening.vehicleProtection->failurePrompt}));
    if (hasBars) {
        std::optional<Image> bars;
        try {
            bars = rasterRetailSpriteFrame(assets, "cinematics_hud.bsprite", "BARS", 480, 320);
        } catch (const std::runtime_error& error) {
            std::cerr << "Could not load retail cinematic bars. " << error.what() << '\n';
        }
        if (bars) upload(city.cinematicBars, *bars);
    }
    if (city.startup) {
        // The 568-wide retail profile places the button artwork at x=478.
        auto image = rasterRetailSpriteFrame(assets, "cinematics_hud.bsprite", "SKIP", skipWidth, skipHeight,
                                             skipWidth - skipArtworkWidth - 478);
        // ScriptManager's skip button text is string 4136 (0x1028, menu sheet).
        const auto label = rasterCaption({0, 0, {}, retailString(0x1028)}, true,
                                         skipWidth - skipArtworkWidth, skipHeight, font.family());
        for (size_t row = 0; row < image.height; ++row)
            std::copy_n(label.bgra.data() + row * label.width, label.width, image.bgra.data() + row * image.width);
        upload(city.cinematicSkip, image);
    }
    city.captions.resize(dialogues + tutorialCount + payphoneCount + postFightCount + missionLineCount +
                         pierLineCount + shopLineCount + closingLineCount + postLcLineCount + ambushLineCount + confrontationLineCount + phoneLineCount + fightIntroLineCount + locoNextLineCount + cooperLineCount + cooperNextLineCount + cooperArrivalLineCount + cooperClosingLineCount + brawlNextLineCount + basketballLineCount + basketballClosingLineCount + postBasketballLineCount + ambush29LineCount + briefing29LineCount + repairArrivalLineCount + deliveryLineCount + elToroLineCount + elToroArrivalLineCount + elToroInterludeLineCount + elToroDepartureLineCount + elToroClosingLineCount + vanIntroLineCount + vanBriefingLineCount + vanArrivalLineCount + vanReentryLineCount + vanSecondArrivalLineCount + vanHandshakeLineCount + vanHandshakeBriefingLineCount + vanPoliceLineCount + vanEscapeLineCount + vanFourthArrivalLineCount + vanClosingLineCount + script19LineCount + script19ArrivalLineCount + script19InterludeLineCount + script19SecondDebriefLineCount + script19ClosingLineCount + script20LineCount + script20ArrivalLineCount + script20InterludeLineCount + script20RetreatLineCount + script20ClosingLineCount + script32LineCount + script33LineCount + script33ClosingLineCount + script36LineCount + script36ArrivalLineCount + script36DebriefLineCount + script36ReinforcementLineCount + script36ClosingLineCount);
    for (auto& [portrait, texture] : city.portraits)
        upload(texture, rasterRetailDialoguePortrait(assets, portrait));
    if (checkpoint) {
        upload(city.captions[dialogues], rasterCaption(checkpoint->tutorial));
        upload(city.captions[dialogues + 1], rasterCaption(checkpoint->nextTutorial));
    }
    if (const auto& route = city.opening.payphone) {
        upload(city.captions[dialogues + 2], rasterCaption(route->destination.tutorial));
        upload(city.captions[dialogues + 3], rasterCaption(route->destination.nextTutorial));
        if (route->postFight.nextCheckpoint) {
            upload(city.hummerTutorial, rasterCaption(route->postFight.nextCheckpoint->vehicleTutorial, false, 432, 68, font.family()));
            const auto& next = *route->postFight.nextCheckpoint;
            upload(city.repairTutorial, rasterCaption(next.repairTutorial, false, 432, 68, font.family()));
            upload(city.repairPaymentPrompt, rasterCaption({0, 0, {}, next.repairPaymentPrompt +
                "\n\n\n\nEnter / A: Confirm    Esc / B: Cancel"}, false, 320, 256, font.family()));
            upload(city.basketballTutorial, rasterCaption(next.basketballTutorial, false, 432, 68, font.family()));
            auto tutorial = route->postFight.nextCheckpoint->weaponShopTutorial;
            tutorial.text = "Walk to the yellow marker and press E or gamepad A to enter.";
            upload(city.weaponShopTutorial, rasterCaption(tutorial, false, 432, 68, font.family()));
            const auto& items = route->postFight.nextCheckpoint->weaponShopInventory;
            constexpr std::array<uint32_t, 2> serviceIndices{2, 1};
            for (size_t selection = 0; selection < serviceIndices.size(); ++selection) {
                const auto service = std::find_if(items.begin(), items.end(), [&](const auto& item) {
                    return item.category == 73 && item.index == serviceIndices[selection];
                });
                if (service == items.end()) throw std::runtime_error("Missing retail shop service.");
                city.weaponShopServicePrices[selection] = service->price;
                auto inventory = retailString(0x1058) + "\n\n";
                for (const auto& item : items) {
                    inventory += (&item == &*service ? "> " : "") + item.label +
                        "   $" + std::to_string(item.price) + "\n";
                }
                inventory += "\nUp / Down: Select    Enter / A: Buy\nEsc / B: Close";
                upload(city.weaponShopInventory[selection], rasterCaption({0, 0, {}, inventory}, false, 320, 256, font.family()));
                const auto confirmation = service->label + "   $" + std::to_string(service->price) +
                    "\n\nEnter / A: Confirm    Esc / B: Cancel";
                upload(city.weaponShopConfirmation[selection], rasterCaption(
                    {0, 0, {}, confirmation}, false, 320, 256, font.family()));
            }
            upload(city.weaponShopInsufficientCash, rasterCaption(
                {0, 0, {}, "Insufficient cash\n\nEnter / A or Esc / B: Back"}, false, 320, 256, font.family()));
        }
        const auto script36ClosingBase = city.captions.size() - script36ClosingLineCount;
        const auto script36ReinforcementBase = script36ClosingBase - script36ReinforcementLineCount;
        const auto script36DebriefBase = script36ReinforcementBase - script36DebriefLineCount;
        const auto script36ArrivalBase = script36DebriefBase - script36ArrivalLineCount;
        const auto script36Base = script36ArrivalBase - script36LineCount;
        const auto script33ClosingBase = script36Base - script33ClosingLineCount;
        const auto script33Base = script33ClosingBase - script33LineCount;
        const auto script32Base = script33Base - script32LineCount;
        const auto script20ClosingBase = script32Base - script20ClosingLineCount;
        const auto script20RetreatBase = script20ClosingBase - script20RetreatLineCount;
        const auto script20InterludeBase = script20RetreatBase - script20InterludeLineCount;
        const auto script20ArrivalBase = script20InterludeBase - script20ArrivalLineCount;
        const auto script20Base = script20ArrivalBase - script20LineCount;
        const auto script19ClosingBase = script20Base - script19ClosingLineCount;
        const auto script19SecondDebriefBase = script19ClosingBase - script19SecondDebriefLineCount;
        const auto script19InterludeBase = script19SecondDebriefBase - script19InterludeLineCount;
        const auto script19ArrivalBase = script19InterludeBase - script19ArrivalLineCount;
        const auto script19Base = script19ArrivalBase - script19LineCount;
        const auto vanClosingBase = script19Base - vanClosingLineCount;
        const auto vanFourthArrivalBase = vanClosingBase - vanFourthArrivalLineCount;
        const auto vanEscapeBase = vanFourthArrivalBase - vanEscapeLineCount;
        const auto vanPoliceBase = vanEscapeBase - vanPoliceLineCount;
        const auto vanHandshakeBriefingBase = vanPoliceBase - vanHandshakeBriefingLineCount;
        const auto vanHandshakeBase = vanHandshakeBriefingBase - vanHandshakeLineCount;
        const auto vanSecondArrivalBase = vanHandshakeBase - vanSecondArrivalLineCount;
        const auto vanReentryBase = vanSecondArrivalBase - vanReentryLineCount;
        const auto vanArrivalBase = vanReentryBase - vanArrivalLineCount;
        const auto vanBriefingBase = vanArrivalBase - vanBriefingLineCount;
        const auto vanIntroBase = vanBriefingBase - vanIntroLineCount;
        const auto elToroClosingBase = vanIntroBase - elToroClosingLineCount;
        const auto elToroDepartureBase = elToroClosingBase - elToroDepartureLineCount;
        const auto elToroInterludeBase = elToroDepartureBase - elToroInterludeLineCount;
        const auto elToroArrivalBase = elToroInterludeBase - elToroArrivalLineCount;
        const auto elToroBase = elToroArrivalBase - elToroLineCount;
        const auto deliveryBase = elToroBase - deliveryLineCount;
        const auto repairArrivalBase = deliveryBase - repairArrivalLineCount;
        const auto briefing29Base = repairArrivalBase - briefing29LineCount;
        const auto ambush29Base = briefing29Base - ambush29LineCount;
        const auto postBasketballBase = ambush29Base - postBasketballLineCount;
        const auto basketballClosingBase = postBasketballBase - basketballClosingLineCount;
        const auto basketballBase = basketballClosingBase - basketballLineCount;
        const auto brawlNextBase = basketballBase - brawlNextLineCount;
        const auto cooperClosingBase = brawlNextBase - cooperClosingLineCount;
        const auto cooperArrivalBase = cooperClosingBase - cooperArrivalLineCount;
        const auto cooperNextBase = cooperArrivalBase - cooperNextLineCount;
        const auto cooperBase = cooperNextBase - cooperLineCount;
        const auto locoNextBase = cooperBase - locoNextLineCount;
        const auto fightIntroBase = locoNextBase - fightIntroLineCount;
        const auto phoneBase = fightIntroBase - phoneLineCount;
        const auto confrontationBase = phoneBase - confrontationLineCount;
        const auto ambushBase = confrontationBase - ambushLineCount;
        const auto postLcBase = ambushBase - postLcLineCount;
        const auto closingBase = postLcBase - closingLineCount;
        const auto shopBase = closingBase - shopLineCount;
        const auto pierBase = shopBase - pierLineCount;
        city.missionCaptionBases.emplace(&route->postFight, dialogues + tutorialCount + payphoneCount);
        if (const auto& nextMission = route->postFight.nextCheckpoint) {
            city.missionCaptionBases.emplace(&nextMission->cinematic,
                dialogues + tutorialCount + payphoneCount + postFightCount);
            city.missionCaptionBases.emplace(&nextMission->pierCinematic, pierBase);
            city.missionCaptionBases.emplace(&nextMission->weaponShopCinematic, shopBase);
            city.missionCaptionBases.emplace(&nextMission->lcClosingCinematic, closingBase);
            city.missionCaptionBases.emplace(&nextMission->postLcIntro, postLcBase);
            const auto uploadSceneCaptions = [&](const CityMissionCinematic& scene, size_t base) {
                city.missionCaptionBases.emplace(&scene, base);
            };
            uploadSceneCaptions(nextMission->basketballArrival, basketballBase);
            uploadSceneCaptions(nextMission->basketballClosing, basketballClosingBase);
            uploadSceneCaptions(nextMission->postBasketballIntro, postBasketballBase);
            uploadSceneCaptions(nextMission->postBasketballAmbush, ambush29Base);
            uploadSceneCaptions(nextMission->postBasketballBriefing, briefing29Base);
            uploadSceneCaptions(nextMission->repairArrival, repairArrivalBase);
            uploadSceneCaptions(nextMission->deliveryClosing, deliveryBase);
            uploadSceneCaptions(nextMission->elToroIntro, elToroBase);
            uploadSceneCaptions(nextMission->elToroArrival, elToroArrivalBase);
            uploadSceneCaptions(nextMission->elToroInterlude, elToroInterludeBase);
            uploadSceneCaptions(nextMission->elToroDeparture, elToroDepartureBase);
            uploadSceneCaptions(nextMission->elToroClosing, elToroClosingBase);
            uploadSceneCaptions(nextMission->vanMissionIntro, vanIntroBase);
            uploadSceneCaptions(nextMission->vanBriefing, vanBriefingBase);
            uploadSceneCaptions(nextMission->vanArrival, vanArrivalBase);
            uploadSceneCaptions(nextMission->vanReentryBriefing, vanReentryBase);
            uploadSceneCaptions(nextMission->vanSecondArrival, vanSecondArrivalBase);
            uploadSceneCaptions(nextMission->vanHandshake, vanHandshakeBase);
            uploadSceneCaptions(nextMission->vanHandshakeBriefing, vanHandshakeBriefingBase);
            uploadSceneCaptions(nextMission->vanPoliceReveal, vanPoliceBase);
            uploadSceneCaptions(nextMission->vanEscapeDebrief, vanEscapeBase);
            uploadSceneCaptions(nextMission->vanFourthArrival, vanFourthArrivalBase);
            uploadSceneCaptions(nextMission->vanClosing, vanClosingBase);
            uploadSceneCaptions(nextMission->script19Intro, script19Base);
            uploadSceneCaptions(nextMission->script19Arrival, script19ArrivalBase);
            uploadSceneCaptions(nextMission->script19Interlude, script19InterludeBase);
            uploadSceneCaptions(nextMission->script19SecondDebrief, script19SecondDebriefBase);
            uploadSceneCaptions(nextMission->script19Closing, script19ClosingBase);
            uploadSceneCaptions(nextMission->script20Intro, script20Base);
            uploadSceneCaptions(nextMission->script20Arrival, script20ArrivalBase);
            uploadSceneCaptions(nextMission->script20Interlude, script20InterludeBase);
            uploadSceneCaptions(nextMission->script20Retreat, script20RetreatBase);
            uploadSceneCaptions(nextMission->script20Closing, script20ClosingBase);
            uploadSceneCaptions(nextMission->script32Intro, script32Base);
            uploadSceneCaptions(nextMission->script33Intro, script33Base);
            uploadSceneCaptions(nextMission->script33Closing, script33ClosingBase);
            uploadSceneCaptions(nextMission->script36Intro, script36Base);
            uploadSceneCaptions(nextMission->script36Arrival, script36ArrivalBase);
            uploadSceneCaptions(nextMission->script36Debrief, script36DebriefBase);
            uploadSceneCaptions(nextMission->script36Reinforcements, script36ReinforcementBase);
            uploadSceneCaptions(nextMission->script36Closing, script36ClosingBase);
            uploadSceneCaptions(nextMission->brawlNextIntro, brawlNextBase);
            uploadSceneCaptions(nextMission->cooperNextClosing, cooperClosingBase);
            city.missionCaptionBases.emplace(&nextMission->cooperNextArrival, cooperArrivalBase);
            city.missionCaptionBases.emplace(&nextMission->cooperNextIntro, cooperNextBase);
            city.missionCaptionBases.emplace(&nextMission->locoCooperIntro, cooperBase);
            city.missionCaptionBases.emplace(&nextMission->locoNextIntro, locoNextBase);
            city.missionCaptionBases.emplace(&nextMission->postLcFightIntro, fightIntroBase);
            city.missionCaptionBases.emplace(&nextMission->postLcPhone, phoneBase);
            city.missionCaptionBases.emplace(&nextMission->postLcConfrontation, confrontationBase);
            city.missionCaptionBases.emplace(&nextMission->postLcAmbush, ambushBase);
        }
    }
    if (minimap) {
        upload(city.minimapTextures[0], minimap->frames.at("MINIMAP_BG").image);
        upload(city.minimapTextures[1], minimap->map, city.minimapSampler);
        upload(city.minimapTextures[2], minimap->frames.at("MINIMAP_PLAYER").image);
        upload(city.minimapTextures[3], minimap->frames.at("MINIMAP_NORTH").image);
        // OG-124: CHudManager's MiniMap(sprite, 5, 6, 7, 22) over the huds sprite tables.
        const auto& sprite = *city.hudSprite;
        const auto& args = retailHudComponent(hudMinimap).args;
        if (sprite.frames.size() <= size_t(args[3]) || sprite.frames[size_t(args[0])].name != "MINIMAP_BG" ||
            sprite.frames[size_t(args[3])].name != "MINIMAP_NORTH")
            throw std::runtime_error("Unexpected retail MiniMap sprite frames.");
        city.retailMinimap.emplace(sprite, city.retailTargetMarker, args[0], args[1], args[2], args[3]);
        city.retailMinimap->element.show();
        city.retailMap.setMap(RetailMap::city, minimap->map.width, minimap->map.height);
        city.minimapCheckpointIcon = minimap->checkpointAnimationId;
        city.minimapCheckpointTextures.resize(minimap->checkpointAnimation.size());
        for (size_t i = 0; i < minimap->checkpointAnimation.size(); ++i)
            upload(city.minimapCheckpointTextures[i], minimap->frames.at(minimap->checkpointAnimation[i].frame).image);
    }
    city.surfaces = draw.surfaces;
}

void prepareCityTargets(CityRender& city, VkFormat color, VkExtent2D size)
{
    auto& vk = city.context;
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
         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR},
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
    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo passInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    passInfo.attachmentCount = 2;
    passInfo.pAttachments = attachments;
    passInfo.subpassCount = 1;
    passInfo.pSubpasses = &subpass;
    passInfo.dependencyCount = 1;
    passInfo.pDependencies = &dependency;
    check(VK_CALL(vkCreateRenderPass)(vk.device, &passInfo, nullptr, &city.renderPass), "vkCreateRenderPass");

    city.colorViews.reserve(vk.images.size());
    city.frames.reserve(vk.images.size());
    for (const auto image : vk.images) {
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

void prepareCityPipeline(CityRender& city, VkExtent2D size)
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
    if (!city.fog) throw std::logic_error("The city pipeline needs the GS3DStuff::load step-12 fog state.");
    if (city.fog->glMode != RetailVideoDriverFog::glLinear) throw std::runtime_error("The original fog state is not GL_LINEAR.");
    const std::array<float, 5> fogConstants{city.fog->glStart, city.fog->glEnd,
                                            city.fog->glColor[0], city.fog->glColor[1], city.fog->glColor[2]};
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
    info.layout = city.layout;
    info.renderPass = city.renderPass;
    check(VK_CALL(vkCreateGraphicsPipelines)(vk.device, VK_NULL_HANDLE, 1, &info, nullptr, &city.pipeline),
          "vkCreateGraphicsPipelines (city)");
    if (std::any_of(city.surfaces.begin(), city.surfaces.end(),
                    [](const CitySurface& surface) { return surface.vehicleExterior; })) {
        raster.cullMode = VK_CULL_MODE_BACK_BIT;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        check(VK_CALL(vkCreateGraphicsPipelines)(vk.device, VK_NULL_HANDLE, 1, &info, nullptr,
                                                &city.vehicleExteriorPipeline),
              "vkCreateGraphicsPipelines (vehicle exterior)");
        raster.cullMode = VK_CULL_MODE_NONE;
    }
    city.materialPipelines[0] = {city.pipeline, city.vehicleExteriorPipeline};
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
        check(VK_CALL(vkCreateGraphicsPipelines)(vk.device, VK_NULL_HANDLE, 1, &info, nullptr, &pipelines[0]),
              "vkCreateGraphicsPipelines (retail material)");
        if (city.vehicleExteriorPipeline) {
            raster.cullMode = VK_CULL_MODE_BACK_BIT;
            raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
            check(VK_CALL(vkCreateGraphicsPipelines)(vk.device, VK_NULL_HANDLE, 1, &info, nullptr, &pipelines[1]),
                  "vkCreateGraphicsPipelines (retail exterior material)");
            raster.cullMode = VK_CULL_MODE_NONE;
        }
    }
    if (city.sky) {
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
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        check(VK_CALL(vkCreateGraphicsPipelines)(vk.device, VK_NULL_HANDLE, 1, &info, nullptr, &city.skyPipeline),
              "vkCreateGraphicsPipelines (sky box)");
        // Sun glow, type 13 trans_add with flags 2/128/256/512 off: depth test and culling off,
        // depth mask off, glBlendFunc(SRC_ALPHA, ONE) from the trans_add renderer.
        depth.depthTestEnable = VK_FALSE;
        raster.cullMode = VK_CULL_MODE_NONE;
        const auto additive = RetailMaterialRenderer(RetailMaterialRendererClass::transparentAddColor)
                                  .state(static_cast<uint32_t>(CityMaterialMode::additive));
        attachment.blendEnable = VK_TRUE;
        attachment.srcColorBlendFactor = attachment.srcAlphaBlendFactor = glBlendFactor(additive.blendSrc);
        attachment.dstColorBlendFactor = attachment.dstAlphaBlendFactor = glBlendFactor(additive.blendDst);
        check(VK_CALL(vkCreateGraphicsPipelines)(vk.device, VK_NULL_HANDLE, 1, &info, nullptr, &city.sunGlowPipeline),
              "vkCreateGraphicsPipelines (sun glow)");
        depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE;
        attachment.blendEnable = VK_FALSE;
    }
    if (!city.captions.empty() || city.minimapWidth) {
        depth.depthTestEnable = depth.depthWriteEnable = VK_FALSE;
        attachment.blendEnable = VK_TRUE;
        attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        check(VK_CALL(vkCreateGraphicsPipelines)(vk.device, VK_NULL_HANDLE, 1, &info, nullptr, &city.captionPipeline),
              "vkCreateGraphicsPipelines (caption)");
    }
}

void verifyCityMaterialPixels(CityRender& city, VkFormat colorFormat, VkExtent2D size)
{
    auto& vk = city.context;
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
         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL},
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
                           secondTransform, rotatedView, missingNormal, inheritedAlpha, interveningOneStage, carryAlpha, ui };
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
        {"real one-stage UI descriptor and default material constants", Mode::solid, false, false, false, StageCase::ui},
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
        const bool twoStage = test.stages != StageCase::legacy && test.stages != StageCase::ui;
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
        const VkDeviceSize offset = 0;
        VK_CALL(vkCmdBindVertexBuffers)(command, 0, 1, &proof.buffer, &offset);
        const auto draw = [&](Mode mode, uint32_t first, bool equal) {
            const auto pipeline = test.stages == StageCase::ui ? city.captionPipeline :
                city.materialPipelines.at(static_cast<size_t>(mode))[0];
            VK_CALL(vkCmdBindPipeline)(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            const bool materialQuad = twoStage && first != 6;
            const auto descriptor = test.stages == StageCase::ui || test.primary != PrimaryCase::legacy ? proof.textures[2].descriptor : descriptors[materialQuad ?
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
            if (test.stages == StageCase::ui) fragment = {{0, 1, 1, -1}, 0.8f};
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
             twoStage || test.stages == StageCase::ui ? test.stages == StageCase::missingNormal ? 24 : 12 : 0, false);
        if (test.behind) draw(Mode::solid, 6, test.equalDepth);
        VK_CALL(vkCmdEndRenderPass)(command);
        VkImageMemoryBarrier imageBarrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        imageBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        imageBarrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        imageBarrier.oldLayout = imageBarrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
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
        if (test.stages == StageCase::ui) {
            // Real overlay() defaults mode0/diffuseAlpha1/stageState0; caption pipeline replaces alpha.
            const auto sourceAlpha = (153.f / 255) * 0.25f;
            expected = {0.8f * (64.f / 255) * sourceAlpha + background[0] * (1 - sourceAlpha),
                        background[1] * (1 - sourceAlpha), background[2] * (1 - sourceAlpha), sourceAlpha};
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
                expected = retailGlFogBlend(*city.fog, expected, retailGlLinearFogFactor(*city.fog, fogDistance(test.primary)));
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
}

void uploadCity(CityRender& city, const CityDrawData& draw)
{
    auto& vk = city.context;
    city.skins = draw.skins;
    city.indexOffset = draw.vertices.size() * sizeof(draw.vertices.front());
    city.indexCount = static_cast<uint32_t>(draw.indices.size());
    const auto indexBytes = draw.indices.size() * sizeof(draw.indices.front());
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = city.indexOffset + indexBytes;
    info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    check(VK_CALL(vkCreateBuffer)(vk.device, &info, nullptr, &city.geometry), "vkCreateBuffer (city geometry)");
    VkMemoryRequirements memory{};
    VK_CALL(vkGetBufferMemoryRequirements)(vk.device, city.geometry, &memory);
    city.geometryMemory = allocate(vk, memory, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    check(VK_CALL(vkBindBufferMemory)(vk.device, city.geometry, city.geometryMemory, 0), "vkBindBufferMemory (city geometry)");
    void* mapped = nullptr;
    check(VK_CALL(vkMapMemory)(vk.device, city.geometryMemory, 0, info.size, 0, &mapped), "vkMapMemory (city geometry)");
    std::memcpy(mapped, draw.vertices.data(), static_cast<size_t>(city.indexOffset));
    std::memcpy(static_cast<char*>(mapped) + city.indexOffset, draw.indices.data(), indexBytes);
    VK_CALL(vkUnmapMemory)(vk.device, city.geometryMemory);
    if (city.staticBatches && city.staticBatches->indexCapacity()) {
        VkBufferCreateInfo batchInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        batchInfo.size = VkDeviceSize(city.staticBatches->indexCapacity()) * sizeof(uint16_t);
        batchInfo.usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
        check(VK_CALL(vkCreateBuffer)(vk.device, &batchInfo, nullptr, &city.batchIndexBuffer),
              "vkCreateBuffer (batch indices)");
        VK_CALL(vkGetBufferMemoryRequirements)(vk.device, city.batchIndexBuffer, &memory);
        city.batchIndexMemory = allocate(vk, memory, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(VK_CALL(vkBindBufferMemory)(vk.device, city.batchIndexBuffer, city.batchIndexMemory, 0),
              "vkBindBufferMemory (batch indices)");
        void* batchMapped = nullptr;
        check(VK_CALL(vkMapMemory)(vk.device, city.batchIndexMemory, 0, batchInfo.size, 0, &batchMapped),
              "vkMapMemory (batch indices)");
        city.batchIndices = static_cast<uint16_t*>(batchMapped);
    }
}

void activateNextMissionCheckpoint(CityRender& city)
{
    const auto& next = *city.opening.payphone->postFight.nextCheckpoint;
    auto& script = city.nextMissionScript.emplace(CityScriptProgram{{{64, next.payload}}});
    script.unlock(0, 0, 0);
}

void activateLocoGuard(CityRender& city)
{
    const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
    auto& playback = city.playback;
    playback.locoOpponents.clear();
    playback.locoLockTarget.reset();
    playback.playerPunchMs.reset();
    playback.spawnFightOpponent(city.opening, city.terrain, *route.locoGuardPlacement, false);
    CityScriptProgram program(1);
    for (const auto& [opcode, payload] : route.locoGuardCommands)
        program.front().push_back({opcode, payload});
    city.locoGuardMarked = false;
    city.locoGuardScript.emplace(std::move(program)).unlock(0, 0, 0);
}

void activatePostLcCheckpoint(CityRender& city)
{
    city.nextMissionMarker = city.payphoneGameplayMs.value_or(0);
    city.weaponShopUnlocked = true;
    const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
    const auto& wait = city.playback.openingMissionsPaid[9] ? route.script19UnlockedWait :
        city.playback.openingMissionsPaid[8] ? route.vanUnlockedWait :
        city.playback.openingMissionsPaid[7] ? route.vanEntranceWait :
        city.playback.openingMissionsPaid[6] ? route.elToroCheckpointWait :
        city.playback.openingMissionsPaid[5] ? route.postBasketballCheckpointWait :
        city.playback.openingMissionsPaid[4] ? route.brawlNextCheckpointWait :
        city.playback.openingMissionsPaid[3] ? route.cooperNextCheckpointWait :
        city.playback.openingMissionsPaid[2] ? route.locoNextCheckpointWait : route.postLcCheckpointWait;
    auto& script = city.nextMissionScript.emplace(CityScriptProgram{{{64, wait}}});
    script.unlock(0, 0, 0);
}

void activateScript32Checkpoint(CityRender& city)
{
    city.script32Unlocked = true;
    city.nextMissionMarker = city.payphoneGameplayMs.value_or(0);
    city.weaponShopUnlocked = true;
    const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
    city.nextMissionScript.emplace(CityScriptProgram{{{64, route.script32CheckpointWait}}}).unlock(0, 0, 0);
}

void activateScript33Checkpoint(CityRender& city)
{
    city.nextMissionMarker = city.payphoneGameplayMs.value_or(0);
    city.weaponShopUnlocked = true;
    const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
    city.nextMissionScript.emplace(CityScriptProgram{{{64, route.script33CheckpointWait}}}).unlock(0, 0, 0);
}

void activateScript36Checkpoint(CityRender& city)
{
    city.nextMissionMarker = city.payphoneGameplayMs.value_or(0);
    city.weaponShopUnlocked = true;
    const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
    city.nextMissionScript.emplace(CityScriptProgram{{{64, route.script36EntranceWait}}}).unlock(0, 0, 0);
}

void saveOpeningCheckpoint(CityRender& city, const ResourceFileSystem& assets, int32_t script,
                           std::optional<int32_t> parallelScript = {})
{
    const auto& playback = city.playback;
    if (!playback.player) return;
    RetailSavedState save;
    save.cash = playback.playerCash;
    save.context = 0;
    save.position = playback.vehicle && playback.vehicle->occupied
        ? playback.vehicle->position : playback.player->position;
    save.armor[0] = playback.playerArmor;
    save.completedScripts.push_back({script, -1});
    if (parallelScript) save.completedScripts.push_back({*parallelScript, -1});
    if (city.achievements) city.achievements->capture(save);
    try {
        writeWindowsOpeningCheckpoint(assets, save);
    } catch (const std::runtime_error& error) {
        std::cerr << "Could not save the Windows checkpoint: " << error.what() << '\n';
    }
}

// ---- OG-147: the production Mission, Reward, Revive and Checkpoint hosts (MISSIONS.md) ----

// The StringManager title text (Mission field28) of a loaded mission title, "" when there is none.
std::string cityMissionTitleText(const CityRender& city, size_t index)
{
    const auto* title = city.missionTitleSources.at(index);
    return title ? title->text : std::string{};
}

std::optional<size_t> missionTitleIndexOf(const CityRender& city, int32_t missionId)
{
    for (size_t i = 0; i < city.missionTitleSources.size(); ++i)
        if (city.missionTitleSources[i] && static_cast<int32_t>(city.missionTitleSources[i]->id) == missionId) return i;
    return std::nullopt;
}

// Mission states 1 (fade to black) and 2 (intro): the title card. Production holds the opening
// playback and the route updates while it shows, as the blocking MissionStart holds the script.
bool missionTitleActive(const CityRender& city)
{
    const auto state = city.mission.getState();
    return state == 1 || state == 2;
}

// ScriptManager::isInCinematic (ScriptManager +16 != 0) as production plays the scripts'
// cinematic sections: the startup cinematic, the payphone cinematic and the mission cinematics.
bool cityInCinematic(const CityRender& city)
{
    return city.startup.has_value() || city.payphoneCinematic.has_value() || city.postFightCinematic.has_value();
}

// OG-162: the WantedLevelManager callees (RetailWantedHost) over the production state. A callee
// without a production backend is counted in CityRender::missionUnboundCalls (WANTED.md,
// "Production binding").
class CityWantedHost final : public RetailWantedHost {
public:
    explicit CityWantedHost(CityRender& owner) : city(owner) {}

    // EventManager::raise 0x35494d / attach 0x354a01 / detach: production has no EventManager.
    // Nothing receives EvWantedLevelChanged/EvWantedEscaped; the native cops read
    // WantedLevelManager +8 (city.wanted.level()) directly in updateCitySpawns.
    void raise(int32_t eventId) override
    {
        unbound(eventId == retailWantedEvLevelChanged ? "EventManager::raise 0x35494d (EvWantedLevelChanged 23)"
                                                      : "EventManager::raise 0x35494d (EvWantedEscaped 24)");
    }
    void attach(int32_t) override { unbound("EventManager::attach 0x354a01 (WantedLevelManager 22/16/19)"); }
    void detach(int32_t) override { unbound("EventManager::detach (WantedLevelManager 22/16/19)"); }
    // CHudManager +164 WantedMeter: CityRender::wantedMeter.
    void meterSetWantedLevel(uint32_t level) override { meter().setWantedLevel(level); }
    void meterResetTimer() override { meter().resetTimer(); }
    void meterSetTimer(uint32_t timer) override { meter().timer = timer; }
    // ScriptManager::isInCinematic 0x33d04d: cityInCinematic, as CityMissionHost::inCinematic.
    bool inCinematic() override { return cityInCinematic(city); }
    // ScriptManager +78 (+0x4e): ScriptManager::ScriptManager 0x33cfc6 stores 1. Its single native owner is
    // the world session's K29 RetailWorldScriptManagerHost (OG-254), which Preferences::LoadAndApply block 3
    // also writes; the city playback composes no K29 host and answers the ctor value (the city's wanted
    // level rises at vanPoliceReveal, so a throw here would end the playable path). Consolidation target:
    // read the K29 byte once the city playback runs on RetailWorldSession.
    bool scriptTutorialsArmed() override { return true; }
    // MenuManager::setTutorialIds 0x2e3e8d and pushState<GSBlockingTutorial>: production has no
    // in-game MenuManager tutorial state.
    void showWantedTutorial(int32_t, int32_t) override
    {
        unbound("MenuManager::setTutorialIds 0x2e3e8d (0x3080, 0x3081) + pushState<GSBlockingTutorial>");
    }
    // PlayerTest +428 (+0x1ac, the context): production has no PlayerTest/RetailPlayerObject. Its
    // one context is 0: saveOpeningCheckpoint stores save.context = 0 and every production Script
    // VM execute passes playerContext 0.
    int32_t playerContextWord() override { return 0; }
    // AchievementManager::recordWantedLevel 0x345989: s_stats[26] = value; updateStat(26).
    void recordWantedLevel(int32_t level) override
    {
        if (city.achievements) city.achievements->setStat(26, level);
    }
    // AchievementManager::recordBadgesEscaped 0x345a59: incrementStat(22, count), which is
    // s_stats[22] += count; updateStat(22).
    void recordBadgesEscaped(int32_t count) override
    {
        if (city.achievements)
            city.achievements->setStat(22, static_cast<int32_t>(static_cast<uint32_t>(city.achievements->stat(22)) +
                                                                static_cast<uint32_t>(count)));
    }
    // The original printf of each cop count change, to the console.
    void copCountMessage(int32_t kind, int32_t count) override
    {
        static constexpr std::array<const char*, 4> messages{
            " cops: +1 foot cop\n", " cops: -1 foot cop\n", " cops: +1 cop car\n", " cops: -1 cop car\n"};
        std::cout << count << messages.at(static_cast<size_t>(kind)) << std::flush;
    }

private:
    RetailHudWantedMeter& meter()
    {
        if (!city.wantedMeter) throw std::logic_error("WantedLevelManager reached CHudManager +164 before the HUD was loaded.");
        return *city.wantedMeter;
    }
    void unbound(const char* callee) { ++city.missionUnboundCalls[callee]; }
    CityRender& city;
};

// OG-162: the WantedLevelManager singleton's first use at world load (WORLD_LOAD.md step 12): bind
// the production host to CityRender::wanted, then the constructor's attach(22/16/19).
void bindCityWanted(CityRender& city)
{
    city.wantedHost = std::make_unique<CityWantedHost>(city);
    city.wanted.bindHost(city.wantedHost.get());
    city.wanted.manager().construct(*city.wantedHost);
}

void cityMissionAudio(CityRender& city, const std::function<void(RetailAudio&)>& call)
{
    if (!city.audio) return;
    try {
        call(*city.audio);
    } catch (const std::runtime_error& error) {
        std::cerr << error.what() << '\n';
    }
}

// OG-149: the world the condition objects of Mission +0xc4 read (RetailMissionConditionSlots::Frame).
// During the post-LC tail they track the authored tailing actors at CityRender::postLcTailMs (the
// cinematic flag is clear there); otherwise CityPlayback::missionConditionFrame.
RetailMissionConditionSlots::Frame cityMissionConditionFrame(CityRender& city)
{
    if (!city.postLcTailMs) return city.playback.missionConditionFrame(city.opening);
    if (!city.playback.player) throw std::logic_error("Post-LC tail conditions are evaluated without a player.");
    const auto& tail = city.opening.payphone->postFight.nextCheckpoint->postLcTail;
    RetailMissionConditionSlots::Frame frame;
    frame.cinematic = false;
    frame.playerPosition = city.playback.player->position;
    frame.findTarget = [&city, &tail](std::string_view actor) -> std::optional<RetailMissionTargetState> {
        const auto position = cityTailingActorPosition(tail, actor, city.terrain, *city.postLcTailMs);
        if (position) return RetailMissionTargetState{*position};
        return std::nullopt;
    };
    return frame;
}

// RetailMissionHost and the ScriptManager::update host over the production state. Each method
// names the CityRender/CityPlayback field it reads or writes. A callee without a production
// backend is counted in CityRender::missionUnboundCalls (MISSIONS.md, "Still unbound").
class CityMissionHost final : public RetailMissionHost, public RetailMissionManagerHost {
public:
    explicit CityMissionHost(CityRender& owner) : city(owner) {}

    // ---- Mission.cpp callees ----
    void clearInCutscene() override { city.scriptInCutscene = false; }
    // The Windows checkpoint writer stores route checkpoints only (saveOpeningCheckpoint); there
    // is no SaveGame::SampleAndSave of the whole game state.
    void sampleAndSave() override { unbound("SaveGame::SampleAndSave"); }
    void setText(int32_t slot, int32_t textId) override { city.menuTexts.setId(slot, textId); }
    void setTouchScreenInputs(bool enabled) override { city.touchScreenInputs = enabled; }
    void loadIntroSprite(const std::string& name) override { city.missionIntro.load(name); }
    void setIntroAnimation(int32_t animation) override { city.missionIntro.setAnim(animation); }
    void restartIntroAnimation() override { city.missionIntro.restart(); }
    int32_t introAnimation() override { return city.missionIntro.current(); }
    bool introAnimationOver() override { return city.missionIntro.over(); }
    void updateIntroAnimation(int32_t) override { city.missionIntro.update(); } // AnimObject::Update ignores elapsed
    void drawIntroAnimation() override { city.missionDraw.introFrame = city.missionIntro.drawnFrame(); }
    void soundStop(int32_t sound) override
    {
        cityMissionAudio(city, [&](RetailAudio& audio) { audio.stop(static_cast<unsigned>(sound)); });
    }
    void playPriorityAudio(int32_t sound) override
    {
        cityMissionAudio(city, [&](RetailAudio& audio) { audio.playPriority(static_cast<unsigned>(sound), false); });
    }
    void playSound(int32_t sound, bool loop) override
    {
        // SoundManager::playEx with +140 set is RetailAudio::play (AUDIO.md).
        cityMissionAudio(city, [&](RetailAudio& audio) { audio.play(static_cast<unsigned>(sound), loop); });
    }
    bool hudVisible() override { return city.hudVisible; }
    void hideHud() override { city.hudVisible = false; }
    void showHud() override
    {
        // CHudManager::show 0x3235b1: bIsInCutscene = false; activeHud->show().
        city.scriptInCutscene = false;
        city.hudVisible = true;
    }
    // WantedLevelManager::resetWantedLevel 0x342f7d (OG-162): +76 and +8/+16/+20 cleared,
    // WantedMeter::resetTimer and setWantedLevel(0), _processWantedLevel, then +12 = 0.
    void resetWantedLevel() override { city.wanted.resetWantedLevel(); }
    // ScriptManager::checkScreenPress 0x33f4c9: isRegionPressed(whole screen), then touch->clear():
    // the production press of this frame, taken by the first game update that asks.
    bool screenPressed() override { return std::exchange(city.missionScreenPressed, false); }
    // ScriptManager::areBlockingCommandsSkipped 0x33d03d. The only production cutscene skip is
    // CityStartupPlayback's, and the startup playback has ended before any Mission::start; no
    // production script execution is skipping while a mission runs.
    bool blockingCommandsSkipped() override { return false; }
    bool inCinematic() override { return cityInCinematic(city); }
    // nativeUnloadAllSounds 0x2d232d -> GLMediaPlayer.unloadAllSounds(): unloadSoundBig(i) releases
    // every MediaPlayer. A released player is an erased WaveOutMediaBackend voice, which is what
    // RetailAudio::stopAll (voices.clear) leaves; its flag-2 gate is always set (AUDIO.md).
    void unloadAllSounds() override
    {
        cityMissionAudio(city, [](RetailAudio& audio) { audio.stopAll(); });
    }
    void clearPhotoTargets() override { unbound("PlayerTest::clearPhotoTargets 0x301061"); }
    void addCash(int32_t amount, int32_t durationMs) override
    {
        // PlayerTest::addCash 0x301389: if (richAsCroesusEnabled && amount <= 0) return;
        // CHudManager::reward->setMessage(amount, maximum); cash += amount. Production has no
        // rich-as-Croesus state (richAsCroesusEnabled stays false).
        city.reward.setMessage(*city.rewardHost, amount, durationMs);
        const auto index = missionTitleIndexOf(city, city.mission.fields().currentMissionId);
        if (index) {
            city.missionRewardIndex = *index;
            // CityPlayback::creditOpeningMission adds the cash and marks the route's mission paid.
            if (city.playback.creditOpeningMission(*index, amount)) return;
        }
        city.playback.playerCash += std::min(amount, std::numeric_limits<int32_t>::max() - city.playback.playerCash);
    }
    void recordMissionCash(int32_t amount) override
    {
        if (city.achievements) city.achievements->recordMissionCash(amount);
    }
    void recordMissionEnded() override
    {
        if (city.achievements) city.achievements->recordMissionEnded();
    }
    // PlayerTest::getAmbientSound 0x300e0d for context 0, the only production player context.
    int32_t ambientSound() override { return 101; }
    bool evaluateCondition(int32_t index, int32_t elapsed) override
    {
        // OG-149: the condition objects read the world when they are evaluated.
        city.missionConditionSlots.setFrame(cityMissionConditionFrame(city));
        return city.missionConditionSlots.evaluate(index, elapsed);
    }
    int32_t conditionCause(int32_t index) override { return city.missionConditionSlots.cause(index); }
    void drawCondition(int32_t index) override { city.missionConditionSlots.draw(index); }
    void deleteCondition(int32_t index) override { city.missionConditionSlots.remove(index); }
    // Application::GetScreenDimensions: the 480x320 HUD space production draws the overlays in.
    std::array<int32_t, 2> screenDimensions() override { return {480, 320}; }
    void drawRectangle(uint8_t alpha, int32_t width, int32_t height) override
    {
        if (width != 480 || height != 320) throw std::logic_error("Mission::draw rectangle is not the screen.");
        city.missionDraw.rectangleAlpha = alpha;
    }

    // ---- ScriptManager::update 0x33f511 callees (RetailMissionManager) ----
    // flags240 0x4000 (dead): production marks the player dead where it detects the death failure.
    uint32_t playerFlags() override { return city.playerDeathFailure ? 0x4000u : 0u; }
    // PlayerTest +424 (busted): production has no arrest, so the busted path is never entered.
    bool playerUnknown424() override { return false; }
    void enterFailure() override
    {
        // ScriptManager::update's s_failure handling. setState(0), popAll(false) and the camera
        // shake reset are the production failure acknowledgement's resets (CityPlayback and the
        // route state), hideDialogArrow and the character SetAnim(-1) have no production widget.
        city.mission.idle(*this);
        city.menuTexts.setId(2, -1);
        // pushState<GSFailure>: production's failure screen (CityPlayback::missionFailure, set by
        // the failure source), whose GSFailure::ctor 0x2e1fd5 statements reaching this state are:
        hideHud();
        city.missionManager.pause();
        setTouchScreenInputs(false);
        retailFailureEnterMission(city.mission, *this);
    }
    // ScriptManager::rewindRunningScripts: the production failure acknowledgement resets the
    // per-site script executions itself (presentImages' acknowledgeFailure branch).
    void rewindRunningScripts() override {}
    bool updateRevive(int32_t elapsed) override
    {
        if (!city.revive || !city.revive->update(*city.reviveHost, elapsed)) return false;
        city.revive.reset();
        return true;
    }

private:
    void unbound(const char* callee) { ++city.missionUnboundCalls[callee]; }
    CityRender& city;
};

// CHudManager::reward (Reward(huds.bsprite, 13)) over production state.
class CityRewardHost final : public RetailRewardHost {
public:
    explicit CityRewardHost(CityRender& owner) : city(owner) {}
    bool inCinematic() override { return cityInCinematic(city); }
    void setAnimation(int32_t id) override { city.rewardAnimation.setAnim(id); }
    void updateAnimation(int32_t) override { city.rewardAnimation.update(sprite()); }
    bool animationOver() override { return city.rewardAnimation.isAnimOver(sprite()); }
    void setCash(int32_t amount) override { city.rewardCash.amount = amount; }
    void showCash() override { city.rewardCash.visible = true; }
    void hideCash() override { city.rewardCash.visible = false; }

private:
    const RetailSprite& sprite() const
    {
        if (!city.hudSprite) throw std::logic_error("CHudManager::reward has no huds.bsprite.");
        return *city.hudSprite;
    }
    CityRender& city;
};

// ScriptManager::respawnFromBustedOrDie's Revive over production state.
class CityReviveHost final : public RetailReviveHost {
public:
    explicit CityReviveHost(CityRender& owner) : city(owner) {}
    int32_t wantedLevel() override { return city.wanted.level(); }
    int32_t playerCash() override { return city.playback.playerCash; }
    void setCash(int32_t amount) override { city.reviveCash.amount = amount; }
    void placeCash() override {} // Cash::AlignLeft and SetPosition(8, 152): Revive::draw2d is unported
    void subCash(int32_t amount) override
    {
        // PlayerTest::subCash: cash -= amount; AchievementManager::recordCashSpent(amount).
        city.playback.playerCash -= amount;
        if (city.achievements) city.achievements->recordCashSpent(amount);
    }
    void setPlayerCash(int32_t amount) override { city.playback.playerCash = amount; }
    void lockAllWeapons() override { unbound("WeaponManager::lockAllWeapons 0x3319a1"); }
    void clearContextArmor() override { city.playback.playerArmor = 0; }
    // ScriptManager::isSkipButtonVisible: the production skip control is the startup cinematic's.
    bool skipButtonVisible() override { return city.startup.has_value() && city.startup->canSkip(); }
    void hideSkipButton() override { unbound("ScriptManager::hideSkipButton 0x33d195"); }
    int32_t scriptState(int32_t script) override
    {
        // findScript(id)->getState(): production has no ScriptManager script table. Scripts 90
        // and 91 (the busted and death cutscenes GSFailure starts) and 17 are not run by
        // production, so none is in Script::State2.
        unbound(script == 17 ? "Script 17 state" : script == 90 ? "Script 90 state" : "Script 91 state");
        return 0;
    }
    void lockSwitchWeapon() override { city.weaponSwitchLocked = true; }
    void unlockSwitchWeapon() override { city.weaponSwitchLocked = false; }
    void switchHudWeapon() override { unbound("CHudManager::switchWeapon 0x3238ad"); }
    int32_t cash() override { return city.reviveCash.amount; } // Cash::GetCash (Cash::update is unported)
    void showCash() override { city.reviveCash.visible = true; }
    int32_t animation(Animation which) override { return anim(which).animation; }
    void setAnimation(Animation which, int32_t id) override { anim(which).setAnim(id); }
    bool animationOver(Animation which) override { return anim(which).isAnimOver(sprite()); }
    void updateAnimation(Animation which, int32_t) override { anim(which).update(sprite()); }
    void clearTextString(int32_t slot) override { city.menuTexts.set({slot, false, -1, std::nullopt}); }
    int32_t keepWeaponsCost() override
    {
        throw std::logic_error("unbound host: WeaponManager::getKeepWeaponsWhenBustedCost 0x331a09 (no busted path)");
    }
    bool richAsCroesus() override
    {
        throw std::logic_error("unbound host: PlayerTest::isRichAsCroesus 0x300de5 (no busted path)");
    }
    // StateMachine::getInstance()->pushState<GSBustedMenu> 0x338bc9 is RetailWorldMissionFlowStateMachine
    // (world_host_mission_flow.h, OG-266) over the application StateMachine and RetailWorldSession's
    // GSBustedMenu host. The city playback runs neither (its StateMachine holds only the startup frames;
    // OG-151), and production has no arrest (playerUnknown424 is false), so a busted Revive never reaches it.
    void pushBustedMenu() override
    {
        throw std::logic_error("unbound host: StateMachine::pushState<GSBustedMenu> 0x338bc9: the city playback has no "
                               "RetailWorldSession (RetailWorldMissionFlowStateMachine::pushBustedMenu)");
    }

private:
    void unbound(const char* callee) { ++city.missionUnboundCalls[callee]; }
    RetailAnimObject& anim(Animation which) { return city.reviveAnimations[which == cashLost ? 0 : 1]; }
    const RetailSprite& sprite() const
    {
        // Revive's AnimObjects use CHudManager::reviveSprite, the huds.bsprite HUD sprite.
        if (!city.hudSprite) throw std::logic_error("Revive has no huds.bsprite.");
        return *city.hudSprite;
    }
    CityRender& city;
};

// Checkpoint (LevelObject) callees of one production marker.
class CityCheckpointHost final : public RetailCheckpointHost {
public:
    CityCheckpointHost(RetailCheckpoint& marker, std::array<float, 3> position, std::array<float, 3> camera)
        : marker(marker), where(position), eye(camera) {}
    std::array<float, 3> position() override { return where; }
    std::array<float, 3> cameraPosition() override { return eye; }
    void show() override { marker.show(*this); }
    void hide() override { marker.hide(*this); }
    // LevelObject::Update: the marker's animated mesh is posed by poseCityCheckpoint.
    void levelObjectUpdate(int32_t) override {}
    // The marker mesh is the checkpoint's scene node, always loaded (city_assets checkpoint meshes):
    // show/hide grab or drop it, which is whether the marker surfaces are drawn (bit 2).
    bool hasSceneNodePool() override { return true; }
    void grabSceneNode() override {}
    void dropSceneNode() override {}
    // GameObjectManager lists: production keeps no GameObjectManager lists for markers.
    void removeFromObjectList() override {}
    void addToGameObjects(int32_t) override {}
    void levelObjectEnable() override { throw std::logic_error("unbound host: LevelObject::enable (Checkpoint::enable)"); }
    bool tutorialsEnabled() override { throw std::logic_error("unbound host: Checkpoint::enable is not bound"); }
    int32_t metatype() override { throw std::logic_error("unbound host: Checkpoint::enable is not bound"); }
    int32_t missionFailureCount() override { throw std::logic_error("unbound host: Checkpoint::enable is not bound"); }
    bool inCinematic() override { throw std::logic_error("unbound host: Checkpoint::enable is not bound"); }
    void setTutorialIds(int32_t, int32_t) override { throw std::logic_error("unbound host: Checkpoint::enable is not bound"); }
    int32_t menuDepth() override { throw std::logic_error("unbound host: Checkpoint::enable is not bound"); }
    void menuPopAll() override { throw std::logic_error("unbound host: Checkpoint::enable is not bound"); }
    void menuPushTutorial() override { throw std::logic_error("unbound host: Checkpoint::enable is not bound"); }

private:
    RetailCheckpoint& marker;
    std::array<float, 3> where, eye;
};

void bindCityMission(CityRender& city)
{
    if (!city.missionHost) {
        auto host = std::make_unique<CityMissionHost>(city);
        city.missionManagerHost = host.get();
        city.missionHost = std::move(host);
        city.rewardHost = std::make_unique<CityRewardHost>(city);
        city.reviveHost = std::make_unique<CityReviveHost>(city);
    }
    if (!city.missionClock) city.missionClock.emplace(city.retailFrameRate);
}

void explodeCityMissionVehicle(CityRender& city, std::string_view name); // OG-307, defined below

// RetailMissionHooks::mission/missionHost/conditions for a Script VM site: ScriptManager's mission
// wrappers run the one Mission, whose condition objects are CityPlayback::missionConditions
// (OG-149: MissionRegisterCondition/MissionClearConditions go through Mission at every site).
void bindMissionLifecycle(CityRender& city, RetailMissionHooks& hooks)
{
    bindCityMission(city);
    hooks.mission = &city.mission;
    hooks.missionHost = city.missionHost.get();
    hooks.conditions = &city.playback.missionConditions;
    // OG-162: the Script VM's WantedLevelManager calls reach the one manager at every site.
    hooks.wanted = &city.wanted;
    // OG-307: Vehicle::explode 0x3130a1 of DestroyCar (106) and of SetUsUpTheBomb's condition (74, which
    // keeps a copy past this site: it captures only the CityRender).
    hooks.explodeVehicle = [&city](std::string_view name) { explodeCityMissionVehicle(city, name); };
}

// OG-331: the in-game MenuManager stack the Script VM's tutorial commands read and change, one owner for
// every site that binds ShowTutorial / HideTutorial.
//   ShowTutorial 47 (0x33abb8): MenuManager::setTutorialIds, then getState("Tutorial") 0x2e4229 ->
//     MenuState::GetDepth 0x2e7351 (+0x64, set by MenuState::Show, cleared by Hide); non-zero -> popAll(true)
//     0x2e6461; then push("Tutorial", true) 0x2e64bd.
//   HideTutorial 48 (0x33ab78): MenuManager::getDepth 0x2e465d (MenuFX +0xbc, +0xe4) > 0 -> popTo("Tutorial",
//     true, true) 0x2e6419, which pops down to and including the Tutorial state.
// The stack is the menu runtime's own MenuFX (city.menu, MenuManager::getDepth over RetailMenuManager) plus
// the Tutorial state, which production cannot push there (Menus::Tutorial::Show 0x2ea435 is unported): a
// script tutorial is a raster caption, and the shown caption flags (basketball, weapon shop, repair) are the
// one Tutorial state. Only scripts push in game (other in-game menus pause the ScriptManager), so the stack
// is that state alone; RetailMissionHooks reads menuDepth as both getDepth and the Tutorial GetDepth. The
// GSBlockingTutorial caption (hummerTutorialVisible) is a pushed GameState, not a MenuFX state.
int32_t cityScriptMenuDepth(CityRender& city)
{
    if (!city.menu)
        throw std::logic_error("unbound host: MenuManager::getDepth 0x002e465d: no in-game menu runtime "
                               "(MenuManager::getInstance 0x002e4895 has no MenuFX)");
    if (const int32_t fx = city.menu->menuManager().getDepth(); fx != 0)
        throw std::logic_error("unbound host: MenuManager::getDepth 0x002e465d: the in-game MenuFX stack holds " +
                               std::to_string(fx) + " state(s) beside the Tutorial caption (MenuManager::popTo "
                               "0x002e6419 / popAll 0x002e6461 over them are not modelled at the Script VM sites)");
    return city.basketballTutorialVisible || city.weaponShopTutorialVisible || city.repairTutorialVisible ? 1 : 0;
}

// The tutorial hooks of a Script VM site over that stack. `shown` is the caption the site's ShowTutorial
// pushes; RetailMissionHooks' menuPopTo / menuPopAll call hideTutorial only at a positive depth.
void bindCityScriptTutorialMenu(CityRender& city, RetailMissionHooks& hooks, bool CityRender::*shown)
{
    hooks.menuDepth = [&city] { return cityScriptMenuDepth(city); };
    hooks.showTutorial = [&city, shown](const CityScriptTutorial&) { city.*shown = true; };
    hooks.hideTutorial = [&city] { // MenuState::Hide of the one Tutorial state
        city.basketballTutorialVisible = false;
        city.weaponShopTutorialVisible = false;
        city.repairTutorialVisible = false;
    };
}

// OG-149: the route's MissionClearConditions and the production resets that delete the running
// attempt's conditions: ScriptManager::missionClearConditions 0x33e855 -> Mission::clearConditions.
void clearCityMissionConditions(CityRender& city)
{
    bindCityMission(city);
    retailMissionClearConditions(city.mission, *city.missionHost, city.playback.missionConditions);
}

// OG-149: a route's MissionRegisterCondition command: ScriptManager::missionRegisterCondition
// 0x33e869 -> Mission::registerCondition, then the condition list.
void registerCityMissionCondition(CityRender& city, const CityScriptCommand& command)
{
    bindCityMission(city);
    retailMissionRegisterCondition(city.mission, city.playback.missionConditions, command);
}

// ScriptManager::missionStart 0x33e8e9 (id, -1) of the title missionTitleIndex: Mission::start
// 0x3363d1 (states 1-3 are the title card). The first Mission::update follows in the next game
// update, as the MissionStart command runs after Mission::update in ScriptManager::update.
void beginMissionTitle(CityRender& city)
{
    bindCityMission(city);
    const auto* title = city.missionTitleSources.at(city.missionTitleIndex);
    if (!title) throw std::runtime_error("Missing retail mission title " + std::to_string(city.missionTitleIndex) + ".");
    if (!city.mission.start(*city.missionHost, static_cast<int32_t>(title->id), -1))
        throw std::runtime_error("Mission::start rejected retail mission " + std::to_string(title->id) + ".");
}

// MissionOver: ScriptManager::missionOver 0x33e889 -> Mission::end 0x336961 (state 5: the
// completion message in slot 9, PlayerTest::addCash -> CHudManager::reward, the achievements,
// priority audio 25 and the ambient loop), then bIsInCutscene = false. These sites are the
// MissionOver commands of the cinematic tracks (missionOverMs); the Script VM sites reach
// Mission::end through RetailMissionHooks::mission.
void completeOpeningMission(CityRender& city, size_t mission, const CityMissionTitle& title)
{
    bindCityMission(city);
    const auto current = city.mission.fields().currentMissionId;
    if (current >= 0 && current != static_cast<int32_t>(title.id))
        std::cerr << "MissionOver of title " << mission << " (mission " << title.id << ") ends the running mission "
                  << current << ".\n";
    city.mission.end(*city.missionHost);
    city.missionHost->clearInCutscene();
}

// OG-123/OG-147: the message172 calls Mission and Revive made (RetailMissionTextState), presented
// through the Message port in call order: Message::setMessage(id, duration, slot) 0x329189 for a
// new request and Message::clearMessage(bool) 0x328e7d for a new clear. stepCityMission feeds after
// every game update, so at most one of the two is new between feeds there.
void feedCityHudMessage(CityRender& city)
{
    if (!city.hudSprite) return;
    const auto& text = city.scriptMissionText;
    if (text.hudRequests != city.hudMessageRequests) {
        city.hudMessageRequests = text.hudRequests;
        city.hudMessage.setMessage(text.hud.textId, text.hud.durationMs, text.hud.slot);
    }
    if (text.hudClears != city.hudMessageClears) {
        city.hudMessageClears = text.hudClears;
        city.hudMessage.clearMessage(text.hudClearAnimation);
    }
}
// OG-123/OG-147: the CHudManager::update components production presents, one retail HUD update per
// 1000 / retailFrameRate ms: message172 (Message::update) and reward (Reward::update), in
// regUpdatableComponents order. Message::update's MenuManager::setText calls land in menuTexts.
void updateCityHud(CityRender& city, double deltaMs)
{
    if (!city.hudSprite) return;
    feedCityHudMessage(city);
    const double step = 1000.0 / city.retailFrameRate;
    city.hudMessageStepMs += std::clamp(deltaMs, 0., 250.);
    std::vector<RetailHudText> texts;
    // OG-162: CHudManager::show/hide (CityRender::hudVisible) show and hide the +164 WantedMeter
    // with the active IHud (CWalkingHud and CDrivingHud both include it, flag bit 14).
    if (city.wantedMeter) {
        if (city.hudVisible) city.wantedMeter->show();
        else city.wantedMeter->hide();
    }
    for (; city.hudMessageStepMs >= step; city.hudMessageStepMs -= step) {
        // OG-162: CHudManager::update runs WantedMeter::update(double) 0x32c851 before message172
        // (regUpdatableComponents order); it reads WantedLevelManager +72.
        if (city.wantedMeter) city.wantedMeter->update(*city.hudSprite, city.wanted.manager().copCount);
        // Message::update clears the message while ScriptManager::isInCinematic.
        city.hudMessage.update(*city.hudSprite, step, cityInCinematic(city), texts);
        if (city.rewardHost) city.reward.update(*city.rewardHost, step);
    }
    for (const auto& text : texts) city.menuTexts.set(text);
}

// The caption the port's opening and route presentation shows this frame. The conditions are the
// port's own route state, not decompiled MenuFX or Message logic. A cutscene dialogue line goes to
// MenuManager slot 2 (txtCutsceneDialog), a route objective to slot 9 (txtMissionObjective), and a
// tutorial stays a raster caption (the original's BlockingTutorial widget is not ported).
struct CityCaptionSelection {
    std::optional<size_t> caption;            // city.captions index: a movement tutorial raster
    const CityDialogue* dialogue = nullptr;   // the active cutscene line (slot 2)
    const CityTexture* tutorial = nullptr;    // a route tutorial raster
    const std::string* objective = nullptr;   // the route objective text (slot 9)
};

CityCaptionSelection selectCityCaptions(const CityRender& city)
{
    CityCaptionSelection selected;
    const auto* vehicle = city.playback.vehicle ? &*city.playback.vehicle : nullptr;
    const auto elapsedMs = city.playback.elapsedMs;
    const auto* missionScene = city.activeMissionCinematic;
    std::optional<size_t> caption;
    if (const auto& checkpoint = city.opening.checkpoint; !city.playback.activeDialogue && checkpoint) {
        const auto index = city.opening.dialogue.size();
        const auto after = city.playback.timeAfterCheckpointMs;
        const auto& route = city.opening.payphone;
        if (route && city.playback.payphoneActive && !city.playback.payphoneReached)
            caption = index + 3;
        else if (route && !city.playback.payphoneActive && city.playback.enteredVehicle &&
                 city.playback.timeAfterEntryMs >= route->destination.tutorial.startMs)
            caption = index + 2;
        else if (after && *after >= checkpoint->nextTutorial.startMs && !city.playback.enteredVehicle)
            caption = index + 1;
        else if (!after && elapsedMs >= checkpoint->tutorial.startMs)
            caption = index;
    }
    selected.dialogue = city.playback.activeDialogue
        ? &city.opening.dialogue[*city.playback.activeDialogue] : nullptr;
    if (city.payphoneCinematic) {
        caption.reset();
        selected.dialogue = nullptr;
        if (const auto line = city.payphoneCinematic->activeDialogue())
            selected.dialogue = &city.opening.payphone->cinematicDialogue[*line];
    }
    if (city.postFightCinematic) {
        caption.reset();
        selected.dialogue = nullptr;
        if (const auto line = city.postFightCinematic->activeDialogue())
            selected.dialogue = &missionScene->dialogue[*line];
    }
    const bool failed = city.playback.missionFailure.has_value();
    const auto currentTitle = missionTitleIndexOf(city, city.mission.fields().currentMissionId);
    if ((city.missionDraw.introFrame && currentTitle) || failed || selected.dialogue) return selected;
    const bool cooperNextDrive = city.missionTitleIndex == 4;
    const auto* next = city.opening.payphone && city.opening.payphone->postFight.nextCheckpoint
        ? &*city.opening.payphone->postFight.nextCheckpoint : nullptr;
    const auto text = [](const std::string& objective) { return objective.empty() ? nullptr : &objective; };
    const auto* objective = static_cast<const std::string*>(nullptr);
    if (caption) selected.caption = caption;
    else if (city.hummerTutorialVisible && city.hummerTutorial.descriptor)
        selected.tutorial = &city.hummerTutorial;
    else if (city.weaponShopTutorialVisible && city.weaponShopTutorial.descriptor)
        selected.tutorial = &city.weaponShopTutorial;
    else if (!next) {
        if (city.payphoneGameplayMs && !city.payphoneRevealMs && city.payphoneLockScript)
            objective = text(city.opening.payphone->gameplayObjective);
    } else if (city.returningToLc && city.hummerRouteScript)
        objective = text(city.hummerRouteMarker ? next->returnToLcObjective : next->returnToHummerObjective);
    else if (city.repairTutorialVisible && city.repairTutorial.descriptor)
        selected.tutorial = &city.repairTutorial;
    else if (city.script19ReturnMarker)
        objective = text(next->script19ReturnObjective);
    else if (city.script19FightObjectiveActive)
        objective = text(next->script19FightObjective);
    else if (city.missionCarDriveScript && city.missionTitleIndex == 11)
        objective = text(city.missionCarDriveObjectiveActive ? next->script33DriveObjective : next->script33EntryObjective);
    else if (city.missionCarDriveScript)
        objective = text(city.missionTitleIndex == 10 ? next->script20DriveObjective :
            city.missionCarDriveObjectiveActive ? next->script19DriveObjective : next->script19VehicleObjective);
    else if (city.vanPoliceEscapeScript)
        objective = text(city.vanEscapeCleared ? next->vanEscapeClearedObjective :
            city.vanEnteredForEscape ? next->vanLosePoliceObjective : next->vanPoliceObjective);
    else if (city.vanPoliceWaitScript && text(next->vanPoliceWaitObjective))
        objective = text(next->vanPoliceWaitObjective);
    else if (city.vanProtectionScript && text(next->vanProtectObjective))
        objective = text(next->vanProtectObjective);
    else if (city.vanDriveScript && text(next->vanDriveObjective))
        objective = text(city.vanDriveLeg == 3 ? next->vanFourthDriveObjective : next->vanDriveObjective);
    else if (city.vanReentryScript && city.vanDriveLeg == 3)
        objective = text(next->vanFinalEntryObjective);
    else if (city.vanAcquisitionScript && text(next->vanMissionObjective))
        objective = text(next->vanMissionObjective);
    else if (city.elToroDriveScript && text(next->elToroDriveObjective))
        objective = text(next->elToroDriveObjective);
    else if (city.elToroDestinationScript && text(next->elToroObjective))
        objective = text(next->elToroObjective);
    else if (city.script36PickupScript && vehicle && vehicle->health > 0 && city.script36PickupMs >=
             city.script36Debrief->motions.back().travel.startMs - city.script36Debrief->durationMs)
        objective = text(next->script36PickupObjective);
    else if (city.script36Travel && city.nextMissionMarker)
        objective = text(next->script36TravelObjective);
    else if (city.script32Unlocked && city.nextMissionMarker)
        objective = text(next->script32Objective);
    else if (city.script20RetreatScript)
        objective = text(next->script20RetreatObjective);
    else if (city.taggedFightScript && city.missionTitleIndex == 12)
        objective = text(city.script36SecondFight ? next->script36SecondFightObjective : next->script36FightObjective);
    else if (city.taggedFightScript && city.missionTitleIndex == 10)
        objective = text(next->script20FightObjective);
    else if (city.taggedFightScript && city.missionTitleIndex == 7 && text(next->elToroFightObjective))
        objective = text(next->elToroFightObjective);
    else if (city.deliveryScript && text(next->deliveryObjective))
        objective = text(next->deliveryObjective);
    else if (city.repairDriveScript && text(next->repairDriveObjective))
        objective = text(next->repairDriveObjective);
    else if (city.postBasketballEscapeScript && text(next->postBasketballAmbushObjective))
        objective = text(next->postBasketballAmbushObjective);
    else if ((city.postBasketballRouteScript || city.postBasketballVehicleScript) &&
             text(next->postBasketballObjective))
        objective = text(next->postBasketballObjective);
    else if (city.basketballRouteScript && text(next->brawlNextObjective))
        objective = text(next->brawlNextObjective);
    else if (city.basketballTutorialVisible && city.basketballTutorial.descriptor)
        selected.tutorial = &city.basketballTutorial;
    else if (city.taggedFightScript && city.missionTitleIndex == 5 && text(next->basketballFightObjective))
        objective = text(next->basketballFightObjective);
    else if (city.taggedFightScript && text(next->cooperNextFightObjective))
        objective = text(next->cooperNextFightObjective);
    else if (cooperNextDrive && city.hummerRouteMarker && text(next->cooperNextDriveObjective))
        objective = text(next->cooperNextDriveObjective);
    else if (!cooperNextDrive && city.postLcIntroFinished && city.hummerRouteScript && text(next->postLcDriveObjective))
        objective = text(next->postLcDriveObjective);
    else if (city.locoCooperScript && text(next->locoCooperObjective))
        objective = text(next->locoCooperObjective);
    else if (city.locoGuardScript && text(next->locoNextObjective))
        objective = text(next->locoNextObjective);
    else if (city.postLcFightScript && text(next->postLcFightObjective))
        objective = text(next->postLcFightObjective);
    else if (city.postLcWalkScript && text(next->postLcConfrontationObjective))
        objective = text(next->postLcConfrontationObjective);
    else if (city.postLcAmbushFinished && text(next->postLcAmbushObjective))
        objective = text(next->postLcAmbushObjective);
    else if (city.weaponShopDrive && city.hummerRouteScript && text(next->weaponShopObjective))
        objective = text(next->weaponShopObjective);
    else if (city.playback.nextMissionVehicleActive && !city.playback.nextMissionVehicleAcquired &&
             text(next->vehicleObjective))
        objective = text(next->vehicleObjective);
    else if (city.payphoneGameplayMs && !city.payphoneRevealMs && city.payphoneLockScript)
        objective = text(city.opening.payphone->gameplayObjective);
    selected.objective = objective;
    return selected;
}

// OG-150/OG-146: the Texts slots production presents go to the menu runtime's
// MenuManager::setText: StringManager, the field's visibility, RenderFX::SetText ->
// set_text_value(text, html = true) and the original edit_text layout (slot 2 also moves the field
// above the dialog bottom). Slot 2 is the active cutscene line (the Dialog command's
// setTextId(2, id)), else the menuTexts request. Slot 9 is the menuTexts request (message172,
// Mission::end) while it shows a text; otherwise the route objective caption. Slot 11 is the
// menuTexts request (message172's mission title). When a request changes, the Texts clip is
// rasterised into the layer presentCity draws after the HUD.
void syncCityMenuTexts(CityRender& city, const CityCaptionSelection& captions)
{
    if (!city.menu) return;
    const auto request = [&](int32_t slot) {
        const auto found = city.menuTexts.slots.find(slot);
        return found != city.menuTexts.slots.end() ? found->second : RetailHudText{slot, true, -1, std::nullopt};
    };
    std::array<RetailHudText, 3> requests{request(2), request(9), request(11)};
    if (captions.dialogue) requests[0] = {2, false, -1, captions.dialogue->text};
    const bool messageShown = requests[1].byId ? requests[1].id != -1 : requests[1].text.has_value();
    if (!messageShown && captions.objective) requests[1] = {9, false, -1, *captions.objective};
    bool changed = false;
    for (size_t i = 0; i < requests.size(); ++i) {
        if (city.menuSlots[i] && *city.menuSlots[i] == requests[i]) continue;
        city.menuSlots[i] = requests[i];
        city.menu->setText(requests[i]);
        changed = true;
    }
    // The Dialog command 0x33ad44 calls MenuManager::showDialogArrow 0x2e41cd with every new line
    // and hideDialogArrow 0x2e41a9 when it clears slot 2 (SCRIPT_VM.md).
    const bool arrow = captions.dialogue != nullptr;
    if (city.menuDialogArrow != arrow) {
        city.menuDialogArrow = arrow;
        city.menu->setDialogArrow(arrow);
        changed = true;
    }
    if (!changed) return;
    city.menuTextLayerVisible = city.menu->textVisible(2) || city.menu->textVisible(9) ||
        city.menu->textVisible(11) || city.menu->dialogArrowVisible();
    if (!city.menuTextLayerVisible) return;
    auto& vk = city.context;
    check(VK_CALL(vkDeviceWaitIdle)(vk.device), "vkDeviceWaitIdle (menu texts)");
    auto& layer = city.menuTextLayer;
    if (layer.view) VK_CALL(vkDestroyImageView)(vk.device, layer.view, nullptr);
    if (layer.image) VK_CALL(vkDestroyImage)(vk.device, layer.image, nullptr);
    if (layer.memory) VK_CALL(vkFreeMemory)(vk.device, layer.memory, nullptr);
    layer.view = VK_NULL_HANDLE;
    layer.image = VK_NULL_HANDLE;
    layer.memory = VK_NULL_HANDLE;
    uploadCityTexture(vk, layer, city.menu->drawTexts());
    writeCityTextureDescriptor(city, layer, city.sampler);
}

// Opening smoke fixtures: the Mission, HUD and player state a fixture's MissionStart or MissionOver
// changes, so the fixture can present it and then put the walkthrough state back.
struct CityMissionSnapshot {
    RetailMission::Fields mission;
    RetailMissionTextState text;
    RetailMissionIntro intro;
    RetailMenuTexts menuTexts;
    RetailReward reward;
    RetailAnimObject rewardAnimation;
    CityRender::HudCash rewardCash;
    RetailHudMessage hudMessage;
    uint32_t hudMessageRequests, hudMessageClears;
    double hudMessageStepMs;
    std::optional<RetailMissionClock> clock;
    int32_t playerCash;
    std::array<bool, 13> paid;
    std::optional<RetailAchievementState> achievements;
    RetailWantedState wanted;
    size_t rewardIndex;
    bool hudVisible, touchScreenInputs, inCutscene;
};

CityMissionSnapshot snapshotCityMission(const CityRender& city)
{
    return {city.mission.fields(), city.scriptMissionText, city.missionIntro, city.menuTexts, city.reward,
            city.rewardAnimation, city.rewardCash, city.hudMessage, city.hudMessageRequests, city.hudMessageClears,
            city.hudMessageStepMs, city.missionClock, city.playback.playerCash, city.playback.openingMissionsPaid,
            city.achievements, city.wanted, city.missionRewardIndex, city.hudVisible, city.touchScreenInputs,
            city.scriptInCutscene};
}

void restoreCityMission(CityRender& city, const CityMissionSnapshot& saved)
{
    city.mission.setFields(saved.mission);
    city.scriptMissionText = saved.text;
    city.missionIntro = saved.intro;
    city.menuTexts = saved.menuTexts;
    city.reward = saved.reward;
    city.rewardAnimation = saved.rewardAnimation;
    city.rewardCash = saved.rewardCash;
    city.hudMessage = saved.hudMessage;
    city.hudMessageRequests = saved.hudMessageRequests;
    city.hudMessageClears = saved.hudMessageClears;
    city.hudMessageStepMs = saved.hudMessageStepMs;
    city.missionClock = saved.clock;
    city.playback.playerCash = saved.playerCash;
    city.playback.openingMissionsPaid = saved.paid;
    city.achievements = saved.achievements;
    city.wanted = saved.wanted;
    city.missionRewardIndex = saved.rewardIndex;
    city.hudVisible = saved.hudVisible;
    city.touchScreenInputs = saved.touchScreenInputs;
    city.scriptInCutscene = saved.inCutscene;
}
// One production frame of the ScriptManager::update statements that reach Mission, the intro
// animation and Revive, one call per retail game update. Returns true when the title card ended
// (Mission left state 2) in this frame.
bool stepCityMission(CityRender& city, double deltaMs, bool pressed)
{
    bindCityMission(city);
    city.missionScreenPressed = pressed;
    bool titleEnded = false;
    for (const auto elapsed : city.missionClock->advance(deltaMs)) {
        const bool intro = city.mission.getState() == 2;
        city.missionManager.update(city.mission, *city.missionHost, *city.missionManagerHost, elapsed);
        feedCityHudMessage(city);
        titleEnded |= intro && city.mission.getState() != 2;
    }
    city.missionScreenPressed = false;
    return titleEnded;
}

// OG-140: the production answers to the PlayerTest car-interaction callees. The native door
// animation (CityPlayback::drive, CityVehiclePose::doorAction) already plays the clips, door
// sounds, camera transitions and seating these callees perform in the original, so their
// presentation calls change nothing here; each method names the production field it reads or
// writes, or the native owner of its effect (SCRIPT_VM.md, "PlayerTest +372").
// OG-269: production has no RetailPlayerObject, RetailVehicle or RetailWorldPlayerHost to route these
// callees to (the cars are CityVehiclePose, the player a CityPlayerPose). A callee whose effect the
// playback supplies goes through playbackCar / playbackPlayer, which name that owner and refuse a
// call it cannot answer (no native car, or a car other than the production one); a callee the
// playback has no presentation for (the jump-out / thrown-out exits, a driver Character, the HUD
// weapon switch) throws naming the original.
CityCameraScene cityCameraScene(CityRender& city);

// OG-255: the object word of an opening actor name (interned; never the empty word).
RetailPlayerObjectWord cityPlayerObjectWord(CityRender& city, std::string_view name)
{
    auto& names = city.scriptPlayerObjectNames;
    const auto found = std::find(names.begin(), names.end(), name);
    if (found != names.end()) return RetailPlayerObjectWord(static_cast<uint64_t>(found - names.begin()) + 1);
    names.emplace_back(name);
    return RetailPlayerObjectWord(names.size());
}
// The opening actor name of an object word; the empty word or a word this table never issued throws.
const std::string& cityPlayerObjectName(const CityRender& city, RetailPlayerObjectWord word, const char* callee)
{
    const auto& names = city.scriptPlayerObjectNames;
    if (!word || word.id() > names.size())
        throw RetailScriptError(std::string("unbound host: ") + callee + " (object word " + std::to_string(word.id()) +
                                " names no opening actor)");
    return names[static_cast<size_t>(word.id() - 1)];
}

class CityPlayerCarHost final : public RetailPlayerHost {
public:
    explicit CityPlayerCarHost(CityRender& owner) : city(owner) {}

    RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord vehicle) override
    {
        const auto& clips = characterClips();
        RetailPlayerVehicleFields fields;
        // getEnterAnim/getExitAnim/getCloseDoorAnim: the Car text fields the native clips were
        // loaded from (city_assets bindVehiclePlayer: "<name>_left"/"<name>_right").
        fields.enterAnim = sideless(clips[0].enter.name);
        fields.exitAnim = sideless(clips[0].exit.name);
        fields.closeDoorAnim = sideless(clips[0].close.name);
        // isDoorClosed/isDoorOpened: the door is open once its car_open_door clip has played,
        // until the close-door clip ends (CityVehiclePose::doorAction).
        if (const auto& car = city.playback.vehicle; car && car->doorAction && !car->doorAction->exiting &&
                                                     car->doorAction->elapsedMs >= clips[car->doorAction->side].open.durationMs)
            (car->doorAction->side == 0 ? fields.leftDoorClosed : fields.rightDoorClosed) = false;
        // The production cars carry no driver Character (Vehicle +0x2b8 stays NULL).
        // entry/doorAnimationScale (+308/+312) are not loaded natively; the native clips play at
        // their authored rate, so these values never reach a production animation.
        fields.immobilized = immobilizedCar == vehicle;
        return fields;
    }
    bool isInCinematic() override { return city.scriptPlayerCinematic; }
    // ScriptManager::skipCutscene acts only in a cinematic; a cutscene skip in the script that
    // reaches stopDriving is not visible to this host (it only selects resetCollisions or the
    // deferred Character +256 reset, which the native player collision does not read).
    bool areBlockingCommandsSkipped() override { return false; }
    void playerDrives(RetailPlayerObjectWord vehicle) override
    {
        // ScriptManager::playerDrives 0x33d141: the vehicle-name banner (+0x34 AnimObject SetAnim(25) and
        // +0x50 = 3000 for a car whose +424 is not -1; NULL or a cinematic: SetAnim(-1), +0x50 = 0,
        // MenuManager::setText(0, -1)). The native body is RetailScriptManager::playerDrives over the K29
        // RetailWorldScriptManagerHost +0x34 AnimObject, which production does not compose (world_session's
        // ScriptManager::update has no composed owner): counted in missionUnboundCalls (OG-269 review).
        if (vehicle) playbackCar(vehicle, "ScriptManager::playerDrives 0x0033d141");
        unbound(vehicle && !isInCinematic() ? "ScriptManager::playerDrives 0x33d141 (car: banner SetAnim(25), +0x50 = 3000 unless +424 == -1)"
                        : "ScriptManager::playerDrives 0x33d141 (NULL or cinematic: banner SetAnim(-1), MenuManager::setText(0, -1))");
    }
    // CControlManager::lock 0x32d1bd / unlock 0x32d445: CityPlayback::drive returns before it reads the
    // input while the door animation (doorAction) plays.
    void lockControls() override { playbackPlayer("CControlManager::lock 0x0032d1bd"); }
    void unlockControls() override { playbackPlayer("CControlManager::unlock 0x0032d445"); }
    void enterCar(bool changeCamera) override
    {
        // CControlManager::enterCar: PlayerTest::startDriving, then (OG-148) the CameraManager
        // switch enterMode(2, vehicle, 0.1, 0).
        city.scriptPlayerCar.startDriving(*this);
        if (changeCamera && city.playback.vehicle)
            cityCameraEnterMode(city.camera, cityCameraScene(city), 2, CityCameraWorld::vehicle, 0.1f, 0);
    }
    void exitCar(bool restoreCamera) override
    {
        // CControlManager::exitCar: restoreWalkingCamera = enterMode(0, player, 0.3, 0) (OG-148).
        if (restoreCamera)
            cityCameraEnterMode(city.camera, cityCameraScene(city), 0, CityCameraWorld::player, 0.3f, 0);
    }
    // CHudManager::switchWeapon() 0x3238ad: PlayerTest case 5 calls it only when the weapon is not usable
    // from the vehicle, which weaponUsableFromVehicle never answers (the native HUD shows no weapon).
    void switchHudWeapon() override
    {
        throw RetailScriptError("unbound host: CHudManager::switchWeapon 0x003238ad (no production HUD weapon)");
    }
    // OG-148: the PlayerTest CameraManager calls on the world's manager.
    void cameraFollowPlayer() override
    {
        cityCameraEnterMode(city.camera, cityCameraScene(city), 0, CityCameraWorld::player, 0.0f, 1);
    }
    void cameraGoBehind(RetailPlayerObjectWord object) override
    {
        // OG-174: goBehind(+368). initDriving 0x301911 stores +312 (the car in proximity) into
        // +368 just before this call, so the object is the car the player is entering. The one
        // production car with a camera identity is the player car (CityCameraWorld::vehicle);
        // any other name has no camera object and stays unbound. OG-253: a NULL +312 passes NULL,
        // which CameraManager::goBehind 0x332201 takes (FollowCamera::goBehind 0x3339bd returns on
        // it; the 0.3 s transitions still start): retailCameraNull.
        if (!object) {
            cityCameraGoBehind(city.camera, cityCameraScene(city), retailCameraNull);
            return;
        }
        const auto& car = city.playback.vehicle;
        if (!car || !city.opening.vehicleActor || city.opening.actors.at(*city.opening.vehicleActor).name !=
                                                               cityPlayerObjectName(city, object, "CameraManager::goBehind"))
            throw RetailScriptError("unbound host: CameraManager::goBehind (" +
                                    cityPlayerObjectName(city, object, "CameraManager::goBehind") + ", no camera object)");
        cityCameraGoBehind(city.camera, cityCameraScene(city), CityCameraWorld::vehicle);
    }
    void cameraGoToSide(bool left) override { cityCameraGoToSide(city.camera, cityCameraScene(city), left); }
    void setTouchScreenInputs(bool enabled) override { city.camera.manager.setTouchScreenInputs(enabled); }
    // EventManager::raise(EvPlayer(id)) 0x35494d. OG-162: its one production receiver is the
    // WantedLevelManager (attached to 22), whose onEvent 0x343141 reads the +8 state.
    void raisePlayerEvent(int32_t id) override { city.wanted.onEvent({retailWantedEvPlayer, id, 0}); }
    void playSound(int32_t sound, bool loop) override
    {
        // SoundManager::playEx with +140 set is RetailAudio::play (AUDIO.md).
        if (!city.audio || sound < 0) return;
        try {
            city.audio->play(static_cast<unsigned>(sound), loop);
        } catch (const std::runtime_error& error) {
            std::cerr << error.what() << '\n';
        }
    }
    void stopSound(int32_t sound) override
    {
        if (!city.audio || sound < 0) return;
        city.audio->playScriptCue({0, static_cast<uint32_t>(sound), CityAudioAction::stop});
    }
    // GS3DStuff::s_vehicle (OG-179: held here as doorVehicle). Its reader, GS3DStuff::initializeDriver,
    // is unported: the production cars carry no NPC driver.
    void setDoorVehicle(RetailPlayerObjectWord vehicle) override { doorVehicle = vehicle; }
    bool switchCombatAnimation() override { return false; } // drive() blocks punches during doorAction
    bool isCurrentAnimation(int32_t id) override { return city.scriptPlayerCar.currentAnimation == id; }
    // getSpecificAnimation's request 165 (idle): the native player has no Character weapon or
    // +212 model context; the id is only compared with the door animation ids, which it never is.
    int32_t specificAnimation(int32_t id) override { return id; }
    void setAnimation(RetailPlayerObjectWord actor, int32_t id, float, bool, bool, bool) override
    {
        // Another Character is only the car's driver (the pull-driver / eject cases), and the
        // production cars carry no driver (vehicleFields leaves it NULL).
        if (actor)
            throw RetailScriptError("unbound host: Character::setAnimation on " +
                                    cityPlayerObjectName(city, actor, "Character::setAnimation") +
                                    " (no production driver Character)");
        characterSetAnimation(id); // the clip the door animation plays
    }
    void setAnim(int32_t id, bool, bool, bool, float) override { characterSetAnimation(id); }
    // Character::removeCollisions / resetCollisions: the production player has no collision body; the
    // pose follows the door animation and the seat (vehicleCharacterTransform).
    void removeCollisions() override { playbackPlayer("Character::removeCollisions"); }
    void resetCollisions() override { playbackPlayer("Character::resetCollisions"); }
    // Character::positionInVehicle: vehicleCharacterTransform seats the player from the car pose.
    void positionInVehicle(bool) override { playbackPlayer("Character::positionInVehicle"); }
    // getAbsolutePosition(door dummy), SetPosition: vehicleCharacterTransform places the player at the
    // door of the car_open_door clip.
    void moveToDoor(RetailPlayerObjectWord vehicle, RetailPlayerDoor) override
    {
        playbackCar(vehicle, "PlayerTest::updateCarInteraction door placement (ISceneNode::getAbsolutePosition)");
    }
    // b2Body::SetXForm / LevelObject::GetRight: only the jump-out (+372 9) and thrown-out (+372 14) exits
    // call them. CityPlayback::drive has no presentation for either (its exit waits for |speed| < 90 and
    // plays car_exit_car), so they have no production owner.
    void syncBodyToPosition() override
    {
        throw RetailScriptError("unbound host: b2Body::SetXForm (PlayerTest jump-out / thrown-out exit: no production presentation)");
    }
    void faceAwayFromVehicleRight(RetailPlayerObjectWord vehicle) override
    {
        throw RetailScriptError("unbound host: LevelObject::GetRight (" +
                                cityPlayerObjectName(city, vehicle, "LevelObject::GetRight") +
                                ", PlayerTest jump-out / thrown-out exit: no production presentation)");
    }
    // rotationFromTo(up, node Z) * GetRotation (RetailPlayerObject::alignRotationToSceneUp on the
    // canonical Player): CityPlayerPose carries only a yaw, so its node Z is the scene up and the
    // original's correction is the identity rotation.
    void alignRotationToSceneUp() override { playbackPlayer("PlayerTest::switchAnim alignRotationToSceneUp (rotationFromTo 0x002f03a1)"); }
    // GetRotation(vehicle) * (0, 0, pi/2) into the player scene: vehicleCharacterTransform derives the
    // seated / exiting player from the car pose.
    void rotateSceneToVehicle(RetailPlayerObjectWord vehicle) override
    {
        playbackCar(vehicle, "PlayerTest::stopDriving ISceneNode::setRotation (vehicle rotation)");
    }
    // PhysicAttributes::SetPhysicInfo from the car: CityPlayback::drive's exit stores the player's
    // groundTriangle from the exit point's ground contact.
    void copyVehiclePhysicInfo(RetailPlayerObjectWord vehicle) override
    {
        playbackCar(vehicle, "PhysicAttributes::SetPhysicInfo (PlayerTest::stopDriving)");
    }
    void setTarget(bool changeCamera) override
    {
        // PlayerTest::_SetTarget(0, changeCamera). The native lock target is cleared by the fight
        // sites; the camera part (OG-148) returns to follow in mode 1, or with changeCamera when
        // flags240 & 0xfe is clear: enterMode(0, player, 0.3, 0).
        auto& manager = city.camera.manager;
        if (manager.mode == 1 || (changeCamera && !(city.scriptPlayerCar.flags240 & 0xfeu)))
            cityCameraEnterMode(city.camera, cityCameraScene(city), 0, CityCameraWorld::player, 0.3f, 0);
    }
    int32_t ambientSound() override { return 101; } // PlayerTest::getAmbientSound: context 0 (every script site passes 0)
    // getWeapon()->show / hide: the door, seat and exit clips are drawn without a weapon attachment.
    void showWeapon(bool) override { playbackPlayer("PlayerTest::getWeapon Weapon::show / hide"); }
    bool weaponUsableFromVehicle() override { return true; } // the native HUD shows no weapon while driving
    // PlayerTest::hideMesh 0x300d85 / showMesh 0x301595: vehicleCharacterFrame draws the seated player.
    void hideMesh() override { playbackPlayer("PlayerTest::hideMesh 0x00300d85"); }
    void showMesh() override { playbackPlayer("PlayerTest::showMesh 0x00301595"); }
    void justStoleCar(RetailPlayerObjectWord vehicle) override
    {
        // PlayerTest::justStoleCar 0x301759: NULL returns. Otherwise AchievementManager::recordCarStolen
        // only for a car not yet stolen, with no name (+0x1c) and flags344 bit 16 clear; the production
        // car is the named opening actor, so the record is skipped. Vehicle::setHasBeenStolen 0x307fa1
        // (+hasBeenStolen, read only by this gate) and resetPreviousPos 0x309d2d (the Box2D body position)
        // have no CityVehiclePose word: counted in missionUnboundCalls (OG-269 review).
        if (!vehicle) return; // 0x301764
        playbackCar(vehicle, "PlayerTest::justStoleCar 0x00301759");
        unbound("PlayerTest::justStoleCar 0x301759 (Vehicle::setHasBeenStolen 0x307fa1, resetPreviousPos 0x309d2d)");
    }
    // PlayerTest::setVehicle 0x301f01: Character::setVehicle (RetailPlayer::vehicle); NULL returns. For a car
    // other than PlayerTest +316 the GameObjectManager spawn-type bookkeeping (RemoveGameObjectOfType /
    // AddGameObjectOfType(11) 0x314f01 / 0x314eed): production has no GOM, counted per call in
    // missionUnboundCalls. OG-320: then setLastUsedVehicle 0x301ebd: Vehicle::rent(false) of a previous car
    // whose flags344 has 0x10000 (0x301ec8), then +316 = vehicle (0x301ed4). Vehicle::rent(true) is called only
    // by Menus::ServiceCarRental::Update (0x2eb31e); production has no rental service, so no production car
    // carries the rented bit and the rent(false) branch is never taken. +316 is
    // CityRender::scriptPlayerLastUsedVehicle, which GS3DStuff::checkForDespawn reads (cityReleasedCarCheck).
    void setVehicle(RetailPlayerObjectWord vehicle) override
    {
        if (!vehicle) return; // 0x301f16
        playbackCar(vehicle, "PlayerTest::setVehicle 0x00301f01");
        // 0x301f1e: the bookkeeping is skipped for the car that is already +316.
        if (city.scriptPlayerLastUsedVehicle != vehicle)
            unbound("PlayerTest::setVehicle 0x301f01 (GameObjectManager spawn type 11)");
        city.scriptPlayerLastUsedVehicle = vehicle; // setLastUsedVehicle 0x301ebd: +316
    }
    // OG-332: libc lrand48 (PlayerTest.cpp:710 / :886 driver sounds) draws from CityRender::random48.
    uint32_t lrand48() override
    {
        if (!city.random48) throw RetailScriptError("unbound host: lrand48 (no application RetailRandom48 stream)");
        return static_cast<uint32_t>(city.random48->lrand48());
    }
    int32_t metatype(RetailPlayerObjectWord object) override
    {
        throw RetailScriptError("unbound host: LevelObject::GetMetatype 0x00316a51 (" +
                                cityPlayerObjectName(city, object, "LevelObject::GetMetatype") + ")");
    }
    // Vehicle::immobilize 0x30a231 / mobilize 0x30a3e5 (the bodies are RetailVehicle::immobilize /
    // mobilize, OG-252). The production car is a CityVehiclePose without Box2D bodies: unless blocking
    // commands are skipped (areBlockingCommandsSkipped above: never), +1006 = 1 / 0 (immobilizedCar), then
    // vt+0x70 Stop (Vehicle::Stop 0x309ead: the playback speed, as vehicleStop). The zero / restored masses
    // have no playback body; CityPlayback::drive reads no input while the door animation plays.
    void immobilize(RetailPlayerObjectWord vehicle) override
    {
        auto& car = playbackCar(vehicle, "Vehicle::immobilize 0x0030a231");
        immobilizedCar = vehicle;
        car.speed = 0;
    }
    void mobilize(RetailPlayerObjectWord vehicle) override
    {
        auto& car = playbackCar(vehicle, "Vehicle::mobilize 0x0030a3e5");
        immobilizedCar.reset();
        car.speed = 0;
    }
    // Vehicle::openDoor 0x313a7d: CityPlayback::drive starts the car_open_door door clip and its sound
    // (CityDoorSounds::opening, playEx 122) at the enter press, before this callee.
    void openDoor(RetailPlayerObjectWord vehicle, bool) override { playbackCar(vehicle, "Vehicle::openDoor 0x00313a7d"); }
    void openDoorFromInside(RetailPlayerObjectWord vehicle, bool) override
    {
        // Vehicle::openDoorFromInside 0x3139f9: the car_exit_car door clip. An exit PlayerTest started
        // itself (a script's ActorGetOut): the native exit animation runs from
        // CityPlayback::scriptedVehicleExit; at the exit press it already plays (doorAction).
        auto& car = playbackCar(vehicle, "Vehicle::openDoorFromInside 0x003139f9");
        if (car.occupied && !car.doorAction) city.playback.scriptedVehicleExit = true;
    }
    // Vehicle::closeDoor 0x30a58d: the door animation's close-door clip (doorAction) and its closed sound.
    void closeDoor(RetailPlayerObjectWord vehicle, bool) override { playbackCar(vehicle, "Vehicle::closeDoor 0x0030a58d"); }
    RetailPlayerDoor nearestDoor(RetailPlayerObjectWord vehicle) override
    {
        const auto& car = playbackCar(vehicle, "Vehicle::getNearestDoorDummy 0x0030b22d");
        const auto side = car.doorAction ? car.doorAction->side : car.entrySide;
        return side == 0 ? RetailPlayerDoor::left : RetailPlayerDoor::right;
    }
    // Vehicle::setDriver(player) / Vehicle::startDriving: CityVehiclePose::occupied, which
    // CityPlayback::drive set at the enter press, and the drive input it then applies.
    void setDriverToPlayer(RetailPlayerObjectWord vehicle) override { playbackCar(vehicle, "Vehicle::setDriver 0x00308e49"); }
    void vehicleStartDriving(RetailPlayerObjectWord vehicle) override { playbackCar(vehicle, "Vehicle::startDriving"); }
    void vehicleStopDriving(RetailPlayerObjectWord vehicle) override
    {
        // Vehicle::stopDriving: setDriver(0). On an animated exit the native exit animation leaves
        // the seat (CityPlayback::drive, at the exit press or for scriptedVehicleExit). teleportTo
        // (OG-179) has no exit animation: its stopDriving(MovingOut) leaves the seat here, with the
        // native exit's gear and light reset.
        auto& car = playbackCar(vehicle, "Vehicle::stopDriving");
        if (!teleporting || !car.occupied) return;
        car.occupied = false;
        car.gear = 1;
        car.updateLights(false);
        city.playback.scriptedVehicleExit = false;
    }
    float vehicleSpeed(RetailPlayerObjectWord vehicle) override
    {
        // Vehicle::GetSpeed 0x307ba5 (vt+0x58) of the production car, in km/h (cityVehicleGetSpeed,
        // the camera host's same call). PlayerTest::stopDriving compares it with 18.0f before it
        // tests the state (0x3047f6 / 0x3047fa).
        return cityVehicleGetSpeed(playbackCar(vehicle, "Vehicle::GetSpeed 0x00307ba5"));
    }
    // ---- OG-179: PlayerTest::teleportTo / ResetPlayerTest
    void vehicleStop(RetailPlayerObjectWord vehicle) override
    {
        // Vehicle::Stop 0x309ead zeroes the car's motion (the stopObject binding's Vehicle::Stop).
        playbackCar(vehicle, "Vehicle::Stop 0x00309ead").speed = 0;
    }
    void clearDoorVehicle() override { doorVehicle.reset(); } // GS3DStuff::s_vehicle = 0
    // facing = GetFront() (Character +0x38): CityPlayback::playerFacing from the pose rotation.
    void storeFacingFromFront() override { city.playback.storeTeleportedPlayerFacing(); }
    void setCameraOffset(const std::array<float, 3>& offset) override { city.playback.playerCameraOffset = offset; }
    void hudWalking() override
    {
        // CHudManager::walking: activeHud = initialHud, analog stick Mode2. The production HUD and
        // stick have no separate active-HUD store: their layout is the walking one exactly while
        // the native car is not occupied (touch->movement(occupied)). vehicleStopDriving has left
        // the seat by now; a walking HUD with the player still seated has no production state.
        if (city.playback.vehicle && city.playback.vehicle->occupied)
            throw RetailScriptError("unbound host: CHudManager::walking 0x00323b01 with the native car occupied");
    }
    void setSceneRotation(const std::array<float, 4>& rotation) override
    {
        city.playback.setTeleportedPlayerRotation(rotation);
    }
    void setPosition(const std::array<float, 3>& position) override { city.playback.setTeleportedPlayerPosition(position); }
    std::array<float, 3> position() override
    {
        if (!city.playback.player) throw RetailScriptError("unbound host: LevelObject::GetPosition (no native player)");
        return city.playback.player->position;
    }
    void initPhysicAttributes(uint16_t material, uint16_t triangle, const std::array<float, 3>& position) override
    {
        city.playback.initTeleportedPlayerPhysics(city.terrain, material, triangle, position);
    }

    // Set by teleportCityPlayer for the duration of PlayerTest::teleportTo.
    bool teleporting = false;
    RetailPlayerObjectWord doorVehicle; // GS3DStuff::s_vehicle

private:
    CityRender& city;
    // Vehicle +1006 (immobilized) of the production car, by its object word: CityVehiclePose has no +1006 word.
    RetailPlayerObjectWord immobilizedCar;

    // A callee effect with no production owner (no K29 banner object, no Vehicle stolen / previous-position
    // words, no GameObjectManager): counted in CityRender::missionUnboundCalls, which the smoke summary prints.
    void unbound(const char* callee) { ++city.missionUnboundCalls[callee]; }

    // OG-269: the production owner of a Vehicle callee: the one CityPlayback car, the opening
    // vehicle actor. Without it, or for any other name, the callee has no production owner.
    CityVehiclePose& playbackCar(RetailPlayerObjectWord vehicle, const char* callee)
    {
        return cityPlaybackCar(city.playback, city.opening, cityPlayerObjectName(city, vehicle, callee), callee);
    }
    // The production owner of a player Character callee: the CityPlayback player pose, which the
    // door animation (vehicleCharacterTransform / vehicleCharacterFrame) presents.
    void playbackPlayer(const char* callee)
    {
        if (!city.playback.player)
            throw RetailScriptError(std::string("unbound host: ") + callee + " (no production player pose)");
    }

    // Character::setAnimation 0x2f1d91 (Character.cpp:540) stores on the player: nothing while the
    // animation is locked (movementFlags 0x800); -1 clears the current one; the same animation
    // changes nothing; a new one stores nextAnimation = -1 and currentAnimation. The deferral of a
    // non-interruptible running clip (Character.cpp:560-566: setNextAnimation outside a cinematic)
    // is not modelled: the native door animation keeps no clip frame or loop state for it.
    void characterSetAnimation(int32_t id)
    {
        auto& player = city.scriptPlayerCar;
        if (player.flags240 & 0x800u) return;
        if (id != -1 && id == player.currentAnimation) return;
        if (id != -1) player.nextAnimation = -1;
        player.currentAnimation = id;
    }

    const std::array<CityVehicleCharacterClips, 2>& characterClips() const
    {
        if (!city.opening.vehicleCharacterClips)
            throw RetailScriptError("unbound host: Vehicle car animation names (no native player car clips)");
        return *city.opening.vehicleCharacterClips;
    }
    static std::string sideless(const std::string& clip)
    {
        for (const std::string_view suffix : {"_left", "_right"})
            if (clip.size() > suffix.size() && clip.compare(clip.size() - suffix.size(), suffix.size(), suffix) == 0)
                return clip.substr(0, clip.size() - suffix.size());
        throw RetailScriptError("unbound host: Vehicle car animation name of clip " + clip);
    }
};

// OG-140: the production door animation as RetailPlayerDoorFeed observes it. The phases are the
// clips vehicleCharacterFrame (city_view.cpp) plays from CityVehiclePose::doorAction:
//   elapsedMs < open.durationMs                    -> opening  (PlayerTest anim 22/23, +372 2)
//   then < open + enter.durationMs                 -> entering (anims 9..12, +372 4)
//   then until doorAction ends                     -> closing  (anims 1..4, +372 4)
//   doorAction->exiting                            -> exiting  (anims 13..16, +372 8)
//   no doorAction: occupied -> seated, else onFoot
// doorAction->side 0 is the left door (dummy_door_front_left-node). The proximity is the native
// entry test CityPlayback::drive applies to the press (within 350 cm horizontally, 180 cm
// vertically, car not exploded): GS3DStuff::checkVehicleProximity's choice of +312.
RetailPlayerDoorObservation observeCityDoorAnimation(CityRender& city)
{
    RetailPlayerDoorObservation seen;
    const auto& playback = city.playback;
    if (!playback.vehicle || !city.opening.vehicleActor) return seen;
    const auto& car = *playback.vehicle;
    seen.vehicle = cityPlayerObjectWord(city, city.opening.actors.at(*city.opening.vehicleActor).name);
    const auto side = car.doorAction ? car.doorAction->side : car.entrySide;
    seen.door = side == 0 ? RetailPlayerDoor::left : RetailPlayerDoor::right;
    using Phase = RetailPlayerDoorPhase;
    if (car.doorAction) {
        const auto& clips = (*city.opening.vehicleCharacterClips)[car.doorAction->side];
        const auto ms = car.doorAction->elapsedMs;
        seen.phase = car.doorAction->exiting ? Phase::exiting
                     : ms < clips.open.durationMs ? Phase::opening
                     : ms - clips.open.durationMs < clips.enter.durationMs ? Phase::entering
                                                                           : Phase::closing;
    } else {
        seen.phase = car.occupied ? Phase::seated : Phase::onFoot;
    }
    if (playback.player && !car.exploded) {
        const auto& p = playback.player->position;
        seen.vehicleInProximity = std::hypot(p[0] - car.position[0], p[1] - car.position[1]) <= 350 &&
                                  std::abs(p[2] - car.position[2]) <= 180;
    }
    return seen;
}

// OG-140: one PlayerTest frame of the car interaction, after CityPlayback::drive advanced the
// door animation (the original's PlayerTest::Update precedes ScriptManager::update).
void feedCityPlayerDoorAnimation(CityRender& city, bool cinematic)
{
    if (!city.opening.vehicleCharacterClips) return; // the state machine is not bound (bindRetailScriptWorld)
    if (!city.scriptPlayerCarHost) city.scriptPlayerCarHost = std::make_unique<CityPlayerCarHost>(city);
    city.scriptPlayerCar.script = &city.scriptPlayer;
    city.scriptPlayerCinematic = cinematic;
    city.scriptPlayerDoorFeed.frame(city.scriptPlayerCar, *city.scriptPlayerCarHost, observeCityDoorAnimation(city));
}

// OG-332: the SpawnPoint car bound as the CityPlayback car (CityRender::spawnPlaybackCar), once per frame before
// the spawn update. While the binding is current (opening.vehicleActor is the car's actor and CityPlayback::vehicle
// exists) the slot's SpawnPose follows the playback car: it is one GameObjectManager Vehicle, which the player now
// drives. A mission car bound since (bindMissionVehicle switched opening.vehicleActor) ends the binding and leaves
// the car a SpawnPoint car where the player left it. A playback car removed while bound restores the car binding
// the entry replaced (the slot keeps the car).
void syncCitySpawnPlaybackCar(CityRender& city)
{
    if (!city.spawnPlaybackCar) return;
    const auto bound = *city.spawnPlaybackCar;
    auto& opening = city.opening;
    auto& pose = city.spawnPoses.at(bound.slot);
    const bool current = opening.vehicleActor == bound.actor;
    if (current && city.playback.vehicle) {
        if (!pose)
            throw std::logic_error("OG-332: the SpawnPoint slot of the player's car was released while it is the CityPlayback car.");
        const auto& car = *city.playback.vehicle;
        pose->motion.position = car.position;
        pose->motion.yaw = car.yaw;
        pose->motion.groundTriangle = car.groundTriangle;
        pose->motion.walking = false;
        return;
    }
    if (current) {
        opening.vehicleActor = bound.previousActor;
        opening.vehicleSeated = bound.previousSeated;
        opening.vehicleCharacterClips = bound.previousClips;
        city.terrain.vehicleFootprint = bound.previousFootprint;
    }
    city.spawnPlaybackCar.reset();
}

// OG-332: whether SpawnPoint slot `slot` is the car the player drives (the current spawnPlaybackCar binding).
bool citySpawnSlotIsPlaybackCar(const CityRender& city, size_t slot)
{
    return city.spawnPlaybackCar && city.spawnPlaybackCar->slot == slot &&
           city.opening.vehicleActor == city.spawnPlaybackCar->actor && city.playback.vehicle;
}

// OG-332: the wheel ranges of the CityPlayback car's geometry. A SpawnPoint car is drawn by its spawn mesh
// (appendCitySpawnMeshes records no wheel ranges), so it has none; the ranges still bound belong to the mission
// car the entry replaced.
const std::vector<CityWheelRange>& cityPlaybackWheels(const CityRender& city)
{
    static const std::vector<CityWheelRange> none;
    return city.spawnPlaybackCar && city.opening.vehicleActor == city.spawnPlaybackCar->actor ? none : city.wheels;
}

// OG-332: SpawnPoint slot `slot` becomes the CityPlayback car, before CityPlayback::drive takes the same enter press.
// Its CityActor (loadCitySpawnCars: the spawn model with Vehicle::Load's Structs::Car fields) is the playback car
// actor at the SpawnPose (SpawnPoint::spawn's rotation and SetPosition), with the player's car clips; its health
// words come from the Car record (CityPlayback::spawnVehicle). LevelObject +4 0x400 (hummerRemovalPending) belongs to
// the car this one replaces.
void bindCitySpawnPlaybackCar(CityRender& city, size_t slot)
{
    auto& pose = *city.spawnPoses.at(slot);
    const auto metatype = city.spawnScheduler->spawnPool().metatype(slot);
    const auto found = city.spawnCars.find(metatype);
    if (found == city.spawnCars.end())
        throw RetailScriptError("unbound host: Vehicle::Load 0x0030ff41 (SpawnPoint car metatype " + std::to_string(metatype) +
                                " has no Structs::Car binding)");
    auto& playback = city.playback;
    auto& opening = city.opening;
    CityRender::SpawnPlaybackCar binding{slot, found->second.actor, opening.vehicleActor, opening.vehicleSeated,
                                         opening.vehicleCharacterClips, city.terrain.vehicleFootprint};
    if (city.spawnPlaybackCar && opening.vehicleActor == city.spawnPlaybackCar->actor) {
        // From one SpawnPoint car to another: the replaced car stays a SpawnPoint car; the binding before the
        // first entry is the one to restore.
        const auto& previous = *city.spawnPlaybackCar;
        binding.previousActor = previous.previousActor;
        binding.previousSeated = previous.previousSeated;
        binding.previousClips = previous.previousClips;
        binding.previousFootprint = previous.previousFootprint;
    }
    auto& actor = opening.actors.at(found->second.actor);
    actor.position = pose.motion.position;
    actor.rotationDegrees = {pose.rotation[0], pose.rotation[1], pose.motion.yaw};
    if (!playback.spawnVehicle(actor, city.terrain, pose.motion.position, pose.motion.yaw))
        throw RetailScriptError("unbound host: PlayerTest::initDriving 0x00301911 (no ground under SpawnPoint car " +
                                actor.name + ")");
    opening.vehicleActor = found->second.actor;
    opening.vehicleSeated = found->second.seated;
    opening.vehicleCharacterClips = found->second.clips;
    city.terrain.vehicleFootprint = city.spawnMeshes.at(slot).footprint;
    city.hummerRemovalPending = city.hummerRemovalReady = false;
    playback.postLcVehicleActive = true; // CityPlayback::drive's car gate after the LC mission
    playback.scriptedVehicleExit = false;
    city.spawnPlaybackCar = binding;
}

// OG-320 / OG-332: the enter press of a player on foot. GS3DStuff::checkVehicleProximity 0x2dc715 stores into
// PlayerTest +312 the GS3DStuff vehicle nearest the player (squared 3D distance, 0x2dc7de..0x2dc842) among those in
// its box (|dx|, |dy|, |dz| < Vehicle +0x3a0) with a clear door (Vehicle::isDoorClear 0x30a730): any GameObjectManager
// car, a script car or a SpawnPoint traffic (group 3) or parked (group 11) car. CControlManager's enter press then runs
// PlayerTest::initDriving 0x301911 on +312 and updateCarInteraction 0x30406d its door sequence; a car with a driver
// (Vehicle +0x2b8) first goes through +372 12/13 (the driver is pulled or thrown out, lrand48 picks the sound).
// The production range is CityPlayback::drive's entry range (350 cm horizontally, 180 cm vertically; Vehicle +0x3a0
// and isDoorClear are not modelled). The nearest candidate wins:
// - the CityPlayback car: CityPlayback::drive enters it;
// - a parked SpawnPoint car: SpawnPoint::spawn 0x3067d5 skips Vehicle::setSpeed and AIManager::addAI for a type-11
//   group (cmp #0xb at 0x3069a6), so no AI state sets flags344 0x800 and Vehicle::initializeDriver 0x30a8bd (0x800 and
//   +0x1c clear -> resetDriver 0x30a1fd) gives it no driver: it becomes the CityPlayback car
//   (bindCitySpawnPlaybackCar) and drive() enters it with the plain door sequence;
// - a traffic SpawnPoint car: AIManager::addAI 0x340305 drives it, so it carries a driver NPC (resetDriver ->
//   GameObjectManager::spawnNPCInVehicle 0x316331); production spawns no driver Character, so the hijack (+372 12/13,
//   Character::throwOutDriver 0x2f4cf9) is a strict stop.
void cityPlaybackCarEntry(CityRender& city)
{
    const auto& playback = city.playback;
    if (!playback.player || (playback.vehicle && playback.vehicle->occupied)) return;
    const auto& p = playback.player->position;
    const auto inRange = [&](const std::array<float, 3>& car) -> std::optional<float> {
        const float dx = car[0] - p[0], dy = car[1] - p[1], dz = car[2] - p[2];
        if (std::hypot(dx, dy) > 350 || std::abs(dz) > 180) return std::nullopt;
        return dx * dx + dy * dy + dz * dz;
    };
    std::optional<float> nearest;
    if (playback.vehicle && !playback.vehicle->exploded) nearest = inRange(playback.vehicle->position);
    std::optional<size_t> spawn;
    for (size_t slot = 0; slot < city.spawnPoses.size(); ++slot) {
        const auto& pose = city.spawnPoses[slot];
        if (!pose || pose->objectType != 3 || citySpawnSlotIsPlaybackCar(city, slot)) continue;
        const auto distance = inRange(pose->motion.position);
        if (distance && (!nearest || *distance < *nearest)) {
            nearest = distance;
            spawn = slot;
        }
    }
    if (!spawn) return;
    const auto& pose = *city.spawnPoses[*spawn];
    if (pose.groupType != 11)
        throw RetailScriptError("unbound host: PlayerTest::updateCarInteraction 0x0030406d +372 12/13 on a SpawnPoint traffic "
                                "car (group " + std::to_string(pose.groupType) + "): its driver (Vehicle::resetDriver, "
                                "GameObjectManager::spawnNPCInVehicle) has no production Character to pull out "
                                "(Character::throwOutDriver 0x002f4cf9, OG-326 host entry points)");
    const bool spawnCarBound = city.spawnPlaybackCar && citySpawnSlotIsPlaybackCar(city, city.spawnPlaybackCar->slot);
    if (playback.vehicle && !spawnCarBound)
        throw RetailScriptError("unbound host: PlayerTest::initDriving 0x00301911 on a SpawnPoint parked car while the "
                                "production mission car exists: CityPlayback holds one car, and the mission car has no "
                                "other production owner");
    if (!playback.nextMissionVehicleActive)
        throw RetailScriptError("unbound host: PlayerTest::initDriving 0x00301911 on a SpawnPoint parked car during the "
                                "opening car tutorial (CityPlayback::drive gates the opening car on its checkpoint)");
    bindCitySpawnPlaybackCar(city, *spawn);
}

// OG-179: a MoveTo(Player) to a target that is not a vehicle (CityCinematicPlacement::playerTeleport):
// ScriptManager::moveObject 0x33f0f9 -> PlayerTest::teleportTo 0x304895 on the native PlayerTest,
// seated or on foot, through the door feed's teleport transition. `cinematic` is
// ScriptManager::isInCinematic at the command. teleportTo stores +372 = 0, which ends the native
// door animation that presents the +372 states. The playback pose follows from the host callees.
void teleportCityPlayer(CityRender& city, const CityCinematicPlacement& cue, bool cinematic)
{
    if (!cue.playerTeleport) return;
    if (!city.opening.vehicleCharacterClips)
        throw RetailScriptError("unbound host: PlayerTest::teleportTo (no native PlayerTest without the player car clips)");
    if (!city.scriptPlayerCarHost) city.scriptPlayerCarHost = std::make_unique<CityPlayerCarHost>(city);
    city.scriptPlayerCar.script = &city.scriptPlayer;
    city.scriptPlayerCinematic = cinematic;
    const auto destination = cityTeleportTarget(cue);
    if (auto& car = city.playback.vehicle; car && car->doorAction) {
        // An entry in progress (+372 1..5, flag 0x400 still clear): drive() occupies the car at the
        // press, before PlayerTest seats the player; +372 = 0 abandons the entry.
        if (!car->doorAction->exiting && !(city.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag))
            car->occupied = false;
        car->doorAction.reset();
    }
    auto& host = static_cast<CityPlayerCarHost&>(*city.scriptPlayerCarHost); // the one production host
    host.teleporting = true;
    try {
        city.scriptPlayerDoorFeed.teleport(city.scriptPlayerCar, host, destination);
    } catch (...) {
        host.teleporting = false;
        throw;
    }
    host.teleporting = false;
    // ScriptManager::moveObject 0x33f0f9 (ScriptManager.cpp:1902) after teleportTo:
    // object->getPhysicAttributes()->Init(target->GetMatID(), target->GetTriID(), object->GetPosition()).
    // (Its isEnabled early return: no scene enables or disables the Player, city_assets resolvePlacements.)
    host.initPhysicAttributes(destination.material, destination.triangle, host.position());
}

// OG-346: the checkpoint smoke harness's placement of the player pose (not an original path). The original
// moves the player only by movement, floored every frame from the PhysicInfo's neighbouring triangles, or by
// PlayerTest::teleportTo 0x304895, which ends with Character::SetPosition (vt+0x40, 0x304908..0x304916) and
// PhysicAttributes::Init 0x3200f9(GetMatID, GetTriID, GetPosition()) (0x304918..0x304944). A direct write of
// the pose leaves the PhysicInfo on the last Init's triangle, and PlayerTest::Update's floor (OG-324,
// CityPlayback::updatePlayerFloor) then starts GetHeight there, far from the pose. This runs teleportTo's two
// pose callees on the production host (CityPlayerCarHost::setPosition / initPhysicAttributes): the position
// on the ground triangle under it (CityTerrain::groundContact within `window` cm, at that triangle's height),
// then Init on that triangle's heightmap reference (CityTerrain::groundNavigation). Returns the placed
// position. No ground in the window is a harness error.
std::array<float, 3> placeSmokePlayer(CityRender& city, std::array<float, 3> position, float window = 300)
{
    const auto ground = city.terrain.groundContact(position, std::nullopt, window, window);
    if (!ground || ground->triangle >= city.terrain.groundNavigation.size())
        throw std::runtime_error("Smoke player placement has no heightmap ground within " + std::to_string(window) +
                                 " cm of (" + std::to_string(position[0]) + ", " + std::to_string(position[1]) + ", " +
                                 std::to_string(position[2]) + ").");
    position[2] = ground->height;
    if (!city.scriptPlayerCarHost) city.scriptPlayerCarHost = std::make_unique<CityPlayerCarHost>(city);
    auto& host = *city.scriptPlayerCarHost; // teleportTo's host (teleportCityPlayer)
    host.setPosition(position);
    const auto& triangle = city.terrain.groundNavigation[ground->triangle];
    host.initPhysicAttributes(triangle.buffer, triangle.indexOffset, host.position());
    return position;
}

// OG-293: the LevelObjects WaitEscape (101, Script::executeCommand 0x33a0a2) reads and marks, as the
// production playback holds them (it has no RetailLevelObject for them):
// - a fight opponent (CityFightOpponent): enabled until Disable, on foot (no opponent is seated), dead at
//   zero health (Character::isDead 0x2f1f1d reads the +0xec death bits 0x4000 / 0x2000, which the playback
//   does not hold; zero health is the same proxy every WaitKilled site's actorKilled uses);
// - the Cooper's driver while the staged Cooper is occupied: script 26 VehicleChasePlayer (37, consumed by
//   the Cooper hand-off) ran Character::initInVehicle 0x2f48b1, which sets Character +0xec bit 0x400 and
//   the vehicle;
// - the Cooper: Vehicle::isDead 0x307b71 is health <= 0, and its health is Vehicle::Load's word 128
//   (actor.vehicleHealth): no production path damages the staged Cooper (its pose has damage disabled);
// - a level Marker (record type 10): +4 as LevelObject::Load stored it; no native path enables or
//   disables a Marker.
// The highlight node and minimap bit are CityRender::escapeMarks. Any other object is not held (nullopt),
// so the adapter's call stays unbound.
static void bindCityEscapeObjects(CityRender& city, RetailTravelHooks& travel)
{
    if (!city.script20RetreatScript && !city.postLcFightScript && !city.locoCooperScript &&
        !city.postBasketballEscapeScript) {
        // Not an original clear point: the original keeps +0x14 / +4 bit 0x20 on the LevelObject. Both
        // ways a WaitEscape program leaves an object (the release at 0x33c1ca and Script::rewind's
        // showHighlight(-1) / displayOnMinimap(false)) leave it hidden, which is the fallback below for
        // every held object except a live, enabled opponent still tagged for kill (NPC::tagForKill
        // 0x2fd661 shows both). Dropping a hidden entry of such an opponent would re-show it, so that
        // stays unbound instead.
        for (const auto& [name, mark] : city.escapeMarks) {
            const auto found = city.playback.locoOpponents.find(name);
            if (found == city.playback.locoOpponents.end()) continue;
            const auto& opponent = found->second;
            if (!opponent.taggedForKill || opponent.disabled || opponent.disablePending || opponent.health <= 0 ||
                (mark.highlight && mark.minimap))
                continue;
            throw RetailScriptError("unbound host: LevelObject +0x14 / +4 bit 0x20 of the tagged " + name +
                                    " after its WaitEscape program (NPC::tagForKill 0x2fd661 state)");
        }
        city.escapeMarks.clear();
    }
    const auto marks = [&city](std::string_view name, bool tagged) {
        const auto found = city.escapeMarks.find(name);
        return found != city.escapeMarks.end() ? found->second : CityRender::EscapeMarks{tagged, tagged};
    };
    const auto cooper = [&city]() -> std::string_view {
        return city.locoCooper && city.cooperActor ? std::string_view(city.opening.actors.at(*city.cooperActor).name)
                                                   : std::string_view{};
    };
    const auto driver = [&city]() -> std::string_view {
        if (!city.locoCooper || !city.locoCooper->occupied || !city.opening.payphone ||
            !city.opening.payphone->postFight.nextCheckpoint)
            return {};
        const auto& placement = city.opening.payphone->postFight.nextCheckpoint->cooperDriverPlacement;
        return placement ? std::string_view(placement->actor) : std::string_view{};
    };
    // A held object, and whether it is known to have the scene node showHighlight(icon >= 0) attaches to.
    struct Held { RetailPlaybackObject state; bool sceneNode; bool tagged; };
    const auto held = [&city, marks, cooper, driver](std::string_view name) -> std::optional<Held> {
        if (!name.empty() && name == driver()) {
            RetailPlaybackObject object;
            object.enabled = true;
            object.inVehicle = true;
            object.vehicle = std::string(cooper());
            object.highlightVisible = marks(name, false).highlight;
            return Held{std::move(object), true, false};
        }
        if (!name.empty() && name == cooper()) {
            if (city.locoCooper->damageEnabled)
                throw RetailScriptError("unbound host: Vehicle +health of the damageable " + std::string(name));
            const auto& health = city.opening.actors.at(*city.cooperActor).vehicleHealth;
            if (!health) throw RetailScriptError("unbound host: Vehicle::Load health of " + std::string(name));
            RetailPlaybackObject object;
            object.enabled = true;
            object.dead = *health <= 0;
            object.highlightVisible = marks(name, false).highlight;
            return Held{std::move(object), true, false};
        }
        if (const auto found = city.playback.locoOpponents.find(name); found != city.playback.locoOpponents.end()) {
            const auto& opponent = found->second;
            RetailPlaybackObject object;
            object.enabled = !opponent.disabled;
            object.inVehicle = false;
            object.dead = opponent.health == 0;
            object.highlightVisible = object.enabled && marks(name, opponent.taggedForKill).highlight;
            // A disabled one keeps its scene node only without a node pool (LevelObject::disable 0x316e81).
            const bool sceneNode = object.enabled;
            return Held{std::move(object), sceneNode, opponent.taggedForKill};
        }
        if (const auto* record = city.scriptObjects ? city.scriptObjects->find(name) : nullptr; record && record->tag == 10) {
            RetailPlaybackObject object;
            object.enabled = (record->flags & 1u) != 0;
            object.highlightVisible = marks(name, false).highlight;
            return Held{std::move(object), false, false};
        }
        return std::nullopt;
    };
    travel.playbackObject = [held](std::string_view name) -> std::optional<RetailPlaybackObject> {
        if (auto found = held(name)) return std::move(found->state);
        return std::nullopt;
    };
    const auto entry = [&city, held, marks](std::string_view name, const char* callee) -> auto& {
        const auto found = held(name);
        if (!found) throw RetailScriptError(std::string("unbound host: ") + callee + " (" + std::string(name) + ")");
        return city.escapeMarks.try_emplace(std::string(name), marks(name, found->tagged)).first->second;
    };
    travel.playbackShowHighlight = [held, entry](std::string_view name, int32_t icon) {
        // LevelObject::showHighlight 0x316d09: icon >= 0 attaches the node to the object's scene node
        // (without one it returns); -1 hides it.
        if (const auto found = held(name); icon >= 0 && found && !found->sceneNode)
            throw RetailScriptError("unbound host: LevelObject::showHighlight 0x00316d09 icon " + std::to_string(icon) +
                                    " (the scene node of " + std::string(name) + ")");
        entry(name, "LevelObject::showHighlight 0x00316d09").highlight = icon >= 0;
    };
    travel.playbackDisplayOnMinimap = [entry](std::string_view name, bool visible) {
        // ScriptManager::displayOnMinimap 0x33e975: +4 bit 0x20; presentCity's MiniMap tracking reads it.
        entry(name, "ScriptManager::displayOnMinimap 0x0033e975").minimap = visible;
    };
}

// OG-294: postExplosion's Vehicle::immobilize 0x30a230 of the production car: the one production
// Vehicle-callee host (CityPlayerCarHost::immobilize: +1006 by name, Stop).
void CityMissionCarExplosion::immobilize()
{
    if (!city.scriptPlayerCarHost) city.scriptPlayerCarHost = std::make_unique<CityPlayerCarHost>(city);
    static_cast<CityPlayerCarHost&>(*city.scriptPlayerCarHost).immobilize(cityPlayerObjectWord(city, vehicle));
}

// OG-323: Vehicle::explode 0x3130a1 of the production mission car (retailExplodeStageVehicle), the one
// implementation behind the dead car's timer (updateCityMissionCarExplosion) and
// RetailMissionHooks::explodeVehicle (explodeCityMissionVehicle).
void explodeCityMissionCar(CityMissionCarExplosion& car) { retailExplodeStageVehicle(car.vehicle, car); }

// OG-334: OG-306's LevelObject words of the production mission car, defined below cityMissionCarExplosion.
static RetailMissionCarMarks& cityMissionCarMarks(CityRender& city, std::string_view name, const char* callee);

// OG-323: the callees of the car's explode with a production owner: its stage (+900 and the timeline,
// OG-294) and AchievementManager::recordDestroyedVehicle 0x345ae5 (CityRender::achievements, the
// production AchievementManager). The car keeps no Vehicle +344 word (highlight344, stopSiren,
// cleanupTargetDetection), production has no Explosion object-damage pass (applyExplosionDamage 0x32f769)
// and no EventManager (raise 0x35494d, as CityWantedHost): those are unowned, so explode stops naming them
// before any call.
// OG-334: the tail's LevelObject::showHighlight(this, -1) 0x3132b6 (hideHighlight) is owned by OG-306's
// cityMissionCarMarks (+20 / +44): the explosion car is always the current mission car
// (cityMissionCarExplosion drops a stage of another actor), so the marks resolve. The +344 bit 0x10000
// check at 0x3130ce (highlight344) is not a LevelObject mark and stays unowned: WaitKilled never writes +344.
// OG-323 review: the explode body (effects: wreck material, health = 0, playEx(110), drawExplosion;
// stopDriving: stopDriving / Stop; exploded: +421) is owned only once CityVehiclePose::exploded is set:
// CityVehiclePose::updateExplosion (the dead car's 5000 ms timer, CityPlayback::updateMission) applies those
// reactions before updateCityMissionCarExplosion's explode. Opcodes 106 / 74 never set it, so their explode
// names them. OG-356: the driver (retailExplodeStageVehicle) and postExplosion
// (RetailVehicleExplosionStage::postExplosion) are the ones RetailVehicle, the session's Vehicle, runs.
bool CityMissionCarExplosion::owns(RetailStageExplodeCallee callee)
{
    switch (callee) {
    case RetailStageExplodeCallee::stage: return true;
    case RetailStageExplodeCallee::effects:
    case RetailStageExplodeCallee::stopDriving:
    case RetailStageExplodeCallee::exploded: return city.playback.vehicle && city.playback.vehicle->exploded;
    case RetailStageExplodeCallee::hideHighlight: return true; // OG-334: OG-306 RetailMissionCarMarks (+20 / +44)
    case RetailStageExplodeCallee::recordDestroyedVehicle: return city.achievements.has_value();
    default: return false;
    }
}

void CityMissionCarExplosion::call(RetailStageExplodeCallee callee)
{
    switch (callee) {
    case RetailStageExplodeCallee::stage:
        if (!stage.explode()) throw std::logic_error("Vehicle::explode 0x003130a1 passed its gate on an exploding stage.");
        return;
    case RetailStageExplodeCallee::effects:
    case RetailStageExplodeCallee::stopDriving:
    case RetailStageExplodeCallee::exploded:
        return; // applied by CityVehiclePose::updateExplosion's reactions to exploded (owns: already set)
    case RetailStageExplodeCallee::hideHighlight: { // 0x3132b6 LevelObject::showHighlight(this, -1) 0x316d09
        static const RetailLevelObjectHighlights unloaded; // icon < 0 reads no table (0x316dce)
        retailMissionCarShowHighlight(cityMissionCarMarks(city, vehicle, "LevelObject::showHighlight 0x00316d09"),
                                      city.levelObjectHighlights ? city.levelObjectHighlights->tables : unloaded,
                                      -1, true);
        return;
    }
    case RetailStageExplodeCallee::recordDestroyedVehicle:
        city.achievements->recordDestroyedVehicle(); // 0x3132c2 (the Vehicle argument is unread)
        return;
    default:
        throw std::logic_error(std::string("Vehicle::explode 0x003130a1 called its unowned ") +
                               retailStageExplodeCalleeName(callee));
    }
}

// OG-294: the explosion stage of the current production mission car (the CityPlayback car, the opening
// vehicle actor), created with the car: Vehicle::Load's loadExplosion 0x309045
// (constructAnimator("./anim_car_explode.bdae")). A car that replaced it (another actor, or the same
// actor spawned again after its explosion) gets a fresh stage. NULL without a car.
CityMissionCarExplosion* cityMissionCarExplosion(CityRender& city)
{
    auto& held = city.missionCarExplosion;
    const auto& car = city.playback.vehicle;
    if (!car || !city.opening.vehicleActor) {
        held.reset();
        return nullptr;
    }
    const auto& name = city.opening.actors.at(*city.opening.vehicleActor).name;
    if (!held || held->vehicle != name || (held->exploded && !car->exploded)) {
        if (!city.animatorDatabase)
            throw std::logic_error("Vehicle::loadExplosion 0x00309045 without the CColladaDatabase resources.");
        held = std::make_unique<CityMissionCarExplosion>(
            city, name, city.animatorDatabase->constructAnimator("./anim_car_explode.bdae"));
    }
    return held.get();
}

// OG-306: the LevelObject words of the production mission car (the CityPlayback car, the opening vehicle
// actor, as cityMissionCarExplosion and bindRetailScriptWorld's vehicleExplosionFinished resolve it). Marks
// written on an earlier car are dropped when the current car is another actor or no car is held. Any other
// name has no production LevelObject: `callee` throws.
static RetailMissionCarMarks& cityMissionCarMarks(CityRender& city, std::string_view name, const char* callee)
{
    const std::string_view current = city.playback.vehicle && city.opening.vehicleActor
        ? std::string_view(city.opening.actors.at(*city.opening.vehicleActor).name) : std::string_view{};
    if (city.missionCarMarksVehicle != current) {
        city.missionCarMarksVehicle = std::string(current);
        city.missionCarMarks = {};
    }
    if (name.empty() || name != current)
        throw RetailScriptError(std::string("unbound host: ") + callee + " (" + std::string(name) +
                                " is not the production mission car)");
    return city.missionCarMarks;
}

// OG-306: WaitKilled (87, Script::executeCommand 0x33a526) on the production mission car. shown: the
// not-done path 0x33bfb8, LevelObject::showHighlight(target, 0) 0x316d09 then ScriptManager::
// displayOnMinimap(target, true, true) 0x33e975; hidden: the done path 0x33a568, showHighlight(target, -1)
// then displayOnMinimap(target, false, true). s_highlights / s_highlightsIcons are the city's
// loadHighlights tables; the spawned car has its scene node (+16); the MiniMap is CHudManager +0x88.
static void markCityMissionCarKillTarget(CityRender& city, std::string_view name, bool shown)
{
    auto& marks = cityMissionCarMarks(city, name, "LevelObject::showHighlight 0x00316d09");
    static const RetailLevelObjectHighlights unloaded;
    retailMissionCarShowHighlight(marks, city.levelObjectHighlights ? city.levelObjectHighlights->tables : unloaded,
                                  shown ? 0 : -1, true);
    retailMissionCarDisplayOnMinimap(marks, city.retailMinimap.has_value(), shown);
}

// OG-294: one frame of the mission car's explosion stage, after CityPlayback::updateMission. The dead
// car's Vehicle::Update timer (CityVehiclePose::updateExplosion, deathTimer > 4999) is the
// Vehicle::explode 0x3130a1 call: CityVehiclePose::exploded is +421; the stage stores +900 and starts the
// explosion timeline. Then the scene's OnAnimate of the attached animator with the frame time; the
// timeline's end runs postExplosion 0x30a2ad (+900 = 0, +901 = 1, immobilize, hideWheels).
// OG-323: the call is explodeCityMissionCar, the same explode (and the same unbound-host stop for its
// unowned tail) as opcode 106 / 74's RetailMissionHooks::explodeVehicle: no callee is skipped.
void updateCityMissionCarExplosion(CityRender& city, double deltaMs)
{
    auto* car = cityMissionCarExplosion(city);
    if (!car) return;
    car->deviceMs += std::max(0., deltaMs);
    if (city.playback.vehicle->exploded && !car->exploded) {
        car->exploded = true;
        explodeCityMissionCar(*car); // OG-323: the whole Vehicle::explode, as RetailMissionHooks::explodeVehicle
    }
    car->stage.animate(static_cast<uint32_t>(car->deviceMs));
}

// OG-307: RetailMissionHooks::explodeVehicle, Vehicle::explode 0x3130a1 on the named Vehicle. The one
// production Vehicle with a native explode owner is the mission car (the CityPlayback car, by the opening
// vehicle actor's name, as vehicleExplosionFinished / vehicleExploding resolve it), and that owner is
// its explosion stage (OG-294): explodeCityMissionCar (OG-323) returns while it is exploding (the explode
// gate) and otherwise throws naming the callees without a production owner. Any other name
// is no production Vehicle.
void explodeCityMissionVehicle(CityRender& city, std::string_view name)
{
    const bool missionCar = city.playback.vehicle && city.opening.vehicleActor && !name.empty() &&
        name == city.opening.actors.at(*city.opening.vehicleActor).name;
    if (!missionCar)
        throw RetailScriptError("unbound host: Vehicle::explode 0x003130a1 (" + std::string(name) +
                                " is not the production mission car)");
    auto* car = cityMissionCarExplosion(city);
    if (!car) throw std::logic_error("Production mission car without its explosion stage.");
    explodeCityMissionCar(*car);
}

// OG-115: the live playback state the Script VM's world calls read. Each binding is the same
// CityPlayback/CityRender field the retired interpreter's predicates used.
void bindRetailScriptWorld(CityRender& city, RetailTravelHooks& travel)
{
    auto& playback = city.playback;
    travel.objects = city.scriptObjects ? &*city.scriptObjects : nullptr;
    travel.missionText = &city.scriptMissionText;
    travel.player = &city.scriptPlayer;
    // OG-255: the +312 / +368 stores hold the object word of the opening actor a script object names.
    travel.playerObjectWord = [&city](std::string_view name) { return cityPlayerObjectWord(city, name); };
    // OG-181: Factions::s_factions and the NPC +424 word (a spawned fight opponent's live word, else
    // the actor's NPC::Load word); an NPC without one is unbound.
    travel.factions = &city.factions;
    travel.npcFaction = [&city](std::string_view name) -> int32_t {
        if (const auto faction = city.playback.npcFaction(city.opening, name)) return *faction;
        throw std::logic_error("unbound host: NPC +424 faction of " + std::string(name));
    };
    const auto vehicleName = [&city]() -> std::string_view {
        return city.opening.vehicleActor ? std::string_view(city.opening.actors.at(*city.opening.vehicleActor).name)
                                         : std::string_view{};
    };
    // Character::getVehicle (+0xbc) and flags240 0x400 of the player. OG-174: with the player car
    // clips the native PlayerTest owns them (city.scriptPlayerCar, fed by
    // feedCityPlayerDoorAnimation): PlayerTest::startDriving 0x303ab9 sets them when the entry
    // animation seats the player, not at the enter press. Without the clips there is no native
    // PlayerTest, and the car's occupancy is the whole state.
    const auto playerVehicle = [&city, &playback, vehicleName]() -> std::string_view {
        if (city.opening.vehicleCharacterClips) {
            const auto& player = city.scriptPlayerCar;
            if (!player.vehicle || !(player.flags240 & RetailPlayer::inVehicleFlag))
                return std::string_view{};
            return cityPlayerObjectName(city, player.vehicle, "Character::getVehicle 0x002f1459");
        }
        return playback.vehicle && playback.vehicle->occupied ? vehicleName() : std::string_view{};
    };
    if (!travel.occupiedVehicle) travel.occupiedVehicle = playerVehicle;
    travel.objectPosition = [&city, &playback, vehicleName, playerVehicle](std::string_view name)
        -> std::optional<std::array<float, 3>> {
        // PlayerTest position on foot (the VM reads the vehicle's position while driving).
        if (name == "Player") {
            if (playback.player && playerVehicle().empty()) return playback.player->position;
            return std::nullopt;
        }
        if (playback.vehicle && name == vehicleName()) return playback.vehicle->position;
        if (const auto opponent = playback.locoOpponents.find(name); opponent != playback.locoOpponents.end())
            return opponent->second.pose.position;
        if (city.locoCooper && city.cooperActor && name == city.opening.actors.at(*city.cooperActor).name)
            return city.locoCooper->position;
        return std::nullopt;
    };
    // OG-140: PlayerTest +372 is the native PlayerTest state machine (retail_player.h), which
    // feedCityPlayerDoorAnimation drives from the door animation; WaitCheckpoint's store and
    // stopDriving/finishedStopDriving reach it. It needs the native player car clips.
    if (city.opening.vehicleCharacterClips) {
        if (!city.scriptPlayerCarHost) city.scriptPlayerCarHost = std::make_unique<CityPlayerCarHost>(city);
        city.scriptPlayerCar.script = &city.scriptPlayer;
        travel.playerCar = &city.scriptPlayerCar;
        travel.playerCarHost = city.scriptPlayerCarHost.get();
    } else {
        travel.playerCarState = [&playback]() -> std::optional<int32_t> {
            // Without the player car clips there is no door animation to feed. On foot and seated
            // +372 is 0 (the entry ends with case 5 storing 0); the door sub-states stay unknown.
            if (!playback.vehicle || !playback.vehicle->doorAction) return 0;
            return std::nullopt;
        };
    }
    // OG-294: Vehicle +901 of the production car is its explosion stage's byte (postExplosion 0x30a2ad);
    // any other name stays unbound (retail_mission's vehicleExplosionFinished throws).
    travel.vehicleExplosionFinished = [&city, vehicleName](std::string_view name) -> std::optional<bool> {
        if (name.empty() || name != vehicleName()) return std::nullopt;
        if (auto* car = cityMissionCarExplosion(city)) return car->stage.state().explosionFinished;
        return std::nullopt;
    };
    travel.vehicleExploding = [&playback, vehicleName](std::string_view name) {
        // Vehicle +421 is set by Vehicle::explode; CityVehiclePose::exploded is that call.
        if (playback.vehicle && name == vehicleName()) return playback.vehicle->exploded;
        throw RetailScriptError("unbound host: Vehicle +421 exploding (" + std::string(name) + ")");
    };
    travel.stopObject = [&playback, vehicleName](std::string_view name) {
        // PlayerTest::Stop 0x301a3d stops the character and its vehicle; Vehicle::Stop and the
        // NPC Character::Stop clear the speed / walk state the playback keeps.
        if (name == "Player") {
            if (playback.vehicle && playback.vehicle->occupied) playback.vehicle->speed = 0;
            if (playback.player) playback.player->walking = false;
            return;
        }
        if (playback.vehicle && name == vehicleName()) {
            playback.vehicle->speed = 0;
            return;
        }
        if (const auto opponent = playback.locoOpponents.find(name); opponent != playback.locoOpponents.end()) {
            opponent->second.pose.walking = false;
            return;
        }
        throw RetailScriptError("unbound host: LevelObject::Stop 0x00316839 (" + std::string(name) + ")");
    };
    bindCityEscapeObjects(city, travel);
}

// OG-178: StopObject (opcode 99, Script.cpp case 99 -> LevelObject::Stop through vtable +0x70; for
// the Player PlayerTest::Stop 0x301a3c) that a script issues around a mission cinematic, through the
// one binding the script VM uses (bindRetailScriptWorld's travel.stopObject). The names are the
// objects city_assets reads and checks at each site. It stops the car (and the player in it); it is
// no exit.
static void stopCityObject(CityRender& city, std::string_view name)
{
    RetailTravelHooks travel;
    bindRetailScriptWorld(city, travel);
    travel.stopObject(name);
}

// OG-180: whether the scene's script stops the Player in the scene's entrance, from the entrance
// city_assets derives at load (CityMissionCinematic::entrance: a StopObject(Player), opcode 99, in
// the commands between the scene's trigger and its first Dialog / MoveTo(Player)).
// OG-291: an ActorGetOut(Player) (39) there runs case 39's Player branch (0x33af24 -> 0x33bf8c):
// blocking commands are not skipped (no city flow sets ScriptManager +0x14), so 0x33c782 calls
// PlayerTest::stopDriving(6, true) 0x304700 on the native PlayerTest (travel.playerCar, the same
// binding as the VM's playerStopDriving). No route scene has one (scripts 5, 53, 59, 62, 64 only).
static bool playerStoppedBefore(CityRender& city, const CityMissionCinematic& scene)
{
    if (!scene.entrance) throw std::logic_error("Mission cinematic without its derived script entrance.");
    if (scene.entrance->playerGetsOut) {
        // The window's script order of a 39 and a 99 is not kept; no retail scene has both.
        if (scene.entrance->playerStopped)
            throw std::logic_error("Mission cinematic entrance with both ActorGetOut(Player) and StopObject(Player).");
        RetailTravelHooks travel;
        bindRetailScriptWorld(city, travel);
        if (!travel.playerCar || !travel.playerCarHost)
            throw RetailScriptError("unbound host: PlayerTest::stopDriving 0x00304701 (ActorGetOut(Player) before a "
                                    "mission cinematic without the native PlayerTest)");
        travel.playerCar->stopDriving(*travel.playerCarHost, 6, true);
    }
    return scene.entrance->playerStopped;
}

// StopObject(Player) at the start of the scenes whose scripts issue it in the scene's entrance
// (script 20 96-97 / 226-227, script 19 85, script 36 147 / 1 / 66, script 27 89, script 33 1 /
// 102, script 28 22, script 29 105, script 30 22 / 158, script 31 192), through the bound
// travel.stopObject.
static void stopSeatedPlayerBefore(CityRender& city, const CityMissionCinematic* scene)
{
    if (!scene) throw std::logic_error("StopObject before a missing mission cinematic.");
    if (playerStoppedBefore(city, *scene)) stopCityObject(city, "Player");
}

void activateReturnToLc(CityRender& city)
{
    const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
    city.returningToLc = true;
    auto& script = city.hummerRouteScript.emplace(CityScriptProgram{{
        {89, route.returnToHummerWait}, {105, route.returnToLcWait}}});
    script.unlock(0, 0, 0);
}

void placeCityFollowCamera(CityRender& city);

void restoreOpeningCheckpoint(CityRender& city, const RetailSavedState& checkpoint)
{
    const auto& opening = city.opening;
    if (!opening.payphone || !opening.payphone->postFight.nextCheckpoint ||
        opening.payphone->postFight.unlockedScript != windowsOpeningCheckpointScript)
        throw std::runtime_error("This game data does not contain the saved opening checkpoint.");
    const auto ground = city.terrain.groundContact(*checkpoint.position);
    if (!ground) throw std::runtime_error("No walkable ground at the saved checkpoint.");
    auto& playback = city.playback;
    playback = CityPlayback{};
    bindCitySpyGauge(city); // OG-264: the new condition list reaches the same CHudManager
    const auto& route = *opening.payphone;
    const auto& next = *route.postFight.nextCheckpoint;
    // OG-315: the handoff staging the running scripts SaveGame::LoadAndApply restored; any other set
    // is an explicit stop (requireWindowsCheckpointHandoff), never the opening checkpoint.
    const auto script = requireWindowsCheckpointHandoff(checkpoint);
    const bool postScript36 = script == windowsPostScript36CheckpointScript;
    const bool postScript33 = postScript36 || script == windowsPostScript33CheckpointScript;
    const bool postScript32 = postScript33 || script == windowsPostScript32CheckpointScript;
    const bool postScript20 = postScript32 || script == windowsPostScript20CheckpointScript;
    const bool postScript19 = postScript20 || script == windowsPostScript19CheckpointScript;
    const bool postVan = postScript19 || script == windowsPostVanCheckpointScript;
    const bool postCooperDelivery = postVan || script == windowsPostCooperDeliveryCheckpointScript;
    const bool postDelivery = postCooperDelivery || script == windowsPostDeliveryCheckpointScript;
    const bool postBasketball = postDelivery || script == windowsPostBasketballCheckpointScript;
    const bool postBrawl = postBasketball || script == windowsPostBrawlCheckpointScript;
    const bool postCooper = postBrawl || script == windowsPostCooperCheckpointScript;
    const bool postLoco = postCooper || script == windowsPostLocoCheckpointScript;
    const bool postLc = postLoco || script == windowsPostLcCheckpointScript;
    if (postLc && next.lcUnlockedScript != windowsPostLcCheckpointScript)
        throw std::runtime_error("This game data does not contain the saved LC handoff.");
    if (postLoco && next.locoUnlockedScript != windowsPostLocoCheckpointScript)
        throw std::runtime_error("This game data does not contain the saved Loco handoff.");
    if (postCooper && next.cooperUnlockedScript != windowsPostCooperCheckpointScript)
        throw std::runtime_error("This game data does not contain the saved Cooper handoff.");
    if (postBrawl && next.brawlUnlockedScript != windowsPostBrawlCheckpointScript)
        throw std::runtime_error("This game data does not contain the saved C2M501 handoff.");
    if (postBasketball && next.basketballUnlockedScript != windowsPostBasketballCheckpointScript)
        throw std::runtime_error("This game data does not contain the saved basketball handoff.");
    if (postDelivery && (!next.elToroCheckpoint || next.deliveryUnlockedScripts.empty() ||
                         next.deliveryUnlockedScripts.front() != windowsPostDeliveryCheckpointScript))
        throw std::runtime_error("This game data does not contain the saved car delivery handoff.");
    if (postCooperDelivery && next.elToroUnlockedScript != windowsPostCooperDeliveryCheckpointScript)
        throw std::runtime_error("This game data does not contain the saved Cooper delivery handoff.");
    if (postVan && next.vanUnlockedScript != windowsPostVanCheckpointScript)
        throw std::runtime_error("This game data does not contain the saved van handoff.");
    if (postScript19 && next.script19UnlockedScript != windowsPostScript19CheckpointScript)
        throw std::runtime_error("This game data does not contain the saved Script 20 handoff.");
    if (postScript20 && (next.script20UnlockedScript != windowsPostScript20CheckpointScript || !next.script32Checkpoint))
        throw std::runtime_error("This game data does not contain the saved Script 32 handoff.");
    if (postScript32 && (next.script32UnlockedScript != windowsPostScript32CheckpointScript || !next.script33Checkpoint))
        throw std::runtime_error("This game data does not contain the saved Script 33 handoff.");
    if (postScript33 && (next.script33UnlockedScripts != std::array<uint32_t, 2>{
            windowsPostScript33CheckpointScript, windowsPostScript33ParallelScript} ||
        !next.script33UnlockedCheckpoints[0] || !next.script33UnlockedCheckpoints[1]))
        throw std::runtime_error("This game data does not contain the saved Script 33 unlocks.");
    if (postScript36 && (next.script36UnlockedScript != windowsPostScript36CheckpointScript || !next.script37Checkpoint))
        throw std::runtime_error("This game data does not contain the saved Script 37 handoff.");
    const auto& placements = postScript36 ? next.script36Closing.placements :
        postScript33 ? next.script33Closing.placements :
        postScript32 ? next.script32Intro.placements :
        postScript20 ? next.script20Retreat.placements :
        postScript19 ? next.script19Closing.placements :
        postVan ? next.vanFourthArrival.placements :
        postCooperDelivery ? next.elToroClosing.placements :
        postDelivery ? next.deliveryClosing.placements :
        postBasketball ? next.basketballClosing.placements :
        postBrawl ? next.cooperNextClosing.placements : postLoco ? next.postLcFightIntro.placements :
        postLc ? next.lcClosingCinematic.placements : route.postFight.placements;
    const auto player = std::find_if(placements.rbegin(), placements.rend(), [](const auto& cue) {
        return cue.actor == "Player" && cue.visible;
    });
    const float yaw = player == placements.rend() ? 0 : player->rotationDegrees[2];
    playback.player = CityPlayerPose{*checkpoint.position, yaw};
    playback.player->groundTriangle = ground->triangle;
    playback.player->position[2] = ground->height;
    // OG-148: a checkpoint load is a world load: enterMode(0, player, 0, 0) (FollowCamera::init).
    placeCityFollowCamera(city);
    playback.playerCash = *checkpoint.cash;
    playback.playerArmor = *checkpoint.armor[0];
    playback.openingMissionsPaid[0] = true;
    playback.elapsedMs = opening.durationMs;
    playback.nextDialogue = opening.dialogue.size();
    playback.payphoneReached = true;
    playback.enteredVehicle = true;
    playback.payphoneOpponentDisabled = true;
    playback.payphoneOpponentHealth = 0;
    playback.protectionRegistered = true;
    city.payphoneGameplayMs = route.cinematicDurationMs;
    city.nextAudio = opening.audio.size();
    city.startup.reset();
    if (city.achievements)
        city.achievements->restore(sampleRetailSave(checkpoint, windowsOpeningCheckpointVersion, 0));
    if (postLc) {
        playback.openingMissionsPaid[1] = true;
        playback.openingMissionsPaid[2] = postLoco;
        playback.openingMissionsPaid[3] = postCooper;
        playback.openingMissionsPaid[4] = postBrawl;
        playback.openingMissionsPaid[5] = postBasketball;
        playback.openingMissionsPaid[6] = postDelivery;
        playback.openingMissionsPaid[7] = postCooperDelivery;
        playback.openingMissionsPaid[8] = postVan;
        playback.openingMissionsPaid[9] = postScript19;
        playback.openingMissionsPaid[10] = postScript32;
        playback.openingMissionsPaid[11] = postScript33;
        playback.openingMissionsPaid[12] = postScript36;
        playback.nextMissionVehicleActive = true;
        playback.nextMissionVehicleAcquired = true;
        if (postScript36) {
            city.nextMissionMarker = city.payphoneGameplayMs.value_or(0);
            city.weaponShopUnlocked = true;
        } else if (postScript33) activateScript36Checkpoint(city);
        else if (postScript32) activateScript33Checkpoint(city);
        else if (postScript20) activateScript32Checkpoint(city);
        else activatePostLcCheckpoint(city);
    } else {
        activateNextMissionCheckpoint(city);
    }
}

const CityActor& bindMissionVehicle(CityRender& city, std::string_view name,
                                    const std::optional<CityVehicleGeometry>& vehicleGeometry,
                                    const std::optional<CityTerrain::VehicleFootprint>& footprint,
                                    const std::optional<CityAnimationClip>& seated,
                                    const std::optional<std::array<CityVehicleCharacterClips, 2>>& clips)
{
    auto& opening = city.opening;
    const auto actor = std::find_if(opening.actors.begin(), opening.actors.end(), [&](const auto& entry) {
        return entry.payphoneOnly && entry.name == name;
    });
    if (actor == opening.actors.end() || !vehicleGeometry || !footprint)
        throw std::runtime_error("Missing mission vehicle geometry for " + std::string(name));
    const auto& geometry = *vehicleGeometry;
    if (opening.vehicleActor != size_t(actor - opening.actors.begin())) {
        city.vehicleFirstVertex = geometry.vehicleFirstVertex;
        const auto first = city.vertices.begin() + geometry.vehicleFirstVertex;
        city.vehicleVertices.assign(first, first + geometry.vehicleVertexCount);
        city.wheels = geometry.wheels;
        city.vehicleMorphs = geometry.vehicleMorphs;
        city.vehicleNodes = geometry.nodes;
        city.terrain.vehicleFootprint = *footprint;
        // OG-320: the released bit (LevelObject +4 0x400, hummerRemovalPending) belongs to the car this one
        // replaces; the newly enabled mission car's +4 has no 0x400 (LevelObject::enable clears it).
        city.hummerRemovalPending = city.hummerRemovalReady = false;
        opening.vehicleActor = actor - opening.actors.begin();
        opening.vehicleSeated = seated;
        opening.vehicleCharacterClips = clips;
    }
    return *actor;
}

const CityActor& bindHummerGeometry(CityRender& city)
{
    const auto& checkpoint = *city.opening.payphone->postFight.nextCheckpoint;
    return bindMissionVehicle(city, checkpoint.targetVehicle, city.nextVehicleGeometry,
                              city.nextVehicleFootprint, checkpoint.vehicleSeated, checkpoint.vehicleCharacterClips);
}

void activateCarDelivery(CityRender& city)
{
    const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
    city.repairShop = CityRender::RepairShop::inactive;
    city.repairShopMarker.reset();
    city.repairTutorialVisible = false;
    city.deliveryScript.emplace(CityScriptProgram{{{105, route.deliveryWait}}}).unlock(0, 0, 0);
}

void stagePostBasketballVehicle(CityRender& city)
{
    const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
    const auto& actor = bindMissionVehicle(city, route.postBasketballVehicle, city.postBasketballVehicleGeometry,
                                          city.postBasketballVehicleFootprint, route.postBasketballVehicleSeated,
                                          route.postBasketballVehicleClips);
    auto& playback = city.playback;
    const auto& placement = route.postBasketballApproach.front();
    if (placement.actor != actor.name || !placement.visible ||
        !playback.spawnVehicle(actor, city.terrain, placement.position, placement.rotationDegrees[2]))
        throw std::runtime_error("Could not stage the retail script 29 vehicle.");
    playback.nextMissionVehicleActive = true;
    playback.nextMissionVehicleAcquired = false;
    playback.postLcVehicleActive = true;
    clearCityMissionConditions(city);
    playback.locoOpponents.clear();
    playback.locoLockTarget.reset();
    for (const auto& cue : route.postBasketballApproach) {
        if (cue.actor != actor.name) playback.spawnFightOpponent(city.opening, city.terrain, cue, false);
    }
    CityScriptProgram program(1);
    for (const auto& [opcode, payload] : route.postBasketballVehicleCommands)
        program.front().push_back({opcode, payload});
    city.postBasketballVehicleScript.emplace(std::move(program)).unlock(0, 0, 0);
}

void activatePostLcDrive(CityRender& city)
{
    const auto& actor = bindHummerGeometry(city);
    auto& playback = city.playback;
    const auto& mission = *city.opening.payphone->postFight.nextCheckpoint;
    const auto& placements = mission.postLcIntro.placements;
    const auto vehicle = std::find_if(placements.rbegin(), placements.rend(), [&](const auto& cue) {
        return cue.visible && cue.actor == mission.targetVehicle;
    });
    if (vehicle == placements.rend()) throw std::runtime_error("Missing retail script 25 Hummer placement.");
    if (const auto player = std::find_if(placements.rbegin(), placements.rend(), [](const auto& cue) {
            return cue.visible && cue.actor == "Player";
        }); player != placements.rend()) {
        playback.player = CityPlayerPose{player->position, player->rotationDegrees[2]};
        if (const auto ground = city.terrain.groundContact(player->position)) {
            playback.player->position[2] = ground->height;
            playback.player->groundTriangle = ground->triangle;
        }
    }
    playback.vehicle.reset();
    playback.nextMissionVehicleActive = true;
    playback.nextMissionVehicleAcquired = false;
    playback.postLcVehicleActive = true;
    playback.scriptedVehicleExit = false;
    playback.cameraShakeTimer = 0;
    clearCityMissionConditions(city);
    if (!playback.spawnVehicle(actor, city.terrain, vehicle->position, vehicle->rotationDegrees[2]))
        throw std::runtime_error("No walkable ground under the retail script 25 Hummer.");
    // OG-148: the production re-stages the player on foot outside a script camera command.
    placeCityFollowCamera(city);
    city.hummerRouteMarker.reset();
    city.postLcIntroFinished = true;
    city.postLcAmbushFinished = false;
    city.postLcWalkScript.reset();
    city.postLcFightScript.reset();
    playback.locoOpponents.clear();
    playback.locoLockTarget.reset();
    city.postLcWalkMarker.reset();
    city.postLcTailMs.reset();
    city.hummerArrivalFadeMs.reset();
    city.pendingHummerCinematic = nullptr;
    auto& script = city.hummerRouteScript.emplace(CityScriptProgram{{{89, mission.postLcVehicleWait},
        {70, mission.postLcVehicleProtection}, {105, mission.postLcDriveWait}}});
    script.unlock(0, 0, 0);
}

void activateNextMissionVehicle(CityRender& city)
{
    auto& playback = city.playback;
    const auto& checkpoint = *city.opening.payphone->postFight.nextCheckpoint;
    bindHummerGeometry(city);
    if (playback.nextMissionVehicleActive) {
        const auto& placements = checkpoint.cinematic.placements;
        const auto placement = std::find_if(placements.rbegin(), placements.rend(),
            [](const auto& cue) { return cue.actor == "Player" && cue.visible; });
        if (placement != placements.rend()) {
            playback.player = CityPlayerPose{placement->position, placement->rotationDegrees[2]};
            if (const auto ground = city.terrain.groundContact(placement->position)) {
                playback.player->position[2] = ground->height;
                playback.player->groundTriangle = ground->triangle;
            }
        }
    }
    playback.vehicle.reset();
    playback.cameraShakeTimer = 0;
    playback.scriptedVehicleExit = false;
    clearCityMissionConditions(city);
    // OG-148: the production re-stages the player on foot outside a script camera command.
    placeCityFollowCamera(city);
    for (auto& effect : city.vehicleEffects) resetVehicleEffect(effect);
    if (city.radio) city.radio->stop();
    playback.nextMissionVehicleActive = true;
    city.hummerRouteMarker.reset();
    city.pendingHummerCinematic = nullptr;
    city.weaponShopDrive = false;
    city.returningToLc = false;
    city.returnToLcFadeMs.reset();
    city.weaponShopApproach = false;
    city.weaponShopUnlocked = false;
    city.weaponShopTutorialVisible = false;
    city.weaponShopOpen = false;
    city.hummerTutorialVisible = false;
    if (checkpoint.vehicleCheckpoint) {
        auto& script = city.hummerRouteScript.emplace(CityScriptProgram{{{89, checkpoint.vehicleEntryWait},
            {57, checkpoint.vehicleRouteDelay}, {112, checkpoint.vehicleTutorialCommand},
            {70, checkpoint.vehicleProtectionCommand},
            {105, checkpoint.vehicleCheckpointWait}}});
        script.unlock(0, 0, 0);
    }
}

uint32_t nextMissionFadeDuration(const CityRender& city)
{
    const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
    if (city.missionTitleIndex == 10) return route.script20EntranceFadeMs;
    if (city.missionTitleIndex == 9) return route.script19EntranceFadeMs;
    if (city.missionTitleIndex == 8) return route.vanEntranceFadeMs;
    if (city.missionTitleIndex == 7) return route.elToroFadeMs;
    if (city.missionTitleIndex == 6) return route.postBasketballFadeMs;
    if (city.missionTitleIndex == 5) return route.brawlNextFadeMs;
    if (city.missionTitleIndex == 4) return route.cooperNextFadeMs;
    if (city.missionTitleIndex == 3) return route.locoNextFadeMs;
    return city.missionTitleIndex == 2 ? route.postLcFadeMs : route.fadeMs;
}

uint32_t hummerArrivalFadeDuration(const CityRender& city)
{
    if (!city.pendingHummerCinematic) return 0;
    const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
    if (city.pendingHummerCinematic == &route.cooperNextArrival) return route.cooperNextArrivalFadeMs;
    if (city.pendingHummerCinematic == &route.postLcAmbush) return route.postLcArrivalFadeMs;
    if (city.pendingHummerCinematic == &route.postBasketballBriefing) return route.postBasketballBriefingFadeMs;
    if (city.pendingHummerCinematic == &route.elToroClosing) return route.elToroClosingFadeMs;
    if (city.pendingHummerCinematic == &route.vanArrival) return route.vanArrivalFadeMs;
    if (city.pendingHummerCinematic == &route.vanSecondArrival) return route.vanSecondArrivalFadeMs;
    if (city.pendingHummerCinematic == &route.vanThirdArrival) return route.vanThirdArrivalFadeMs;
    if (city.pendingHummerCinematic == &route.vanFourthArrival) return route.vanFourthArrivalFadeMs;
    if (city.pendingHummerCinematic == &route.vanClosing) return route.vanClosingFadeMs;
    if (city.pendingHummerCinematic == &route.script36Intro) return route.script36EntranceFadeMs;
    if (city.pendingHummerCinematic == &route.script36Arrival) return route.script36ArrivalFadeMs;
    if (city.pendingHummerCinematic == &route.script36Closing) return route.script36ClosingFadeMs;
    if (city.pendingHummerCinematic == &route.script33RaceIntro) return route.script33RaceFadeMs;
    if (city.pendingHummerCinematic == &route.script33Intro) return route.script33EntranceFadeMs;
    if (city.pendingHummerCinematic == &route.script32Intro) return route.script32EntranceFadeMs;
    if (city.pendingHummerCinematic == &route.script20Arrival) return route.script20ArrivalFadeMs;
    if (city.pendingHummerCinematic == &route.script19Arrival) return route.script19ArrivalFadeMs;
    if (city.pendingHummerCinematic == &route.script19Interlude) return route.script19InterludeFadeMs;
    if (city.pendingHummerCinematic == &route.script19Closing) return route.script19ClosingFadeMs;
    return 0;
}

const CityCheckpoint& vanDriveCheckpoint(const CityPostFightScene::MissionCheckpoint& route, unsigned leg)
{
    const std::array checkpoints{&route.vanDriveCheckpoint, &route.vanSecondDriveCheckpoint,
                                 &route.vanThirdDriveCheckpoint, &route.vanFourthDriveCheckpoint};
    return checkpoints.at(leg)->value();
}

// OG-147: the Checkpoint level object behind each marker mesh (CityRender::checkpointMeshes order),
// the same checkpoint presentCity poses. Its position is LevelObject::GetPosition.
const CityCheckpoint* cityCheckpointOf(const CityCheckpoint& checkpoint) { return &checkpoint; }
const CityCheckpoint* cityCheckpointOf(const std::optional<CityCheckpoint>& checkpoint)
{
    return checkpoint ? &*checkpoint : nullptr;
}

std::optional<std::array<float, 3>> cityMarkerPosition(const CityRender& city, size_t index,
    const std::optional<std::array<float, 3>>& vehicleObjective, const std::array<float, 3>* raceWaypoint)
{
    const auto& opening = city.opening;
    const CityCheckpoint* checkpoint = nullptr;
    if (index == 0) checkpoint = cityCheckpointOf(opening.checkpoint);
    else if (index == 1) checkpoint = opening.payphone ? &opening.payphone->destination : nullptr;
    else if (index == 2) return vehicleObjective; // poseCityVehicleObjective's position
    else if (opening.payphone && opening.payphone->postFight.nextCheckpoint) {
        const auto& route = *opening.payphone->postFight.nextCheckpoint;
        switch (index) {
        case 3: checkpoint = cityCheckpointOf(route.marker); break;
        case 4: checkpoint = cityCheckpointOf(route.vehicleCheckpoint); break;
        case 5: checkpoint = cityCheckpointOf(route.weaponShopDriveCheckpoint); break;
        case 6: checkpoint = cityCheckpointOf(route.weaponShopApproach); break;
        case 7: checkpoint = cityCheckpointOf(route.weaponShopEntranceMarker); break;
        case 8: checkpoint = cityCheckpointOf(route.returnToLcCheckpoint); break;
        case 9: checkpoint = cityCheckpointOf(route.postLcDriveCheckpoint); break;
        case 10: case 11: case 12: checkpoint = cityCheckpointOf(route.postLcWalkCheckpoints[index - 10]); break;
        case 13: checkpoint = cityCheckpointOf(route.cooperNextDriveCheckpoint); break;
        case 14: checkpoint = cityCheckpointOf(route.basketballCheckpoint); break;
        case 15: checkpoint = cityCheckpointOf(route.postBasketballDestination); break;
        case 16: checkpoint = cityCheckpointOf(route.repairDriveCheckpoint); break;
        case 17: checkpoint = cityCheckpointOf(route.repairShopApproach); break;
        case 18: checkpoint = cityCheckpointOf(route.deliveryCheckpoint); break;
        case 19: checkpoint = cityCheckpointOf(route.elToroCheckpoint); break;
        case 20: checkpoint = cityCheckpointOf(route.elToroDestination); break;
        case 21: checkpoint = cityCheckpointOf(route.elToroDriveCheckpoint); break;
        case 22: case 23: case 24: case 25: checkpoint = &vanDriveCheckpoint(route, unsigned(index - 22)); break;
        case 26: checkpoint = cityCheckpointOf(route.script19DriveCheckpoint); break;
        case 27: checkpoint = cityCheckpointOf(route.script19ReturnCheckpoint); break;
        case 28: checkpoint = cityCheckpointOf(route.script20DriveCheckpoint); break;
        case 29: checkpoint = cityCheckpointOf(route.script32Checkpoint); break;
        case 30: checkpoint = cityCheckpointOf(route.script33Checkpoint); break;
        case 31: checkpoint = cityCheckpointOf(route.script33DriveCheckpoint); break;
        case 32:
            if (raceWaypoint) return *raceWaypoint; // the posed race waypoint
            checkpoint = cityCheckpointOf(route.script33RaceMarker);
            break;
        case 33: case 34: checkpoint = cityCheckpointOf(route.script33UnlockedCheckpoints[index - 33]); break;
        case 35: checkpoint = cityCheckpointOf(route.script36TravelCheckpoint); break;
        case 36: checkpoint = cityCheckpointOf(route.script37Checkpoint); break;
        default: break;
        }
    }
    if (!checkpoint) return std::nullopt;
    return checkpoint->position;
}

// The marker index of surface i: its checkpoint mesh is the last one whose first surface is at or
// before i (the meshes are appended in index order).
std::optional<size_t> cityMarkerIndex(const std::array<std::optional<size_t>, 37>& firstSurfaces, size_t surface)
{
    for (size_t index = firstSurfaces.size(); index-- > 0;)
        if (firstSurfaces[index] && surface >= *firstSurfaces[index]) return index;
    return std::nullopt;
}

void updateCitySpawns(CityRender& city, const CityCameraPose& camera, const CityBounds& query,
                      const CityPlayerPose& player, const CityVehiclePose* vehicle, uint32_t elapsedMs)
{
    auto& scheduler = *city.spawnScheduler;
    syncCitySpawnPlaybackCar(city); // OG-332
    const bool driving = vehicle && vehicle->occupied;
    const auto& position = driving ? vehicle->position : player.position;
    const auto speed = driving ? std::optional{std::abs(vehicle->speed)} : std::nullopt;
    CitySpawnContext context{};
    const auto yaw = (driving ? vehicle->yaw : player.yaw) * 0.01745329252f;
    // The traffic check compares the retail speed in cm per frame to the road speed.
    context.traffic = CitySpawnTraffic{0, position, {std::sin(yaw), -std::cos(yaw), 0},
                                      driving ? vehicle->speed / city.retailFrameRate : 0.f};
    context.nearbyObjects.push_back({player.position, 5, 1});
    if (vehicle && !vehicle->exploded) context.nearbyObjects.push_back({vehicle->position, 3, 1});
    if (city.locoCooper) context.nearbyObjects.push_back({city.locoCooper->position, 3, 1});
    for (const auto& [name, actor] : city.playback.locoOpponents)
        if (!actor.disabled) context.nearbyObjects.push_back({actor.pose.position, 5, 1});

    constexpr CityTerrain::VehicleFootprint pedestrianBody{0, 28, {0, 0, 0}};
    std::vector<CityTrafficObstacle> obstacles;
    if (!driving) obstacles.push_back({player.position, player.yaw, pedestrianBody});
    if (vehicle) obstacles.push_back({vehicle->position, vehicle->yaw, city.terrain.vehicleFootprint});
    if (city.locoCooper)
        obstacles.push_back({city.locoCooper->position, city.locoCooper->yaw,
                             city.cooperFootprint.value_or(city.terrain.vehicleFootprint)});
    for (const auto& [name, actor] : city.playback.locoOpponents)
        if (!actor.disabled) obstacles.push_back({actor.pose.position, actor.pose.yaw, pedestrianBody});
    const auto ambientStart = obstacles.size();
    for (size_t slot = 0; slot < city.spawnPoses.size(); ++slot) {
        auto& pose = city.spawnPoses[slot];
        if (!pose) continue;
        if (citySpawnSlotIsPlaybackCar(city, slot)) {
            // OG-332: GS3DStuff::checkForDespawn 0x2dd0c1 keeps a living Vehicle that is PlayerTest +368, +312 or
            // +316 (0x2dd29c..0x2dd2c2). The bound car is +312 from the enter press and +316 once seated
            // (setLastUsedVehicle). It is CityPlayback::vehicle: the playback car's obstacle and nearby entry stand
            // for it, and no AI drives it.
            const auto word = cityPlayerObjectWord(city, city.opening.actors.at(city.spawnPlaybackCar->actor).name);
            if (city.scriptPlayer.moveToTarget != word && city.scriptPlayer.nearVehicle != word &&
                city.scriptPlayerLastUsedVehicle != word)
                throw RetailScriptError("unbound host: GS3DStuff::checkForDespawn 0x002dd0c1 (the player's SpawnPoint car " +
                                        city.opening.actors.at(city.spawnPlaybackCar->actor).name +
                                        " is not PlayerTest +312/+316/+368)");
            ++context.activeCounts[CitySpawnGroup{pose->groupType, {}}.populationIndex()];
            continue;
        }
        const CitySpawnGroup despawnClass{pose->objectType, {}};
        const auto outer = despawnClass.spawnCenters(camera.eye, camera.target, position[2], speed)[1];
        const auto& current = pose->motion.position;
        const auto x = current[0] - outer[0], y = current[1] - outer[1];
        const auto z = current[2] - outer[2];
        const auto limit = pose->objectType == 3 ? 32397042.f : 9000000.f;
        if (x*x + y*y + z*z >= limit) {
            scheduler.release(slot);
            pose.reset();
            continue;
        }
        const auto& body = pose->objectType == 5 ? pedestrianBody : city.spawnMeshes[slot].footprint;
        obstacles.push_back({current, pose->motion.yaw, body, slot});
    }
    // OG-345: SpawnPoint::resetSpawnTime 0x30642a / spawn 0x3067f6 draw irr::os::Randomizer::rand 0x1e07ed (the
    // application's one Randomizer); the walk's neighbour choice is PhysicAttributes::GetNextRandomPos's lrand48
    // (0x31d026) on the application's one lrand48 stream.
    const auto random = [] { return static_cast<uint32_t>(retailApplicationRandomizer().rand()); };
    const auto walkRandom = [&] {
        if (!city.random48)
            throw std::logic_error("PhysicAttributes::GetNextRandomPos 0x0031cf75 lrand48 (0x31d026): no application "
                                   "lrand48 stream is bound to CityRender::random48.");
        return static_cast<uint32_t>(city.random48->lrand48());
    };
    const auto policeContact = [&](size_t slot, const auto& origin) {
        return city.wanted.level() > 0 && isCityPoliceMetatype(scheduler.spawnPool().metatype(slot)) &&
            cityPoliceHasContact(city.terrain, origin, position);
    };
    unsigned pursuers = 0;
    for (size_t obstacle = ambientStart; obstacle < obstacles.size(); ++obstacle) {
        auto& body = obstacles[obstacle];
        const auto slot = *body.spawnSlot;
        auto& pose = *city.spawnPoses[slot];
        const CitySpawnGroup group{pose.groupType, {}};
        const bool contact = policeContact(slot, pose.motion.position);
        if (pose.pursuing != contact) {
            pose.walk = {};
            pose.drive = {};
        }
        pose.pursuing = contact;
        const auto* target = contact ? &position : nullptr;
        if (pose.objectType == 5)
            pose.walk.advance(city.terrain, pose.motion, city.opening.walkSpeed, elapsedMs, walkRandom, target);
        else if (pose.groupType == 3)
            pose.drive.advance(city.terrain, pose.motion, body.footprint,
                               city.retailFrameRate, elapsedMs, obstacles, slot, target);
        if (policeContact(slot, pose.motion.position)) ++pursuers;
        body.position = pose.motion.position;
        body.yaw = pose.motion.yaw;
        ++context.activeCounts[group.populationIndex()];
        context.nearbyObjects.push_back({body.position, pose.objectType, 1});
    }
    scheduler.advance(elapsedMs, query, camera, position[2], speed, std::move(context), city.wanted.level(),
        false, random,
        [&](size_t slot, uint8_t, const CitySpawnPoint& point) {
            auto origin = point.position;
            const auto ground = city.terrain.groundContact(origin, std::nullopt, 300, 300);
            if (!ground) return false;
            origin[2] = ground->height;
            CityPlayerPose motion{origin, point.rotation[2]};
            motion.groundTriangle = ground->triangle;
            city.spawnPoses[slot] = CityRender::SpawnPose{motion, point.rotation, point.objectType,
                point.objectType == 3 || point.objectType == 11 ? 3 : 5};
            if (policeContact(slot, origin)) ++pursuers;
            return true;
        });
    // OG-162: the native cops' EvNPC 16 (category 3) 18/19 events reach onEvent (setPursuers), then
    // WantedLevelManager::update once per GS3DStuff frame: presentCity calls this after
    // CameraManager::update (stepCityCamera) and before updateVisibility, the GS3DStuff order.
    city.wanted.setPursuers(pursuers);
    city.wanted.update(elapsedMs);
}

void configureCityFrameProbe(CityRender& city)
{
    auto& probe = city.probe;
    if (probe.configured) return;
    probe.configured = true;
    auto& vk = city.context;
    VkPhysicalDeviceProperties properties{};
    VK_CALL(vkGetPhysicalDeviceProperties)(vk.gpu, &properties);
    uint32_t families = 0;
    VK_CALL(vkGetPhysicalDeviceQueueFamilyProperties)(vk.gpu, &families, nullptr);
    std::vector<VkQueueFamilyProperties> familyProperties(families);
    VK_CALL(vkGetPhysicalDeviceQueueFamilyProperties)(vk.gpu, &families, familyProperties.data());
    if (properties.limits.timestampPeriod > 0 && vk.family < families &&
        familyProperties[vk.family].timestampValidBits != 0) {
        VkQueryPoolCreateInfo pool{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        pool.queryType = VK_QUERY_TYPE_TIMESTAMP;
        pool.queryCount = 2;
        check(VK_CALL(vkCreateQueryPool)(vk.device, &pool, nullptr, &probe.timestamps), "vkCreateQueryPool");
        probe.timestampPeriodNs = properties.limits.timestampPeriod;
    }
    char* value = nullptr;
    size_t length = 0;
    if (_dupenv_s(&value, &length, "OPENGANGSTAR_FRAME_DUMP") == 0 && value) {
        const std::string text = value;
        std::free(value);
        const auto separator = text.find('|');
        probe.dumpDirectory = text.substr(0, separator);
        if (separator != std::string::npos) {
            const std::string list = text.substr(separator + 1);
            for (size_t start = 0; start < list.size();) {
                const auto end = std::min(list.find(',', start), list.size());
                if (end > start) probe.dumpFrames.insert(static_cast<uint32_t>(std::stoul(list.substr(start, end - start))));
                start = end + 1;
            }
        }
        if (!vk.swapchainReadable) {
            std::cerr << "OPENGANGSTAR_FRAME_DUMP ignored: the swapchain images cannot be read back.\n";
            probe.dumpFrames.clear();
        }
    }
}

// Records the swapchain image copy after the render pass (final layout PRESENT_SRC).
bool recordCityFrameDump(CityRender& city, uint32_t image, VkExtent2D size)
{
    auto& probe = city.probe;
    if (!probe.dumpFrames.count(probe.presented)) return false;
    auto& vk = city.context;
    const VkDeviceSize bytes = VkDeviceSize(size.width) * size.height * 4;
    if (probe.readbackSize < bytes) {
        if (probe.readback) VK_CALL(vkDestroyBuffer)(vk.device, probe.readback, nullptr);
        if (probe.readbackMemory) VK_CALL(vkFreeMemory)(vk.device, probe.readbackMemory, nullptr);
        VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        buffer.size = bytes;
        buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        check(VK_CALL(vkCreateBuffer)(vk.device, &buffer, nullptr, &probe.readback), "vkCreateBuffer (frame dump)");
        VkMemoryRequirements requirements{};
        VK_CALL(vkGetBufferMemoryRequirements)(vk.device, probe.readback, &requirements);
        probe.readbackMemory = allocate(vk, requirements,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(VK_CALL(vkBindBufferMemory)(vk.device, probe.readback, probe.readbackMemory, 0), "vkBindBufferMemory");
        probe.readbackSize = bytes;
    }
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = vk.images.at(image);
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VK_CALL(vkCmdPipelineBarrier)(vk.command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                  VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {size.width, size.height, 1};
    VK_CALL(vkCmdCopyImageToBuffer)(vk.command, barrier.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                    probe.readback, 1, &copy);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VK_CALL(vkCmdPipelineBarrier)(vk.command, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                  VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    return true;
}

// Writes the read-back image as a 24-bit BMP after finishFrame has waited for the queue.
void writeCityFrameDump(CityRender& city, VkExtent2D size)
{
    auto& vk = city.context;
    const auto& probe = city.probe;
    void* mapped = nullptr;
    check(VK_CALL(vkMapMemory)(vk.device, probe.readbackMemory, 0, probe.readbackSize, 0, &mapped), "vkMapMemory");
    const auto* pixels = static_cast<const uint8_t*>(mapped);
    const bool rgba = vk.swapchainFormat == VK_FORMAT_R8G8B8A8_UNORM || vk.swapchainFormat == VK_FORMAT_R8G8B8A8_SRGB;
    const uint32_t row = (size.width * 3 + 3) & ~3u;
    std::vector<uint8_t> file(54 + size_t(row) * size.height, 0);
    const auto put = [&](size_t at, uint32_t value, int count) {
        for (int i = 0; i < count; ++i) file[at + i] = uint8_t(value >> (8 * i));
    };
    file[0] = 'B';
    file[1] = 'M';
    put(2, uint32_t(file.size()), 4);
    put(10, 54, 4);
    put(14, 40, 4);
    put(18, size.width, 4);
    put(22, size.height, 4);
    put(26, 1, 2);
    put(28, 24, 2);
    put(34, uint32_t(file.size() - 54), 4);
    for (uint32_t y = 0; y < size.height; ++y)
        for (uint32_t x = 0; x < size.width; ++x) {
            const auto* source = pixels + (size_t(y) * size.width + x) * 4;
            auto* target = file.data() + 54 + size_t(size.height - 1 - y) * row + size_t(x) * 3;
            target[0] = rgba ? source[2] : source[0];
            target[1] = source[1];
            target[2] = rgba ? source[0] : source[2];
        }
    VK_CALL(vkUnmapMemory)(vk.device, probe.readbackMemory);
    const auto path = probe.dumpDirectory + "\\frame_" + std::to_string(probe.presented) + ".bmp";
    std::FILE* output = nullptr;
    if (fopen_s(&output, path.c_str(), "wb") != 0 || !output)
        throw std::runtime_error("Could not write the frame dump " + path);
    std::fwrite(file.data(), 1, file.size(), output);
    std::fclose(output);
    std::cout << "Wrote frame dump " << path << '\n';
}

// OG-150: OPENGANGSTAR_FRAME_DUMP=<dir>[|...] also writes the GameSWF menu images that the
// smoke test presents (BGRA, 24-bit BMP), named <dir>\menu_<name>.bmp.
void dumpMenuImage(const Image& image, const char* name)
{
    char* value = nullptr;
    size_t length = 0;
    if (_dupenv_s(&value, &length, "OPENGANGSTAR_FRAME_DUMP") != 0 || !value) return;
    std::string directory = value;
    std::free(value);
    directory = directory.substr(0, directory.find('|'));
    const uint32_t row = (image.width * 3 + 3) & ~3u;
    std::vector<uint8_t> file(54 + size_t(row) * image.height, 0);
    const auto put = [&](size_t at, uint32_t word, int count) {
        for (int i = 0; i < count; ++i) file[at + i] = uint8_t(word >> (8 * i));
    };
    file[0] = 'B';
    file[1] = 'M';
    put(2, uint32_t(file.size()), 4);
    put(10, 54, 4);
    put(14, 40, 4);
    put(18, image.width, 4);
    put(22, image.height, 4);
    put(26, 1, 2);
    put(28, 24, 2);
    put(34, uint32_t(file.size() - 54), 4);
    for (uint32_t y = 0; y < image.height; ++y)
        for (uint32_t x = 0; x < image.width; ++x) {
            const uint32_t pixel = image.bgra[size_t(y) * image.width + x];
            auto* target = file.data() + 54 + size_t(image.height - 1 - y) * row + size_t(x) * 3;
            target[0] = uint8_t(pixel);
            target[1] = uint8_t(pixel >> 8);
            target[2] = uint8_t(pixel >> 16);
        }
    const auto path = directory + "\\menu_" + name + ".bmp";
    std::FILE* output = nullptr;
    if (fopen_s(&output, path.c_str(), "wb") != 0 || !output)
        throw std::runtime_error("Could not write the menu dump " + path);
    std::fwrite(file.data(), 1, file.size(), output);
    std::fclose(output);
    std::cout << "Wrote menu dump " << path << '\n';
}

// OG-138: the opening camera's draw list. The first presented New Game frame is the
// opening cinematic's first camera (startup script at 0 ms) on a freshly compiled grid.
// tests/retail_batch_grid.cpp replays this camera (`opening`) and its digest was compared
// with the original CBatchGridSceneNode::OnRegisterSceneNode/render execution
// (port/build/reviews/OG-138, og137_oracle.py). A frame digest does not depend on
// earlier frames as long as the tick changes.
// OG-148: with the original CameraManager the first frame drawn from a SceneCamera is the
// startup's CamSet SceneCamera_C2M0_08 (0 ms) and SceneCamera_C2M0_07 (20000 ms) in one frame,
// then CameraManager::update(250): 0.0125 of the way from shot 08 to shot 07 (fixture
// `opening148`, rerun through og137_oracle.py and the frustum oracle, OG-148).
constexpr std::array<uint32_t, 10> openingCameraBits{0xc745e356, 0xc6ff72d3, 0x447add9a, 0xc74c5463, 0xc70b9d70,
                                                  0x4460d266, 0x3fc00000, 0x3f5f66f3, 0x42480000, 0x460ca000};
constexpr uint64_t openingDrawListDigest = 0x51cf5fe1673f877full; // OG-144 compile stream (BATCH_GRID.md)
// OG-383: the opening billboard pose (CityStaticBatches::Frame::billboardDigest: 11 registered billboard draws).
// A port regression pin (identical in Release and Debug), not an original-oracle value.
constexpr uint64_t openingBillboardPoseDigest = 0x8742c517af531b05ull;
constexpr size_t openingBillboardDraws = 11;

// OG-144: the SMaterial words SMaterial::operator< compares for a production surface
// (STransparentNodeEntry tie-break). The original compares ITexture pointers, which are
// allocation addresses; the texture table order (0x0A000000 + 0x40 * index, the id scheme
// of retailBatchCityStream) stands in for them.
RetailBatchMaterial cityTransparentSortMaterial(const CitySurface& surface,
                                                const std::map<std::string, CityTexture>& textures)
{
    const auto id = [&](const std::string& name) -> uint32_t {
        if (name.empty()) return 0;
        const auto found = textures.find(name);
        if (found == textures.end()) return 0;
        return 0x0A000000u + 0x40u * static_cast<uint32_t>(std::distance(textures.begin(), found));
    };
    RetailBatchMaterial m;
    m.type = static_cast<uint32_t>(surface.materialMode);
    m.texture[0] = id(surface.texture);
    if (!surface.additionalTextures.empty()) m.texture[1] = id(surface.additionalTextures[0]);
    if (surface.material) {
        m.word0 = surface.material->vertexColorControl;
        m.flags = surface.material->flags;
        m.ambient = surface.material->ambient;
        m.emissive = surface.material->emissive;
        m.specular = surface.material->specular;
        m.diffuse = surface.material->diffuse;
        m.dirty = surface.material->dirtyFlags;
    }
    return m;
}

void checkOpeningStaticFrame(const CityRender& city)
{
    if (!city.staticBatches || !city.firstStaticFrame)
        throw std::runtime_error("Opening smoke test did not draw the compiled static city.");
    const auto& frame = *city.firstStaticFrame;
    std::cout << "Opening camera words";
    for (const auto word : frame.cameraBits) std::cout << " 0x" << std::hex << word << std::dec;
    std::cout << ".\nOpening static city draw list: " << frame.registrations << " batch registrations, "
              << frame.draws << " batch draws, " << frame.indices << " indices, digest 0x" << std::hex
              << frame.drawListDigest << "; visibility pass renderables " << std::dec << frame.renderables
              << " (digest 0x" << std::hex << frame.renderableDigest << std::dec << "), "
              << frame.animatedBillboards << " visible billboards animated.\n";
    // OG-383: the billboard pose (CityStaticBatches::Frame::billboardDigest), beside the draw-list digests.
    std::cout << "Opening billboard pose: " << frame.billboardDraws << " billboard draws, digest 0x" << std::hex
              << frame.billboardDigest << std::dec << ".\n";
    if (frame.cameraBits != openingCameraBits)
        throw std::runtime_error("The opening camera changed; the original-oracle draw-list fixture does not apply.");
    if (frame.drawListDigest != openingDrawListDigest)
        throw std::runtime_error("The opening static city draw list differs from the original-oracle registration order.");
    if (frame.billboardDraws != openingBillboardDraws || frame.billboardDigest != openingBillboardPoseDigest)
        throw std::runtime_error("The opening billboard pose differs from its OG-383 regression pin.");
    if (!frame.registrations || !frame.draws)
        throw std::runtime_error("The opening camera registered no static city batches.");
    std::cout << "Opening static city draw list matches the original-oracle registration order.\n";
}

std::string cityFrameTimingSummary(const CityRender& city)
{
    const auto summary = [](const std::vector<double>& values) {
        if (values.empty()) return std::string("n/a");
        auto sorted = values;
        std::sort(sorted.begin(), sorted.end());
        double total = 0;
        for (const auto v : values) total += v;
        char text[160];
        std::snprintf(text, sizeof text, "mean %.3f ms, median %.3f ms, p95 %.3f ms, max %.3f ms",
                      total / values.size(), sorted[sorted.size() / 2],
                      sorted[std::min(sorted.size() - 1, sorted.size() * 95 / 100)], sorted.back());
        return std::string(text);
    };
    return std::to_string(city.probe.cpuMs.size()) + " city frames; CPU record " + summary(city.probe.cpuMs) +
        "; GPU render pass " + summary(city.probe.gpuMs);
}

// OG-148: the production state the world's CameraManager host reads.
CityCameraScene cityCameraScene(CityRender& city)
{
    return {city.opening, city.terrain, city.playback, city.payphoneTargetLocked};
}

// GS3DStuff::load's camera steps (CameraManager::getInstance, setFarValue(9000), enterMode(0,
// player, 0, 0), setTouchScreenInputs(!isInCinematic)) once the world's poses exist.
void loadCityCamera(CityRender& city)
{
    city.camera = CityCameraWorld{};
    city.openingCameraTimeline = {};
    city.sceneCameraTimeline = {};
    city.cameraUpdating = false;
    city.cameraElapsedMs = 0;
    city.cameraDragHeld = false;
    city.startupCameraCommands.clear();
    const bool inCinematic = city.startup.has_value();
    cityCameraLoad(city.camera, cityCameraScene(city), inCinematic);
    city.cameraLoaded = true;
}

// A production re-placement of the player outside a script (checkpoint restore, mission
// re-staging): FollowCamera::init behind the new pose, as world load's enterMode(0, player, 0, 0).
void placeCityFollowCamera(CityRender& city)
{
    if (!city.cameraLoaded) return;
    cityCameraEnterMode(city.camera, cityCameraScene(city), 0, CityCameraWorld::player, 0.0f, 0);
}

// One CameraManager frame: the ScriptManager::update camera commands that preceded it this frame
// (the startup Script VM's CamSet/CamDefault, or the decoded CamSet/CamDefault timeline of the
// production cinematic in progress), PlayerTest::_SetTarget's camera switch, then
// CameraManager::update(elapsed ms).
void stepCityCamera(CityRender& city)
{
    if (!city.cameraLoaded || !city.cameraUpdating) return;
    auto& world = city.camera;
    const auto scene = cityCameraScene(city);
    const auto elapsed = std::exchange(city.cameraElapsedMs, 0.);
    const auto& opening = city.opening;
    auto commands = std::exchange(city.startupCameraCommands, {});
    if (city.startup)
        for (auto& command : city.startup->takeCameraCommands()) commands.push_back(std::move(command));
    for (const auto& command : commands) {
        if (command.scene)
            cityCameraSceneShot(world, scene, opening.namedCameras.at(*command.scene), command.transitionMs);
        else
            cityCameraDefault(world, scene, command.transitionMs);
    }
    if (city.startup) {
        // The decoded opening timeline repeats the startup's own CamSets before the handoff
        // (the VM above executed them); script 17's visual track starts at handoffMs.
        city.openingCameraTimeline.prime(&opening.cameras, opening.cameras, opening.handoffMs);
    } else {
        const auto payphoneMs = city.payphoneCinematic ? std::optional{city.payphoneCinematic->elapsedMs()} : std::nullopt;
        const auto missionMs = city.postFightCinematic ? std::optional{city.postFightCinematic->elapsedMs()} : std::nullopt;
        const auto* missionScene = city.activeMissionCinematic;
        const auto sceneMs = missionMs ? missionMs : payphoneMs;
        const auto* shots = missionScene ? &missionScene->cameras
            : opening.payphone && payphoneMs ? &opening.payphone->cinematicCameras : nullptr;
        if (sceneMs && shots) {
            city.sceneCameraTimeline.advance(world, scene, shots, *shots,
                                             missionScene ? missionScene->followCameraMs : std::nullopt,
                                             missionScene ? missionScene->followCameraTransitionMs : 0, *sceneMs);
        } else {
            city.sceneCameraTimeline.source = nullptr;
            city.openingCameraTimeline.advance(world, scene, &opening.cameras, opening.cameras,
                                               opening.followCameraMs, opening.followCameraBlendMs,
                                               city.playback.elapsedMs);
            // A production cinematic whose decoded timeline has no CamDefault (the payphone
            // call, scenes without followCameraMs) ended while its SceneCamera still holds the
            // view: the script's own CamDefault is not decoded, so it returns at 0 ms.
            if (world.manager.mode == 3 && city.openingCameraTimeline.followed) cityCameraDefault(world, scene, 0);
        }
    }
    cityCameraTrackTarget(world, scene, city.scriptPlayerCar.flags240);
    cityCameraUpdate(world, scene, elapsed);
}

// OG-320: the release model of the production mission car. Script::executeCommand case 23 Release
// (0x33b340) sets LevelObject +4 |= 0x400 and leaves the object enabled; Script::rewind (0x339abe) does the
// same for a driven script car instead of disabling it. The only reader is GS3DStuff::checkForDespawn
// 0x2dd0c1 (mask 0x490 at 0x2dd0ce), which GS3DStuff::update calls for every GameObjectManager list-0 object
// (0x2e0880 / 0x2e0894): a living Vehicle that is PlayerTest +368, +312 or +316 is kept (0x2dd29c..0x2dd2c2);
// otherwise it is despawned once its squared distance from SpawnPoint::s_outterCenterCar reaches 32397042
// (0x2dd334) or +4 has 0x800. A named object's GameObjectManager::despawn 0x316579 is LevelObject::disable.
// The body is the native retailGs3dCheckForDespawn (world_host_gs3d.cpp); this world answers its reads for
// the one production car (CityRender::playback.vehicle, the opening vehicle actor) while it is released
// (CityRender::hummerRemovalPending is its +4 bit 0x400).
class CityReleasedCarObject final : public RetailGameObjectListEntity {
public:
    explicit CityReleasedCarObject(std::string name) : actorName(std::move(name)) {}
    // The walk reads the object only through the RetailGs3dWorld below; a list or update call has no
    // production GameObjectManager behind it.
    void update(int32_t) override { throw RetailScriptError("unbound host: LevelObject::update of " + actorName + " (no production GameObjectManager)"); }
    const char* name() const override { return actorName.c_str(); }
    int32_t levelCategory() override { return 3; }
    bool isDead() override { throw RetailScriptError("unbound host: LevelObject vt+0x54 of " + actorName + " (read through CityReleasedCarWorld)"); }
    int32_t metatype() override { throw RetailScriptError("unbound host: LevelObject::GetMetatype 0x00316a51 (" + actorName + ")"); }
    void setName(std::string_view) override { throw RetailScriptError("unbound host: LevelObject::setName (" + actorName + ")"); }

private:
    std::string actorName;
};

class CityReleasedCarWorld final : public RetailGs3dWorld {
public:
    CityReleasedCarWorld(CityRender& owner, const CityCameraPose& cameraPose, CityReleasedCarObject& released)
        : city(owner), camera(cameraPose), object(released) {}
    bool despawned = false;

    std::uint32_t flags4(RetailGs3dObject o) override
    {
        car(o, "LevelObject +4");
        // LevelObject::enable 0x316849 sets +4 |= 3; Release adds 0x400. No production path sets 0x800,
        // 0x80 or 0x10 on the named mission car.
        return 3u | 0x400u;
    }
    std::int32_t category(RetailGs3dObject o) override { car(o, "LevelObject::s_type"); return 3; }
    bool isDead(RetailGs3dObject o) override { return car(o, "Vehicle vt+0x54 isDead").exploded; }
    RetailGs3dPoint position(RetailGs3dObject o) override { return car(o, "LevelObject::GetPosition").position; }
    std::int32_t npcState428(RetailGs3dObject) override { notNpc("NPC +428"); }
    std::uint32_t npcFlags356(RetailGs3dObject) override { notNpc("NPC +356"); }
    std::int32_t vehicleKind240(RetailGs3dObject o) override
    {
        car(o, "Vehicle +240");
        // Vehicle::Load 0x310078: +240 = the level record's Structs::Vehicle +72 (CityRender::levelVehicleKind240).
        const auto found = city.levelVehicleKind240.find(std::string_view(object.name()));
        if (found == city.levelVehicleKind240.end())
            throw RetailScriptError("unbound host: Vehicle +240 of " + std::string(object.name()) + " (no level Structs::Vehicle record)");
        return found->second;
    }
    std::uint32_t vehicleFlags344(RetailGs3dObject o) override
    {
        car(o, "Vehicle +344");
        throw RetailScriptError("unbound host: GS3DStuff::checkForDespawn 0x2dd2ca Vehicle +344 of " + std::string(object.name()) +
                                " (a +240 == 3 mission car: no production Vehicle flags344 word)");
    }
    std::int32_t vehicleRadius928(RetailGs3dObject) override { proximityOnly("Vehicle +928"); }
    bool getPlayer() override { return city.playback.player.has_value(); }
    RetailGs3dPoint playerPosition() override
    {
        // (player + 4) vt+0x30: the seated player's Character follows the car (vehicleCharacterTransform).
        const auto& car = *city.playback.vehicle;
        return car.occupied ? car.position : city.playback.player->position;
    }
    bool playerFieldIs(PlayerField field, RetailGs3dObject o) override
    {
        car(o, "PlayerTest +368 / +312 / +316");
        const auto word = cityPlayerObjectWord(city, object.name());
        switch (field) {
        case PlayerField::moveToTarget368: return city.scriptPlayer.moveToTarget == word;
        case PlayerField::nearVehicle312: return city.scriptPlayer.nearVehicle == word;
        case PlayerField::lastUsedVehicle316: return city.scriptPlayerLastUsedVehicle == word;
        }
        throw std::logic_error("Unknown PlayerTest field.");
    }
    void setPlayerNearVehicle(RetailGs3dObject) override { proximityOnly("PlayerTest +312 store"); }
    RetailGs3dObject playerMoveToTarget() override { proximityOnly("PlayerTest +368"); }
    std::uint32_t playerFlags240() override { proximityOnly("PlayerTest +240"); }
    bool playerHasVehicle() override { proximityOnly("Character::getVehicle"); }
    RetailGs3dPoint playerVehiclePosition() override { proximityOnly("PlayerTest::getVehicle 0x301231"); }
    RetailGs3dPoint outerCenterCivilian() override
    {
        throw std::logic_error("GS3DStuff::checkForDespawn read s_outterCenterCiv for the production car (s_type 3).");
    }
    RetailGs3dPoint outerCenterCar() override
    {
        // SpawnPoint::UpdateSpawnCenters 0x307101 over the camera, as updateCitySpawns computes it.
        const auto& car = *city.playback.vehicle;
        const auto& position = car.occupied ? car.position : city.playback.player->position;
        const auto speed = car.occupied ? std::optional{std::abs(car.speed)} : std::nullopt;
        return CitySpawnGroup{3, {}}.spawnCenters(camera.eye, camera.target, position[2], speed)[1];
    }
    RetailGs3dObject despawn(RetailGs3dObject o) override
    {
        // GameObjectManager::despawn 0x316579: a named object is LevelObject::disable (0x3165b0) and the
        // walk goes on with its list successor (the production car has none).
        car(o, "GameObjectManager::despawn 0x316579");
        despawned = true;
        return nullptr;
    }
    std::size_t vehicleCount() override { proximityOnly("GS3DStuff vehicle vector"); }
    RetailGs3dObject vehicle(std::size_t) override { proximityOnly("GS3DStuff vehicle vector"); }
    std::size_t pickableCount() override { proximityOnly("GS3DStuff pickable vector"); }
    RetailGs3dObject pickable(std::size_t) override { proximityOnly("GS3DStuff pickable vector"); }
    bool isDoorClear(RetailGs3dObject, bool) override { proximityOnly("Vehicle::isDoorClear 0x30a731"); }
    bool hudIsNearShop() override { proximityOnly("CHudManager::isNearShop 0x323a45"); }
    void hudNearCar() override { proximityOnly("CHudManager::nearCar 0x323aa5"); }
    void hudNotNearCar() override { proximityOnly("CHudManager::notNearCar 0x323a8d"); }
    bool isInCinematic() override { proximityOnly("ScriptManager::isInCinematic 0x33d04d"); }
    void pickup(RetailGs3dObject) override { proximityOnly("Item::pickup 0x2fcff9"); }

private:
    CityRender& city;
    const CityCameraPose& camera;
    CityReleasedCarObject& object;

    CityVehiclePose& car(RetailGs3dObject o, const char* callee)
    {
        if (o != &object || !city.playback.vehicle)
            throw std::logic_error(std::string("GS3DStuff::checkForDespawn read ") + callee + " of an object other than the released production car.");
        return *city.playback.vehicle;
    }
    [[noreturn]] void notNpc(const char* callee)
    {
        throw std::logic_error(std::string("GS3DStuff::checkForDespawn read ") + callee + " of the production car (s_type 3).");
    }
    [[noreturn]] void proximityOnly(const char* callee)
    {
        throw std::logic_error(std::string(callee) + " is a checkVehicleProximity / checkPickableProximity read, not a checkForDespawn one.");
    }
};

// One GS3DStuff::update list-0 visit of the released production car. A despawn is LevelObject::disable of
// the car: the playback leaves it at the start of the next update (hummerRemovalReady).
void cityReleasedCarCheck(CityRender& city, const CityCameraPose& camera)
{
    if (!city.hummerRemovalPending || !city.playback.vehicle || !city.playback.player || !city.opening.vehicleActor) return;
    CityReleasedCarObject object(city.opening.actors.at(*city.opening.vehicleActor).name);
    CityReleasedCarWorld world(city, camera, object);
    retailGs3dCheckForDespawn(world, &object);
    if (world.despawned) city.hummerRemovalReady = true;
}

bool presentCity(CityRender& city, VkExtent2D size, size_t* lightDraws = nullptr, uint32_t spawnElapsedMs = 0)
{
    auto& vk = city.context;
    configureCityFrameProbe(city);
    const auto captions = selectCityCaptions(city);
    syncCityMenuTexts(city, captions);
    const auto probeStart = std::chrono::steady_clock::now();
    const auto elapsedMs = city.playback.elapsedMs;
    const auto payphoneMs = city.payphoneCinematic ? std::optional{city.payphoneCinematic->elapsedMs()} : std::nullopt;
    const auto postFightMs = city.postFightCinematic ? std::optional{city.postFightCinematic->elapsedMs()} : std::nullopt;
    const auto* missionScene = city.activeMissionCinematic;
    const auto actorSceneMs = city.payphoneGameplayMs ? city.payphoneGameplayMs : payphoneMs;
    const auto* actorScene = city.postLcTailMs && !missionScene
        ? &city.opening.payphone->postFight.nextCheckpoint->postLcTail : missionScene;
    const auto actorMissionMs = postFightMs ? postFightMs : city.postLcTailMs;
    const auto* vehicle = city.playback.vehicle ? &*city.playback.vehicle : nullptr;
    const auto cinematicVehicle = vehicle && missionScene && postFightMs && city.opening.vehicleActor
        ? cityCinematicVehiclePose(*missionScene, city.opening.actors.at(*city.opening.vehicleActor).name,
                                   *vehicle, city.terrain, *postFightMs)
        : std::nullopt;
    if (cinematicVehicle) vehicle = &*cinematicVehicle;
    const auto* player = city.playback.player ? &*city.playback.player : nullptr;
    std::optional<CityPlayerPose> debriefPlayer;
    if (player && postFightMs && city.script36Debrief && missionScene == &*city.script36Debrief) {
        if (const auto* motion = cityCinematicMotion(*missionScene, "Player", *postFightMs)) {
            debriefPlayer = *player;
            debriefPlayer->position = cityCinematicTravelPosition(motion->travel, *postFightMs);
            player = &*debriefPlayer;
        }
    }
    const bool updateSpawns = spawnElapsedMs && city.spawnScheduler && player && city.payphoneGameplayMs &&
        !city.payphoneRevealMs && !payphoneMs && !postFightMs && !city.playback.missionFailure;
    // OG-148: CameraManager::update in GS3DStuff::update order (after the frame's player,
    // vehicle and script updates), then everything reads the camera node only.
    stepCityCamera(city);
    const auto& cameraNode = city.camera.manager.node;
    const std::array<float, 3> cameraEye = cameraNode.position;  // absolute position (no parent)
    const CityCameraPose cameraPose{cameraNode.position, cameraNode.target};
    CityBounds spawnQuery;
    const auto aspect = float(size.width) / size.height;
    const auto camera = cityCameraMatrix(cameraNode, aspect, updateSpawns ? &spawnQuery : nullptr);
    if (updateSpawns) updateCitySpawns(city, cameraPose, spawnQuery, *player, vehicle, spawnElapsedMs);
    // OG-320: GS3DStuff::update's checkForDespawn walk (0x2e0880) over the released production car.
    cityReleasedCarCheck(city, cameraPose);
    // OG-138: the original frame. updateVisibility and the batch grid see the CameraManager
    // camera node: position, target, up, FOV, near and far (OG-148) and the device aspect.
    // OG-378: between them, the root walk's billboard-root OnAnimate runs on the CityStaticBatches'
    // own RetailCityScene, this switch-off path's one owner of that state (no RetailWorldSession here).
    const CityStaticBatches::Frame* staticFrame = nullptr;
    if (city.staticBatches) {
        RetailVisibilityCamera retailCamera;
        retailCamera.position = cameraNode.position;
        retailCamera.target = cameraNode.target;
        retailCamera.up = cameraNode.up;
        retailCamera.fovRadians = cameraNode.fov;
        retailCamera.nearValue = cameraNode.nearValue;
        retailCamera.farValue = cameraNode.farValue;
        retailCamera.aspect = aspect;
        // os::Timer::TickCount: milliseconds, strictly increasing between frames. OG-367: switch-off CityRender only (OG-290
        // retires it); the original TickCount is RetailVirtualTimer::tickCount() (tick 0x1e0a00, read through GOT 0x4b4610
        // by CBatchGridSceneNode / CBatchSceneNode OnRegisterSceneNode), which a switch-on drawAll's batch grid must read.
        const auto now = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - city.batchClock).count()) + 1;
        city.batchTick = std::max(city.batchTick + 1, now);
        staticFrame = &city.staticBatches->update(retailCamera, city.batchTick,
                                                  static_cast<uint32_t>(std::clamp(spawnElapsedMs, 0u, 250u)),
                                                  city.vertices.data());
        CityRender::StaticFrameRecord record;
        record.drawListDigest = staticFrame->drawListDigest;
        record.renderableDigest = staticFrame->renderableDigest;
        record.billboardDigest = staticFrame->billboardDigest;
        record.billboardDraws = staticFrame->billboardDraws.size();
        record.registrations = staticFrame->batches->registrations.size();
        for (const auto& registration : staticFrame->batches->registrations)
            for (const auto& draw : registration.draws) {
                ++record.draws;
                record.indices += draw.indices.size();
            }
        record.renderables = staticFrame->visibility->renderables.size();
        record.animatedBillboards = staticFrame->animatedBillboards;
        const std::array<float, 10> words{retailCamera.position[0], retailCamera.position[1], retailCamera.position[2],
            retailCamera.target[0], retailCamera.target[1], retailCamera.target[2], retailCamera.aspect,
            retailCamera.fovRadians, retailCamera.nearValue, retailCamera.farValue};
        std::memcpy(record.cameraBits.data(), words.data(), sizeof words);
        city.lastStaticFrame = record;
        // OG-148: the opening fixture frame is the first one drawn from a SceneCamera (the
        // startup's first CamSet); the load frame precedes the first GS3DStuff::update.
        if (!city.firstStaticFrame && city.camera.updates && city.camera.manager.mode == 3)
            city.firstStaticFrame = record;
    }
    const bool failed = city.playback.missionFailure.has_value();
    const bool showMinimap = city.minimapWidth && player && !city.playback.activeDialogue && !failed &&
        !payphoneMs && !postFightMs;
    std::optional<std::array<float, 2>> minimapMarker;
    std::optional<std::array<int32_t, 2>> minimapNorth;
    std::vector<std::array<float, 2>> killTargetMarkers;
    size_t minimapMarkerStep = 0;
    const auto* race = city.playback.script33Race ? &*city.playback.script33Race : nullptr;
    const std::array<float, 3>* raceWaypoint = nullptr;
    if (race && !race->finished && !failed) {
        const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
        if (race->playerWaypoint < route.script33RaceCourse.size())
            raceWaypoint = &route.script33RaceCourse[race->playerWaypoint];
    }
    // OG-332: a SpawnPoint car the player drives is posed by its spawn slot (updateCitySpawns), not over the
    // vehicle geometry of the mission car it replaced.
    const bool spawnPlaybackCar = city.spawnPlaybackCar && city.opening.vehicleActor == city.spawnPlaybackCar->actor;
    const bool updateVehicle = vehicle && !city.vehicleVertices.empty() && !spawnPlaybackCar;
    auto cooperPose = city.locoCooper;
    if (city.cooperActor && city.cooperGeometry && postFightMs) {
        const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
        if (missionScene == &route.locoCooperIntro || missionScene == &route.elToroDeparture) {
            const auto& actor = city.opening.actors[*city.cooperActor];
            cooperPose = cityStagedVehiclePose(*missionScene, actor.name, city.terrain, *postFightMs);
        }
    }
    const auto wheelOffsets = updateVehicle
        ? cityVehicleWheelOffsets(city.opening.actors.at(*city.opening.vehicleActor), *vehicle,
                                  city.wheels, city.terrain) : std::vector<float>{};
    const auto lights = vehicle && !city.playback.nextMissionVehicleActive && !vehicle->exploded && !city.vehicleLights.empty() &&
            (vehicle->lightEffects[0] || vehicle->lightEffects[1])
        ? cityVehicleLightFrames(city.opening.actors.at(*city.opening.vehicleActor), *vehicle,
                                 city.wheels, wheelOffsets) : std::nullopt;
    const bool updateWalkMarker = !city.checkpointMeshes[0].empty() && elapsedMs >= city.opening.durationMs &&
                                  !city.playback.timeAfterCheckpointMs;
    const bool updateRouteMarker = !city.checkpointMeshes[1].empty() && city.playback.payphoneActive &&
                                   !city.playback.payphoneReached;
    const auto vehicleObjective = city.playback.vehicleObjectivePosition(city.opening);
    const bool updateVehicleMarker = !failed && vehicleObjective && !city.checkpointMeshes[2].empty();
    const bool postLc = city.playback.openingMissionsPaid[1];
    const size_t footMarkerIndex = city.script36Travel ? 35 : city.playback.openingMissionsPaid[10] ? 30 :
        city.script32Unlocked ? 29 : city.playback.openingMissionsPaid[6] ? 19 : !postLc && city.weaponShopUnlocked ? 7 :
        !postLc && city.weaponShopApproach ? 6 : 3;
    const bool script36Completed = city.playback.openingMissionsPaid[12];
    const bool showRaceUnlocks = city.playback.openingMissionsPaid[11] && !city.script36Travel &&
        city.nextMissionMarker && !failed;
    const bool updateNextMissionMarker = !showRaceUnlocks && city.nextMissionMarker && !failed && !city.checkpointMeshes[footMarkerIndex].empty();
    const bool updateHummerMarker = city.hummerRouteMarker && !failed && !city.checkpointMeshes[4].empty();
    const bool updateShopMarker = city.hummerRouteMarker && city.weaponShopDrive && !failed &&
        !city.returningToLc && !city.checkpointMeshes[5].empty();
    const bool updateLcMarker = city.hummerRouteMarker && city.returningToLc && !failed &&
        !city.checkpointMeshes[8].empty();
    const bool cooperNextDrive = city.missionTitleIndex == 4;
    const bool updateScript19Return = city.script19ReturnMarker && !failed && !postFightMs &&
        !city.checkpointMeshes[27].empty();
    const size_t missionCarMarker = city.missionTitleIndex == 11 ? 31 : city.missionTitleIndex == 10 ? 28 : 26;
    const bool updateMissionCarDrive = city.missionCarDriveMarker && !failed && !postFightMs &&
        !city.checkpointMeshes[missionCarMarker].empty();
    const bool updateScript19Drive = updateMissionCarDrive && missionCarMarker == 26;
    const bool updateScript20Drive = updateMissionCarDrive && missionCarMarker == 28;
    const bool updateScript33Drive = updateMissionCarDrive && missionCarMarker == 31;
    const size_t vanMarkerIndex = 22 + city.vanDriveLeg;
    const bool updateVanDrive = city.vanDriveMarker && !failed && !postFightMs &&
        !city.checkpointMeshes[vanMarkerIndex].empty();
    const bool updateElToroDrive = city.elToroDriveMarker && !failed && !postFightMs &&
        !city.checkpointMeshes[21].empty();
    const bool updateElToroDestination = city.elToroDestinationMarker && !failed && !postFightMs &&
        !city.checkpointMeshes[20].empty();
    const bool updateDeliveryMarker = city.deliveryMarker && !failed && !postFightMs &&
        !city.checkpointMeshes[18].empty();
    const bool updateRepairShopMarker = city.repairShopMarker && !failed && !postFightMs &&
        !city.checkpointMeshes[17].empty();
    const bool updateRepairDriveMarker = city.repairDriveMarker && !failed && !postFightMs &&
        !city.checkpointMeshes[16].empty();
    const bool updatePostBasketballMarker = city.postBasketballMarker && !failed && !postFightMs &&
        !city.checkpointMeshes[15].empty();
    const bool updateBasketballMarker = city.basketballMarker && !failed && !postFightMs &&
        !city.checkpointMeshes[14].empty();
    const bool updateCooperNextMarker = cooperNextDrive && city.hummerRouteMarker && !failed &&
        !city.checkpointMeshes[13].empty();
    const bool updatePostLcDriveMarker = city.hummerRouteMarker && city.postLcIntroFinished && !cooperNextDrive && !failed &&
        !city.checkpointMeshes[9].empty();
    const auto walkMarker = !failed && !postFightMs ? city.postLcWalkMarker : std::nullopt;
    const std::array updateMarkers{updateWalkMarker, updateRouteMarker, updateVehicleMarker,
                                   updateNextMissionMarker && footMarkerIndex == 3,
                                   updateHummerMarker && !city.weaponShopDrive && !city.returningToLc &&
                                       !city.postLcIntroFinished && !cooperNextDrive, updateShopMarker,
                                   updateNextMissionMarker && footMarkerIndex == 6,
                                   updateNextMissionMarker && footMarkerIndex == 7, updateLcMarker, updatePostLcDriveMarker,
                                   walkMarker && walkMarker->index == 0, walkMarker && walkMarker->index == 1,
                                   walkMarker && walkMarker->index == 2, updateCooperNextMarker, updateBasketballMarker, updatePostBasketballMarker, updateRepairDriveMarker, updateRepairShopMarker, updateDeliveryMarker,
                                   updateNextMissionMarker && footMarkerIndex == 19, updateElToroDestination, updateElToroDrive,
                                   updateVanDrive && vanMarkerIndex == 22, updateVanDrive && vanMarkerIndex == 23,
                                   updateVanDrive && vanMarkerIndex == 24, updateVanDrive && vanMarkerIndex == 25, updateScript19Drive, updateScript19Return, updateScript20Drive,
                                   updateNextMissionMarker && footMarkerIndex == 29,
                                   updateNextMissionMarker && footMarkerIndex == 30, updateScript33Drive, raceWaypoint != nullptr,
                                   showRaceUnlocks && !script36Completed, showRaceUnlocks,
                                   updateNextMissionMarker && footMarkerIndex == 35, showRaceUnlocks && script36Completed};
    const bool particlesVisible = std::any_of(city.vehicleEffects.begin(), city.vehicleEffects.end(),
        [](const CityVehicleEffect& effect) { return !effect.particles.empty(); });
    if (updateSpawns || !city.skins.empty() || updateVehicle || city.restoreVehicleGeometry || updateWalkMarker ||
        updateRouteMarker || updateVehicleMarker || updateNextMissionMarker || updateHummerMarker || updateShopMarker ||
        updateLcMarker || updatePostLcDriveMarker || updateCooperNextMarker || updateBasketballMarker || updatePostBasketballMarker || updateRepairDriveMarker || updateRepairShopMarker || updateDeliveryMarker || updateElToroDestination || updateElToroDrive || updateVanDrive || updateMissionCarDrive || updateScript19Return || walkMarker || cooperPose || race || showRaceUnlocks || showMinimap || particlesVisible || lights) {
        if (updateVehicle) {
            poseCityVehicle(city.opening.actors[*city.opening.vehicleActor], *vehicle, city.vehicleVertices,
                            city.wheels, city.vehicleMorphs, city.vertices.data() + city.vehicleFirstVertex, wheelOffsets, city.vehicleNodes);
            // OG-294: Vehicle::hideWheels 0x3090b0 (postExplosion) sets the four wheel nodes invisible; the
            // production car's wheels are its posed wheel vertex ranges, collapsed so they draw nothing.
            if (const auto* exploded = cityMissionCarExplosion(city); exploded && exploded->wheelsHidden)
                for (const auto& wheel : city.wheels) {
                    auto* first = city.vertices.data() + city.vehicleFirstVertex + wheel.firstVertex;
                    for (size_t i = 1; i < wheel.vertexCount; ++i) first[i].position = first[0].position;
                }
        }
        poseCityActors(city.opening, city.skins, city.playback, city.vertices.data(),
                       actorSceneMs, actorMissionMs, actorScene, &city.terrain);
        if (raceWaypoint) {
            const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
            poseCityCheckpoint(*route.script33RaceMarker, city.checkpointMeshes[32],
                               elapsedMs, city.vertices.data(), raceWaypoint);
        }
        if (updateWalkMarker)
            poseCityCheckpoint(*city.opening.checkpoint, city.checkpointMeshes[0],
                               elapsedMs - city.opening.durationMs, city.vertices.data());
        if (updateRouteMarker)
            poseCityCheckpoint(city.opening.payphone->destination, city.checkpointMeshes[1],
                               city.playback.timeAfterEntryMs, city.vertices.data());
        if (updateVehicleMarker)
            poseCityVehicleObjective(city.opening, vehicle, city.checkpointMeshes[2],
                                     *city.playback.timeAfterCheckpointMs -
                                         city.opening.checkpoint->nextTutorial.startMs,
                                     city.vertices.data());
        if (showRaceUnlocks) {
            const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
            const auto time = city.payphoneGameplayMs.value_or(0) - *city.nextMissionMarker;
            const auto& primary = script36Completed ? *route.script37Checkpoint : *route.script33UnlockedCheckpoints[0];
            poseCityCheckpoint(primary, city.checkpointMeshes[script36Completed ? 36 : 33], time, city.vertices.data());
            poseCityCheckpoint(*route.script33UnlockedCheckpoints[1], city.checkpointMeshes[34], time, city.vertices.data());
        }
        if (updateNextMissionMarker) {
            const auto& next = *city.opening.payphone->postFight.nextCheckpoint;
            const auto& destination = footMarkerIndex == 35 ? *next.script36TravelCheckpoint :
                footMarkerIndex == 30 ? *next.script33Checkpoint :
                footMarkerIndex == 29 ? *next.script32Checkpoint :
                footMarkerIndex == 19 ? *next.elToroCheckpoint :
                footMarkerIndex == 7 ? *next.weaponShopEntranceMarker :
                footMarkerIndex == 6 ? *next.weaponShopApproach : next.marker;
            poseCityCheckpoint(destination,
                               city.checkpointMeshes[footMarkerIndex],
                               city.payphoneGameplayMs.value_or(0) - *city.nextMissionMarker, city.vertices.data());
        }
        if (updateMarkers[4])
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->vehicleCheckpoint,
                               city.checkpointMeshes[4], city.payphoneGameplayMs.value_or(0) - *city.hummerRouteMarker,
                               city.vertices.data());
        if (updateShopMarker)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->weaponShopDriveCheckpoint,
                               city.checkpointMeshes[5], city.payphoneGameplayMs.value_or(0) - *city.hummerRouteMarker,
                               city.vertices.data());
        if (updateLcMarker)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->returnToLcCheckpoint,
                               city.checkpointMeshes[8], city.payphoneGameplayMs.value_or(0) - *city.hummerRouteMarker,
                               city.vertices.data());
        if (updatePostLcDriveMarker)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->postLcDriveCheckpoint,
                               city.checkpointMeshes[9], city.payphoneGameplayMs.value_or(0) - *city.hummerRouteMarker,
                               city.vertices.data());
        if (updateScript19Return) {
            const auto& target = *city.opening.payphone->postFight.nextCheckpoint->script19ReturnCheckpoint;
            poseCityCheckpoint(target, city.checkpointMeshes[27],
                city.payphoneGameplayMs.value_or(0) - *city.script19ReturnMarker, city.vertices.data());
        }
        if (updateMissionCarDrive) {
            const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
            const auto& target = *(updateScript33Drive ? route.script33DriveCheckpoint :
                updateScript20Drive ? route.script20DriveCheckpoint : route.script19DriveCheckpoint);
            poseCityCheckpoint(target, city.checkpointMeshes[missionCarMarker],
                city.payphoneGameplayMs.value_or(0) - *city.missionCarDriveMarker, city.vertices.data());
        }
        if (updateVanDrive) {
            const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
            const auto& target = vanDriveCheckpoint(route, city.vanDriveLeg);
            poseCityCheckpoint(target, city.checkpointMeshes[vanMarkerIndex],
                               city.payphoneGameplayMs.value_or(0) - *city.vanDriveMarker, city.vertices.data());
        }
        if (updateElToroDrive)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->elToroDriveCheckpoint,
                               city.checkpointMeshes[21], city.payphoneGameplayMs.value_or(0) - *city.elToroDriveMarker,
                               city.vertices.data());
        if (updateElToroDestination)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->elToroDestination,
                               city.checkpointMeshes[20], city.payphoneGameplayMs.value_or(0) - *city.elToroDestinationMarker,
                               city.vertices.data());
        if (updateDeliveryMarker)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->deliveryCheckpoint,
                               city.checkpointMeshes[18], city.payphoneGameplayMs.value_or(0) - *city.deliveryMarker,
                               city.vertices.data());
        if (updateRepairShopMarker)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->repairShopApproach,
                               city.checkpointMeshes[17], city.payphoneGameplayMs.value_or(0) - *city.repairShopMarker,
                               city.vertices.data());
        if (updateRepairDriveMarker)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->repairDriveCheckpoint,
                               city.checkpointMeshes[16], city.payphoneGameplayMs.value_or(0) - *city.repairDriveMarker,
                               city.vertices.data());
        if (updatePostBasketballMarker)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->postBasketballDestination,
                               city.checkpointMeshes[15], city.payphoneGameplayMs.value_or(0) - *city.postBasketballMarker,
                               city.vertices.data());
        if (updateBasketballMarker)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->basketballCheckpoint,
                               city.checkpointMeshes[14], city.payphoneGameplayMs.value_or(0) - *city.basketballMarker,
                               city.vertices.data());
        if (updateCooperNextMarker)
            poseCityCheckpoint(*city.opening.payphone->postFight.nextCheckpoint->cooperNextDriveCheckpoint,
                               city.checkpointMeshes[13], city.payphoneGameplayMs.value_or(0) - *city.hummerRouteMarker,
                               city.vertices.data());
        if (walkMarker) {
            const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
            poseCityCheckpoint(*route.postLcWalkCheckpoints[walkMarker->index],
                               city.checkpointMeshes[10 + walkMarker->index],
                               city.payphoneGameplayMs.value_or(0) - walkMarker->startMs, city.vertices.data());
        }
        // finishFrame waits for the graphics queue before this allocation is written again.
        void* mapped = nullptr;
        check(VK_CALL(vkMapMemory)(vk.device, city.geometryMemory, 0, city.indexOffset, 0, &mapped),
              "vkMapMemory (actor skinning)");
        // OG-144: the camera-facing billboard mesh nodes posed by CityStaticBatches::update (OG-378: at
        // the stored matrices its RetailCityScene's root walk left).
        if (staticFrame)
            for (const auto& [first, count] : staticFrame->posedVertices)
                std::memcpy(static_cast<char*>(mapped) + size_t(first) * sizeof(CityVertex),
                            city.vertices.data() + first, size_t(count) * sizeof(CityVertex));
        if (updateSpawns) {
            for (size_t slot = 0; slot < city.spawnPoses.size(); ++slot) {
                const auto& pose = city.spawnPoses[slot];
                if (!pose) continue;
                const auto& mesh = city.spawnMeshes[slot];
                auto* vertices = city.vertices.data() + mesh.firstVertex;
                auto rotation = pose->rotation;
                rotation[2] = pose->motion.yaw;
                poseCitySpawnMesh(mesh, pose->motion.position, rotation, pose->motion.clipTimeMs,
                                  vertices, pose->motion.walking);
                std::memcpy(static_cast<char*>(mapped) + mesh.firstVertex * sizeof(CityVertex),
                            vertices, mesh.source.size() * sizeof(CityVertex));
            }
        }
        // OG-160: getRenderData over the driver ETS_VIEW matrix (the CameraManager node's lookAt,
        // OnRegisterSceneNode 0x256fbd) and the node material's SMaterial+0x54 color.
        std::optional<std::array<float, 16>> particleView;
        for (const auto& effect : city.vehicleEffects) {
            if (effect.particles.empty()) continue;
            if (!particleView) {
                RetailVisibilityCamera retailCamera;
                retailCamera.position = cameraNode.position;
                retailCamera.target = cameraNode.target;
                retailCamera.up = cameraNode.up;
                retailCamera.fovRadians = cameraNode.fov;
                retailCamera.nearValue = cameraNode.nearValue;
                retailCamera.farValue = cameraNode.farValue;
                retailCamera.aspect = aspect;
                particleView = retailVisibilityFrustum(retailCamera).view;
            }
            auto* vertices = city.vertices.data() + effect.firstVertex;
            const auto written = poseCityParticles(*effect.simulation, *particleView,
                                                   effect.scene.materials.begin()->second.state.diffuse, vertices);
            if (written != effect.particles.size() * 6) throw std::runtime_error("Particle render data changed size.");
            std::memcpy(static_cast<char*>(mapped) + effect.firstVertex * sizeof(CityVertex), vertices,
                        written * sizeof(CityVertex));
        }
        for (const auto& range : city.skins) {
            const auto count = city.opening.actors[range.actor].skins[range.skin].vertices.size();
            const auto offset = range.firstVertex * sizeof(CityVertex);
            std::memcpy(static_cast<char*>(mapped) + offset, city.vertices.data() + range.firstVertex,
                        count * sizeof(CityVertex));
        }
        if (updateVehicle || city.restoreVehicleGeometry) {
            const auto offset = city.vehicleFirstVertex * sizeof(CityVertex);
            const auto* vertices = updateVehicle ? city.vertices.data() + city.vehicleFirstVertex : city.vehicleVertices.data();
            std::memcpy(static_cast<char*>(mapped) + offset, vertices, city.vehicleVertices.size() * sizeof(CityVertex));
            city.restoreVehicleGeometry = false;
        }
        if (cooperPose) {
            const auto& geometry = *city.cooperGeometry;
            const auto& actor = city.opening.actors[*city.cooperActor];
            auto* vertices = city.vertices.data() + geometry.vehicleFirstVertex;
            const auto offsets = cityVehicleWheelOffsets(actor, *cooperPose, geometry.wheels, city.terrain);
            poseCityVehicle(actor, *cooperPose, city.cooperVertices, geometry.wheels,
                            geometry.vehicleMorphs, vertices, offsets, geometry.nodes);
            std::memcpy(static_cast<char*>(mapped) + geometry.vehicleFirstVertex * sizeof(CityVertex),
                        vertices, city.cooperVertices.size() * sizeof(CityVertex));
        }
        if (race && city.raceRivalGeometry && city.raceRivalActor) {
            const auto& geometry = *city.raceRivalGeometry;
            const auto& actor = city.opening.actors[*city.raceRivalActor];
            auto* vertices = city.vertices.data() + geometry.vehicleFirstVertex;
            const auto offsets = cityVehicleWheelOffsets(actor, race->rival, geometry.wheels, city.terrain);
            poseCityVehicle(actor, race->rival, city.raceRivalVertices, geometry.wheels,
                            geometry.vehicleMorphs, vertices, offsets, geometry.nodes);
            std::memcpy(static_cast<char*>(mapped) + geometry.vehicleFirstVertex * sizeof(CityVertex),
                        vertices, city.raceRivalVertices.size() * sizeof(CityVertex));
        }
        for (size_t index = 0; index < city.checkpointMeshes.size(); ++index) {
            if (!updateMarkers[index]) continue;
            for (const auto& mesh : city.checkpointMeshes[index]) {
                const auto offset = mesh.firstVertex * sizeof(CityVertex);
                std::memcpy(static_cast<char*>(mapped) + offset, city.vertices.data() + mesh.firstVertex,
                            mesh.positions.size() * sizeof(CityVertex));
            }
        }
        if (lights) for (size_t i = 0; i < city.vehicleLights.size(); ++i) {
            const auto effectIndex = i / lights->size();
            if (!vehicle->lightEffects.at(effectIndex)) continue;
            const auto& mesh = city.vehicleLights[i];
            const auto& effects = city.opening.actors.at(*city.opening.vehicleActor).lights->effects;
            (void)effects;
            // OG-132: the effect's original __irrlicht_Diffuse_color alpha track (property 25)
            // sets material0's current-color alpha (applyValue 0x28dc6d). Its other three bytes
            // are the runtime word at *(SAnimation+0x20), a relocated pointer in car_light_0x,
            // so only the alpha byte is reproduced. These materials keep word0 bit0 set, so the
            // original setupArrays selects their primary stream: the animated current color
            // never reaches the primary color and the stream alpha is not modulated.
            const auto& track = city.vehicleLightTracks.at(effectIndex);
            const auto alpha = sampleRetailColorTrack(track, static_cast<int32_t>(vehicle->lightTimeMs), true, 0).color >> 24;
            for (size_t s = mesh.firstSurface; s < mesh.firstSurface + mesh.surfaceCount; ++s)
                if (auto& material = city.surfaces[s].material) material->setAlpha(alpha, 0);
            poseCityVehicleLight(mesh, lights->at(i % lights->size()), 1.f, city.vertices.data());
            std::memcpy(static_cast<char*>(mapped) + mesh.firstVertex * sizeof(CityVertex),
                        city.vertices.data() + mesh.firstVertex, mesh.source.size() * sizeof(CityVertex));
        }
        if (showMinimap) {
            const bool driving = vehicle && vehicle->occupied;
            const auto& position = driving ? vehicle->position : player->position;
            // MiniMap::update reads GetSpeed; the port's km/h vehicle speed, as before.
            const auto speedKmh = driving ? std::abs(vehicle->speed) * 0.036f : 0.f;
            using Target = CityRender::MinimapTarget;
            std::optional<Target> target;
            const std::array<float, 3>* targetPosition = nullptr;
            const auto vehiclePosition = city.trackOpeningVehicle ? vehicleObjective : std::nullopt;
            const auto nextPlacement = [&]() -> const CityCinematicPlacement* {
                if (!city.playback.nextMissionVehicleActive || city.playback.nextMissionVehicleAcquired) return nullptr;
                const auto& checkpoint = *city.opening.payphone->postFight.nextCheckpoint;
                const auto& placements = checkpoint.cinematic.placements;
                const auto found = std::find_if(placements.rbegin(), placements.rend(), [&](const auto& cue) {
                    return cue.actor == checkpoint.targetVehicle;
                });
                return found == placements.rend() || !found->visible ? nullptr : &*found;
            }();
            const CityFightOpponent* guard = nullptr;
            if (city.locoGuardScript && city.locoGuardMarked) {
                const auto& placement = *city.opening.payphone->postFight.nextCheckpoint->locoGuardPlacement;
                const auto found = city.playback.locoOpponents.find(placement.actor);
                if (found != city.playback.locoOpponents.end() && found->second.health > 0 && !found->second.disabled)
                    guard = &found->second;
            }
            if (raceWaypoint) {
                target = Target::missionCarDrive;
                targetPosition = raceWaypoint;
            } else if (city.locoCooperScript && cooperPose) {
                target = Target::fightActor;
                targetPosition = &cooperPose->position;
            } else if (guard) {
                target = Target::fightActor;
                targetPosition = &guard->pose.position;
            } else if (city.script19ReturnMarker) {
                target = Target::script19Return;
                targetPosition = &city.opening.payphone->postFight.nextCheckpoint->script19ReturnCheckpoint->position;
            } else if (city.missionCarDriveMarker) {
                target = Target::missionCarDrive;
                const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
                targetPosition = &(missionCarMarker == 31 ? route.script33DriveCheckpoint :
                    missionCarMarker == 28 ? route.script20DriveCheckpoint :
                                                          route.script19DriveCheckpoint)->position;
            } else if (city.vanDriveMarker) {
                target = Target::vanDrive;
                const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
                targetPosition = &vanDriveCheckpoint(route, city.vanDriveLeg).position;
            } else if (city.elToroDriveMarker) {
                target = Target::elToroDrive;
                targetPosition = &city.opening.payphone->postFight.nextCheckpoint->elToroDriveCheckpoint->position;
            } else if (city.elToroDestinationMarker) {
                target = Target::elToroDestination;
                targetPosition = &city.opening.payphone->postFight.nextCheckpoint->elToroDestination->position;
            } else if (city.deliveryMarker) {
                target = Target::delivery;
                targetPosition = &city.opening.payphone->postFight.nextCheckpoint->deliveryCheckpoint->position;
            } else if (city.repairShopMarker) {
                target = Target::repairShop;
                targetPosition = &city.opening.payphone->postFight.nextCheckpoint->repairShopApproach->position;
            } else if (city.repairDriveMarker) {
                target = Target::repairDrive;
                targetPosition = &city.opening.payphone->postFight.nextCheckpoint->repairDriveCheckpoint->position;
            } else if (city.postBasketballMarker) {
                target = Target::postBasketball;
                targetPosition = &city.opening.payphone->postFight.nextCheckpoint->postBasketballDestination->position;
            } else if (city.basketballMarker) {
                target = Target::basketball;
                targetPosition = &city.opening.payphone->postFight.nextCheckpoint->basketballCheckpoint->position;
            } else if (walkMarker) {
                target = Target::postLcWalk;
                targetPosition = &city.opening.payphone->postFight.nextCheckpoint
                    ->postLcWalkCheckpoints[walkMarker->index]->position;
            } else if (city.hummerRouteMarker) {
                target = Target::hummerRoute;
                const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
                targetPosition = &(cooperNextDrive ? route.cooperNextDriveCheckpoint :
                    city.postLcIntroFinished ? route.postLcDriveCheckpoint :
                    city.returningToLc ? route.returnToLcCheckpoint :
                    city.weaponShopDrive ? route.weaponShopDriveCheckpoint : route.vehicleCheckpoint)->position;
            } else if ((city.returningToLc || city.postLcIntroFinished || cooperNextDrive) && city.hummerRouteScript && vehicle) {
                target = Target::nextVehicle;
                targetPosition = &vehicle->position;
            } else if (showRaceUnlocks) {
                target = Target::nextMission;
                const auto& route = *city.opening.payphone->postFight.nextCheckpoint;
                const auto& primary = script36Completed ? *route.script37Checkpoint : *route.script33UnlockedCheckpoints[0];
                const auto& parallel = *route.script33UnlockedCheckpoints[1];
                const auto& position = vehicle && vehicle->occupied ? vehicle->position : player->position;
                const auto distance = [&](const CityCheckpoint& marker) {
                    return std::hypot(marker.position[0] - position[0], marker.position[1] - position[1]);
                };
                targetPosition = &(distance(primary) <= distance(parallel) ? primary : parallel).position;
            } else if (city.nextMissionMarker) {
                target = Target::nextMission;
                const auto& next = *city.opening.payphone->postFight.nextCheckpoint;
                targetPosition = &(footMarkerIndex == 35 ? *next.script36TravelCheckpoint :
                    footMarkerIndex == 30 ? *next.script33Checkpoint :
                    footMarkerIndex == 29 ? *next.script32Checkpoint :
                    footMarkerIndex == 19 ? *next.elToroCheckpoint :
                    footMarkerIndex == 7 ? *next.weaponShopEntranceMarker :
                    footMarkerIndex == 6 ? *next.weaponShopApproach : next.marker).position;
            } else if (city.payphoneLockMarker) {
                target = Target::fightActor;
                targetPosition = &city.payphoneLockMarker->position;
            } else if (vehicle && (city.postBasketballVehicleScript ||
                                  ((city.vanAcquisitionScript || city.vanReentryScript || city.vanPoliceEscapeScript ||
                                    city.missionCarDriveScript) &&
                                   !city.playback.nextMissionVehicleAcquired))) {
                target = Target::nextVehicle;
                targetPosition = &vehicle->position;
            } else if (nextPlacement) {
                target = Target::nextVehicle;
                targetPosition = &nextPlacement->position;
            } else if (city.playback.payphoneActive && !city.playback.payphoneReached && city.opening.payphone) {
                target = Target::payphone;
                targetPosition = &city.opening.payphone->destination.position;
            } else if (city.opening.checkpoint && elapsedMs >= city.opening.durationMs &&
                       !city.playback.timeAfterCheckpointMs) {
                target = Target::walkingCheckpoint;
                targetPosition = &city.opening.checkpoint->position;
            } else if (vehiclePosition) {
                target = Target::vehicle;
                targetPosition = &*vehiclePosition;
            }
            if (target != city.lastMinimapTarget) {
                city.lastMinimapTarget = target;
                city.minimapTargetStartMs = elapsedMs;
            }
            // OG-124: the marker positions come from the ported MiniMap::draw2d below; the route
            // target is tracked first, then the kill targets.
            std::vector<std::array<float, 3>> trackedPositions;
            if (targetPosition) {
                trackedPositions.push_back(*targetPosition);
                // AnimObject advances half a sprite tick per retail 60 Hz update.
                const auto routeStart = target == Target::script19Return ? city.script19ReturnMarker :
                    target == Target::missionCarDrive ? city.missionCarDriveMarker :
                    target == Target::vanDrive ? city.vanDriveMarker :
                    target == Target::elToroDrive ? city.elToroDriveMarker :
                    target == Target::elToroDestination ? city.elToroDestinationMarker :
                    target == Target::delivery ? city.deliveryMarker :
                    target == Target::repairShop ? city.repairShopMarker :
                    target == Target::repairDrive ? city.repairDriveMarker :
                    target == Target::postBasketball ? city.postBasketballMarker :
                    target == Target::basketball ? city.basketballMarker :
                    city.hummerRouteMarker ? city.hummerRouteMarker : city.nextMissionMarker;
                const auto markerMs = routeStart ? city.payphoneGameplayMs.value_or(0) - *routeStart
                    : nextPlacement ? city.payphoneGameplayMs.value_or(0) : elapsedMs - city.minimapTargetStartMs;
                minimapMarkerStep = retailMinimapAnimationStep(city.minimapCheckpointAnimation, markerMs * 0.03);
            }
            if (city.taggedFightScript || city.postBasketballEscapeScript || city.vanProtectionScript) {
                for (const auto& [name, opponent] : city.playback.locoOpponents) {
                    if (!opponent.taggedForKill || opponent.disabled || opponent.health <= 0) continue;
                    if (city.escapeMarks.count(name)) continue; // OG-293: its +4 bit 0x20 is the entry's
                    trackedPositions.push_back(opponent.pose.position);
                }
            }
            // OG-293: the opponents and Markers a WaitEscape program registered for MiniMap tracking
            // (ScriptManager::displayOnMinimap, +4 bit 0x20). The Cooper's driver is the fight target above.
            for (const auto& [name, marks] : city.escapeMarks) {
                if (!marks.minimap) continue;
                if (const auto found = city.playback.locoOpponents.find(name); found != city.playback.locoOpponents.end()) {
                    if (!found->second.disabled && found->second.health > 0) trackedPositions.push_back(found->second.pose.position);
                } else if (const auto* record = city.scriptObjects ? city.scriptObjects->find(name) : nullptr;
                           record && record->tag == 10) {
                    trackedPositions.push_back(record->position);
                }
            }
            // OG-306: the production mission car while MiniMap::registerForMapTracking 0x329679 lists it
            // (WaitKilled's ScriptManager::displayOnMinimap with its +44 icon set; cityMissionCarMarks).
            if (vehicle && city.missionCarMarks.tracked && city.opening.vehicleActor &&
                city.missionCarMarksVehicle == city.opening.actors.at(*city.opening.vehicleActor).name)
                trackedPositions.push_back(vehicle->position);
            // OG-124: the original MiniMap::update and draw2d. The followed object is the player or
            // the occupied vehicle at its speed; the camera is this frame's CameraManager pose. Its
            // front is not bound (TargetMarker's arrow keeps its unrotated overlay), so it is zero.
            auto& retailMinimap = *city.retailMinimap;
            retailMinimap.deregisterAllForMapTracking();
            for (size_t i = 0; i < trackedPositions.size(); ++i)
                retailMinimap.registerForMapTracking(i, city.minimapCheckpointIcon, true);
            RetailMinimapFollowed followed;
            followed.position = {position[0], position[1], position[2]};
            followed.speed = speedKmh;
            retailMinimap.update(&followed);
            RetailMinimapScene scene;
            scene.followed = &followed;
            scene.cameraLookAt = {cameraPose.target[0], cameraPose.target[1], cameraPose.target[2]};
            scene.cameraPosition = {cameraPose.eye[0], cameraPose.eye[1], cameraPose.eye[2]};
            scene.object = [&](uint64_t id) {
                RetailMinimapObject object;
                object.category = 1; // a checkpoint/NPC: neither the skipped 13 nor the Item 15
                const auto& p = trackedPositions.at(id);
                object.position = {p[0], p[1], p[2]};
                return object;
            };
            RetailHudDrawList commands;
            retailMinimap.draw2d(city.retailMap, city.retailTargetMarker, scene, commands);
            using Op = RetailHudCommand::Op;
            // Map::draw (4 commands), MINIMAP_BG, MINIMAP_NORTH, the markers, TargetMarker.
            if (commands.size() < 8 || commands[1].op != Op::setTextureTransform ||
                commands[2].op != Op::drawMapImage || commands[5].frame != retailMinimap.northFrame)
                throw std::runtime_error("Unexpected retail MiniMap draw list.");
            minimapNorth = {commands[5].x, commands[5].y};
            // Each marker is draw2d's _calculateXYOffset(position, clip, false, false) call, drawn
            // only at x > 0 and y > 0. A route target at the followed object itself (the occupied
            // vehicle) would take the original's zero-length return (the raw scaled world position);
            // that route is the port's, not a MiniMap registration, so it keeps the centred marker.
            const auto markerOffset = [&](const std::array<float, 3>& p) -> std::optional<std::array<float, 2>> {
                if (p[0] == position[0] && p[1] == position[1]) return std::array<float, 2>{0.f, 0.f};
                const auto xy = retailMinimap.calculateXYOffset(city.retailMap, scene, {p[0], p[1], p[2]},
                                                                city.retailMap.clip, false, false);
                if (xy[0] <= 0 || xy[1] <= 0) return std::nullopt;
                return std::array<float, 2>{xy[0] - city.minimapCenter[0], xy[1] - city.minimapCenter[1]};
            };
            if (targetPosition) minimapMarker = markerOffset(trackedPositions[0]);
            for (size_t i = targetPosition ? 1 : 0; i < trackedPositions.size(); ++i)
                if (const auto marker = markerOffset(trackedPositions[i])) killTargetMarkers.push_back(*marker);
            // draw2DImage(map, pixel, clip) under the texture matrix: each corner's source UV,
            // transformed as Irrlicht's texture matrix maps (u, v, 1).
            const auto& m = commands[1].transform;
            const auto& clip = commands[2].clip;
            const auto base = city.minimapVertices[1];
            for (size_t i = 0; i < 6; ++i) {
                constexpr std::array<float, 6> x{-1, 1, -1, -1, 1, 1}, y{-1, -1, 1, 1, -1, 1};
                const float u = float(x[i] < 0 ? clip[0] : clip[2]) / float(city.minimapWidth);
                const float v = float(y[i] < 0 ? clip[1] : clip[3]) / float(city.minimapHeight);
                city.vertices[base + i].uv = {m[0] * u + m[4] * v + m[8], m[1] * u + m[5] * v + m[9]};
            }
            if (!city.minimapReported) {
                city.minimapReported = true;
                const auto& uv = city.vertices[base].uv;
                std::cout << "Presented the original MiniMap through Vulkan: map source " << clip[0] << ',' << clip[1]
                          << ".." << clip[2] << ',' << clip[3] << ", scale " << city.retailMap.scale << ", rotation "
                          << city.retailMap.rotation << ", top-left UV " << uv[0] << ',' << uv[1] << ", north at "
                          << (*minimapNorth)[0] << ',' << (*minimapNorth)[1] << ", " << trackedPositions.size()
                          << " tracked.\n" << std::flush;
            }
            std::memcpy(static_cast<char*>(mapped) + base * sizeof(CityVertex), city.vertices.data() + base,
                        6 * sizeof(CityVertex));
        }
        VK_CALL(vkUnmapMemory)(vk.device, city.geometryMemory);
    }
    // OG-147: Mission::draw 0x33620d. States 1 and 3 draw the black screen rectangle with alpha
    // unknown8 * 255 / unknown12 (inverted while fading to black), state 2 the opaque rectangle and
    // the intro animation, state 5 sets text slot 10, and the other states draw the conditions.
    city.missionDraw = {};
    if (city.missionHost) {
        city.missionConditionSlots.beginDraw();
        city.mission.draw(*city.missionHost);
    }
    const float missionCover = city.missionDraw.rectangleAlpha ? *city.missionDraw.rectangleAlpha / 255.f : 0.f;
    const auto sceneBrightness = city.startup ? city.startup->brightness() :
        postFightMs ? cityTrackBrightness(missionScene->fades, *postFightMs) :
        city.postLcTailMs ? cityTrackBrightness(actorScene->fades, *city.postLcTailMs) :
        payphoneMs ? cityTrackBrightness(city.opening.payphone->cinematicFades, *payphoneMs) :
        cityOpeningBrightness(city.opening, elapsedMs);
    const auto brightness = sceneBrightness * (1.f - missionCover) *
        (city.nextMissionFadeMs ? 1.f - static_cast<float>(*city.nextMissionFadeMs /
            nextMissionFadeDuration(city)) : 1.f) *
        (city.returnToLcFadeMs ? 1.f - static_cast<float>(std::clamp(*city.returnToLcFadeMs /
            city.opening.payphone->postFight.nextCheckpoint->returnToLcFadeMs, 0., 1.)) : 1.f) *
        (city.hummerArrivalFadeMs ? 1.f - static_cast<float>(std::clamp(*city.hummerArrivalFadeMs /
            hummerArrivalFadeDuration(city), 0., 1.)) : 1.f) *
        (city.payphoneRevealMs
            ? static_cast<float>(*city.payphoneRevealMs / city.opening.payphone->gameplayFadeMs) : 1.f) *
        (city.script19FightFadeMs ? static_cast<float>(*city.script19FightFadeMs /
            city.opening.payphone->postFight.nextCheckpoint->script19SecondFightFadeMs) : 1.f);
    if (city.sky) {
        // OG-132: CustomSkyBoxSceneNode::render and the sun glow, posed from this frame's camera.
        updateCitySky(city, cameraPose);
        void* skyMapped = nullptr;
        const auto first = size_t(city.skyFirstVertex) * sizeof(CityVertex);
        const auto bytes = size_t(city.sunGlowFirstVertex + 4 - city.skyFirstVertex) * sizeof(CityVertex);
        check(VK_CALL(vkMapMemory)(vk.device, city.geometryMemory, first, bytes, 0, &skyMapped), "vkMapMemory (sky)");
        std::memcpy(skyMapped, city.vertices.data() + city.skyFirstVertex, bytes);
        VK_CALL(vkUnmapMemory)(vk.device, city.geometryMemory);
    }
    const auto index = beginFrame(vk);
    VkClearValue clear[2]{};
    clear[0].color = {{0.085f * brightness, 0.12f * brightness, 0.17f * brightness, 1.f}};
    clear[1].depthStencil = {1.f, 0};
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = city.renderPass;
    begin.framebuffer = city.frames.at(index);
    begin.renderArea = {{0, 0}, size};
    begin.clearValueCount = 2;
    begin.pClearValues = clear;
    if (city.probe.timestamps) {
        VK_CALL(vkCmdResetQueryPool)(vk.command, city.probe.timestamps, 0, 2);
        VK_CALL(vkCmdWriteTimestamp)(vk.command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, city.probe.timestamps, 0);
    }
    VK_CALL(vkCmdBeginRenderPass)(vk.command, &begin, VK_SUBPASS_CONTENTS_INLINE);
    VK_CALL(vkCmdBindPipeline)(vk.command, VK_PIPELINE_BIND_POINT_GRAPHICS, city.pipeline);
    const VkDeviceSize vertexOffset = 0;
    VK_CALL(vkCmdBindVertexBuffers)(vk.command, 0, 1, &city.geometry, &vertexOffset);
    VK_CALL(vkCmdBindIndexBuffer)(vk.command, city.geometry, city.indexOffset, VK_INDEX_TYPE_UINT32);
    auto boundPipeline = city.pipeline;
    bool batchIndicesBound = false;
    bool actorBuffersBound = false;
    VkDeviceSize actorIndexOffset = 0;
    struct SurfaceDraw {
        const CitySurface* surface;
        CityFragmentConstants fragment;
        VkPipeline pipeline;
        bool indexed;
        // OG-138 batch draw: u16 indices at batchIndexBuffer[firstIndex], relative to vertexOffset.
        bool batch = false;
        uint32_t firstIndex = 0, indexCount = 0;
        int32_t vertexOffset = 0;
        // OG-172: a RetailActorScene surface; its vertices and u32 indices are in city.actorBuffer.
        bool actor = false;
    };
    std::vector<SurfaceDraw> transparentSurfaces;
    const auto emitSurface = [&](const SurfaceDraw& draw) {
        if (draw.pipeline != boundPipeline) {
            VK_CALL(vkCmdBindPipeline)(vk.command, VK_PIPELINE_BIND_POINT_GRAPHICS, draw.pipeline);
            boundPipeline = draw.pipeline;
        }
        const auto key = cityTextureBinding(*draw.surface);
        const auto binding = city.materialBindings.find(key);
        const auto descriptor = binding == city.materialBindings.end()
            ? city.textures.at(draw.surface->texture).descriptor : binding->second.descriptor;
        auto fragment = draw.fragment;
        vk.materialStages.bind(draw.surface->materialMode);
        fragment.stageState = (fragment.stageState & cityMaterialStageBits) |
            (city.textures.at(draw.surface->texture).baseFormat == TextureBaseFormat::rgb ? 1u : 0u) |
            (!std::get<1>(key).empty() && city.textures.at(std::get<1>(key)).enabled ? 2u : 0u) |
            (vk.materialStages.alpha == CityStageOneAlpha::previousSquared ? 4u : 0u) |
            (city.textures.at(draw.surface->texture).enabled ? 8u : 0u);
        VK_CALL(vkCmdBindDescriptorSets)(vk.command, VK_PIPELINE_BIND_POINT_GRAPHICS, city.layout,
                                         0, 1, &descriptor, 0, nullptr);
        VK_CALL(vkCmdPushConstants)(vk.command, city.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                    sizeof camera, sizeof fragment, &fragment);
        if (draw.actor != actorBuffersBound) {
            const VkDeviceSize origin = 0;
            VK_CALL(vkCmdBindVertexBuffers)(vk.command, 0, 1, draw.actor ? &city.actorBuffer : &city.geometry, &origin);
            if (draw.actor)
                VK_CALL(vkCmdBindIndexBuffer)(vk.command, city.actorBuffer, actorIndexOffset, VK_INDEX_TYPE_UINT32);
            actorBuffersBound = draw.actor;
            if (!draw.actor) batchIndicesBound = !draw.batch; // The actor indices were bound: rebind below.
        }
        if (!draw.actor && draw.batch != batchIndicesBound) {
            if (draw.batch) VK_CALL(vkCmdBindIndexBuffer)(vk.command, city.batchIndexBuffer, 0, VK_INDEX_TYPE_UINT16);
            else VK_CALL(vkCmdBindIndexBuffer)(vk.command, city.geometry, city.indexOffset, VK_INDEX_TYPE_UINT32);
            batchIndicesBound = draw.batch;
        }
        if (draw.batch)
            VK_CALL(vkCmdDrawIndexed)(vk.command, draw.indexCount, 1, draw.firstIndex, draw.vertexOffset, 0);
        else if (draw.indexed)
            VK_CALL(vkCmdDrawIndexed)(vk.command, draw.surface->indexCount, 1, draw.surface->firstIndex, 0, 0);
        else VK_CALL(vkCmdDraw)(vk.command, draw.surface->indexCount, 1, draw.surface->firstIndex, 0);
    };
    const auto queueSurface = [&](const CitySurface& surface, const CityFragmentConstants& fragment,
                                  bool cull = false, bool indexed = true, bool actor = false,
                                  std::optional<bool> transparentList = std::nullopt) {
        const auto mode = static_cast<size_t>(surface.materialMode);
        const auto pipeline = city.materialPipelines.at(mode).at(cull ? 1 : 0);
        if (!pipeline) throw std::runtime_error("Missing native pipeline for original material mode " + std::to_string(mode));
        SurfaceDraw draw{&surface, fragment, pipeline, indexed};
        draw.actor = actor;
        // OG-234: a RetailActorScene registration names its drawAll list (the mesh node's +0x174
        // pass cache, retail_actor_scene_draw.h); other producers split by the material type.
        if (transparentList.value_or(cityMaterialTransparent(surface.materialMode))) transparentSurfaces.push_back(draw);
        else emitSurface(draw);
    };
    // OG-144: CCustomSceneManager::drawAll keeps the transparent list in registration order
    // unless sWindowWidth (the surface width) is above 800; then it runs the original
    // heapsort<STransparentNodeEntry> (retail_batch_grid.h, BATCH_GRID.md). OG-343: the gate and the
    // sort are RetailSceneManager's (retailDrawAllSortGate / retailSortTransparentList,
    // retail_scene_manager.h, SCENE_MANAGER.md); the list is refilled each frame, so its is_sorted
    // (cleared by every push_back) is clear here.
    const auto flushTransparent = [&] {
        bool transparentSorted = false;
        retailDrawAllSortGate(static_cast<int32_t>(size.width), transparentSorted, transparentSurfaces.size(), [&] {
            std::vector<RetailBatchMaterial> materials(transparentSurfaces.size());
            retailSortTransparentList(transparentSurfaces, [&](const SurfaceDraw& draw, size_t k) {
                const auto& surface = *draw.surface;
                if (!surface.node) throw std::runtime_error("Missing transparent scene-node sorting metadata.");
                materials[k] = cityTransparentSortMaterial(surface, city.textures);
                return RetailTransparentEntry{0, retailTransparentDistance(surface.node->origin, cameraEye, surface.node->cameraOffset),
                                              surface.node->renderingLayer, &materials[k]};
            });
        });
        for (const auto& draw : transparentSurfaces) emitSurface(draw);
        transparentSurfaces.clear();
    };
    std::array<std::array<float, 4>, 2> reflectionView{};
    for (size_t row = 0; row < 2; ++row) {
        const auto length = std::hypot(camera[row][0], camera[row][1], camera[row][2]);
        for (size_t axis = 0; axis < 3; ++axis)
            reflectionView[row][axis] = (row ? -1.f : 1.f) * camera[row][axis] / length;
    }
    VK_CALL(vkCmdPushConstants)(vk.command, city.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                96, sizeof reflectionView, reflectionView.data());
    VK_CALL(vkCmdPushConstants)(vk.command, city.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof camera,
                                camera.data());
    if (city.sky) {
        // OG-132: the sky-box pass (registerNodeForRendering pass 2) precedes the solid list.
        // Custom renderer GL_DECAL over the S3DVertex colors (city.frag mode 28).
        const auto& texture = city.textures.at(city.skySurface.texture);
        auto fragment = cityFragment(city.skySurface, brightness);
        fragment.materialMode = retailSkyBoxMaterialType;
        fragment.stageState = (fragment.stageState & cityMaterialStageBits) | (texture.baseFormat == TextureBaseFormat::rgb ? 1u : 0u) |
                              (texture.enabled ? 8u : 0u);
        VK_CALL(vkCmdBindPipeline)(vk.command, VK_PIPELINE_BIND_POINT_GRAPHICS, city.skyPipeline);
        boundPipeline = city.skyPipeline;
        VK_CALL(vkCmdBindDescriptorSets)(vk.command, VK_PIPELINE_BIND_POINT_GRAPHICS, city.layout, 0, 1,
                                         &texture.descriptor, 0, nullptr);
        VK_CALL(vkCmdPushConstants)(vk.command, city.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                    sizeof camera, sizeof fragment, &fragment);
        VK_CALL(vkCmdDrawIndexed)(vk.command, city.skySurface.indexCount, 1, city.skySurface.firstIndex, 0, 0);
    }
    // OG-138: the static city from the batch grid registrations, in original order. The grid
    // node is registered before the game objects (compileBatch adds it to the scene root at
    // load step 4). The opaque group (solid list, NULL material) submits its batches in
    // ascending order; each transparent registration joins the transparent list with the
    // batch material and the grid node position, sorted with the other transparent nodes.
    if (staticFrame) {
        const auto& batches = city.staticBatches->batches();
        for (const auto& registration : staticFrame->batches->registrations) {
            for (const auto& draw : registration.draws) {
                const auto& batch = batches.at(draw.batch);
                const auto count = static_cast<uint32_t>(draw.indices.size());
                if (count > batch.indexCapacity) throw std::runtime_error("Batch draw exceeds its retained indices.");
                if (!count) continue;
                std::memcpy(city.batchIndices + batch.indexRegion, draw.indices.data(), count * sizeof(uint16_t));
                const auto& surface = city.surfaces.at(batch.surface);
                const auto mode = static_cast<size_t>(surface.materialMode);
                const auto pipeline = city.materialPipelines.at(mode).at(0);
                if (!pipeline) throw std::runtime_error("Missing native pipeline for original material mode " + std::to_string(mode));
                SurfaceDraw entry{&surface, cityFragment(surface, brightness), pipeline, true};
                entry.batch = true;
                entry.firstIndex = batch.indexRegion;
                entry.indexCount = count;
                entry.vertexOffset = static_cast<int32_t>(batch.firstVertex);
                if (registration.opaqueGroup) emitSurface(entry);
                else transparentSurfaces.push_back(entry);
            }
        }
        // OG-144: the billboard mesh nodes the visibility pass returned register after the
        // grid node (CCustomSceneManager::OnRegisterSceneNode renderable order).
        for (const auto& draw : staticFrame->billboardDraws)
            queueSurface(city.surfaces.at(draw.surface), cityFragment(city.surfaces.at(draw.surface), brightness));
    }
    bool drewVehicleMarker = false;
    const auto frustum = cityFrustum(camera);
    const auto outsideCamera = [&](const CityVehiclePose& car) {
        const auto& p = car.position;
        return !cityBoundsVisible({{p[0] - 350, p[1] - 350, p[2] - 50},
                                   {p[0] + 350, p[1] + 350, p[2] + 250}}, frustum);
    };
    if (city.cooperRemovalPending && cooperPose && outsideCamera(*cooperPose)) {
        cooperPose.reset();
        city.locoCooper.reset();
        city.cooperRemovalPending = false;
    }
    if (city.playback.payphoneDisablePending && city.playback.payphonePursuer && city.playback.payphoneAttack) {
        const auto& position = city.playback.payphonePursuer->position;
        const auto actor = std::find_if(city.opening.actors.begin(), city.opening.actors.end(), [&](const auto& entry) {
            return entry.payphoneOnly && entry.name == city.playback.payphoneAttack->attacker;
        });
        // Keep the fall visible, then use a conservative bound for the stationary body.
        if (actor != city.opening.actors.end() && actor->defeatAnimation &&
            city.playback.payphoneDefeatMs >= actor->defeatAnimation->first.durationMs &&
            !cityBoundsVisible({{position[0] - 150, position[1] - 150, position[2] - 25},
                                {position[0] + 150, position[1] + 150, position[2] + 200}}, frustum)) {
            city.playback.payphoneDisablePending = false;
            city.playback.payphoneOpponentDisabled = true;
        }
    }
    for (auto& [name, opponent] : city.playback.locoOpponents) {
        if (!opponent.disablePending) continue;
        const auto& position = opponent.pose.position;
        if (!cityBoundsVisible({{position[0] - 150, position[1] - 150, position[2] - 25},
                                {position[0] + 150, position[1] + 150, position[2] + 200}}, frustum)) {
            opponent.disabled = true;
            opponent.disablePending = false;
        }
    }
    const auto spawnSurfaceStart = city.spawnMeshes.empty() ? city.surfaces.size()
        : city.spawnMeshes.front().firstSurface;
    auto regularSurfaceCount = city.vehicleLights.empty() ? spawnSurfaceStart
        : city.vehicleLights.front().firstSurface;
    if (city.staticBatches) regularSurfaceCount = std::min(regularSurfaceCount, city.staticBatches->firstSurface());
    // OG-147: the enabled markers in checkpointMeshes order (each mesh's draw condition), and one
    // Checkpoint::Update 0x2f76f1 per enabled marker: shown within 100 m of the camera, hidden
    // beyond. A marker that is not enabled is not in the GameObjectManager lists and starts hidden.
    const std::array<std::optional<size_t>, 37> markerFirstSurfaces{
        city.checkpointFirstSurface, city.payphoneFirstSurface, city.vehicleObjectiveFirstSurface,
        city.nextMissionFirstSurface, city.hummerRouteFirstSurface, city.weaponShopDriveFirstSurface,
        city.weaponShopApproachFirstSurface, city.weaponShopEntranceFirstSurface, city.returnToLcFirstSurface,
        city.postLcDriveFirstSurface, city.postLcWalkFirstSurfaces[0], city.postLcWalkFirstSurfaces[1],
        city.postLcWalkFirstSurfaces[2], city.cooperNextDriveFirstSurface, city.basketballFirstSurface,
        city.postBasketballFirstSurface, city.repairDriveFirstSurface, city.repairShopFirstSurface,
        city.deliveryFirstSurface, city.elToroFirstSurface, city.elToroDestinationFirstSurface,
        city.elToroDriveFirstSurface, city.vanDriveFirstSurface, city.vanSecondDriveFirstSurface,
        city.vanThirdDriveFirstSurface, city.vanFourthDriveFirstSurface, city.script19DriveFirstSurface,
        city.script19ReturnFirstSurface, city.script20DriveFirstSurface, city.script32FirstSurface,
        city.script33FirstSurface, city.script33DriveFirstSurface, city.script33RaceFirstSurface,
        city.script33UnlockedFirstSurfaces[0], city.script33UnlockedFirstSurfaces[1],
        city.script36TravelFirstSurface, city.script37FirstSurface};
    const std::array<bool, 37> markerOn{
        !city.playback.timeAfterCheckpointMs,
        city.playback.payphoneActive && !city.playback.payphoneReached,
        updateVehicleMarker,
        footMarkerIndex == 3 && city.nextMissionMarker,
        !city.weaponShopDrive && !city.returningToLc && !city.postLcIntroFinished && !cooperNextDrive && city.hummerRouteMarker,
        city.weaponShopDrive && !city.returningToLc && !city.postLcIntroFinished && city.hummerRouteMarker,
        city.weaponShopApproach && !city.weaponShopUnlocked && city.nextMissionMarker,
        city.weaponShopUnlocked && (city.nextMissionMarker || postLc),
        city.returningToLc && city.hummerRouteMarker,
        city.postLcIntroFinished && !cooperNextDrive && city.hummerRouteMarker,
        walkMarker && walkMarker->index == 0, walkMarker && walkMarker->index == 1,
        walkMarker && walkMarker->index == 2,
        updateCooperNextMarker,
        city.basketballMarker.has_value() && !postFightMs,
        updatePostBasketballMarker, updateRepairDriveMarker, updateRepairShopMarker, updateDeliveryMarker,
        footMarkerIndex == 19 && updateNextMissionMarker,
        updateElToroDestination, updateElToroDrive,
        updateVanDrive && vanMarkerIndex == 22, updateVanDrive && vanMarkerIndex == 23,
        updateVanDrive && vanMarkerIndex == 24, updateVanDrive && vanMarkerIndex == 25,
        updateScript19Drive, updateScript19Return, updateScript20Drive,
        footMarkerIndex == 29 && updateNextMissionMarker, footMarkerIndex == 30 && updateNextMissionMarker,
        updateScript33Drive, raceWaypoint != nullptr,
        showRaceUnlocks && !script36Completed, showRaceUnlocks,
        city.script36Travel && updateNextMissionMarker, showRaceUnlocks && script36Completed};
    for (size_t index = 0; index < markerOn.size(); ++index) {
        auto& checkpoint = city.checkpointMarkers[index];
        const auto position = markerOn[index] && markerFirstSurfaces[index]
            ? cityMarkerPosition(city, index, vehicleObjective, raceWaypoint) : std::nullopt;
        if (!position) {
            checkpoint = {};
            continue;
        }
        CityCheckpointHost host(checkpoint, *position, cameraPose.eye);
        checkpoint.update(host, static_cast<int32_t>(spawnElapsedMs));
    }
    for (size_t i = city.districtSurfaceCount; i < regularSurfaceCount; ++i) {
        const auto& surface = city.surfaces[i];
        const bool cooperSurface = city.cooperActor && surface.payphoneActor == city.cooperActor &&
            city.opening.vehicleActor != city.cooperActor;
        const bool rivalSurface = race && city.raceRivalActor && surface.payphoneActor == city.raceRivalActor;
        const bool visible = rivalSurface ? !surface.vehicleInterior :
            cooperSurface ? cooperPose.has_value() && !surface.vehicleInterior :
            citySurfaceVisible(surface, city.opening, city.playback, actorSceneMs, actorMissionMs, actorScene);
        if (!visible || (surface.bounds && !cityBoundsVisible(*surface.bounds, frustum))) continue;
        std::optional<bool> marker;
        const auto markerIndex = cityMarkerIndex(markerFirstSurfaces, i);
        if (markerIndex) marker = markerOn[*markerIndex];
        const bool vehicleMarker = markerIndex == size_t(2);
        const bool arrowMarker = markerIndex == size_t(0) || markerIndex == size_t(6);
        // OG-147: a marker draws while its Checkpoint is shown (LevelObject +4 bit 2, Checkpoint::Update).
        if (marker && (failed || !*marker || !(city.checkpointMarkers[*markerIndex].flags & 2u))) continue;
        auto fragment = cityFragment(surface, brightness);
        if (surface.vehicle && surface.payphoneActor.has_value() == city.playback.nextMissionVehicleActive &&
            vehicle && vehicle->exploded) {
            // Vehicle::explode disables flag2, then assigns literal RGBA25,25,35,255.
            // This remains the existing preview's surface selection, not a recursive actor material host.
            if (!surface.material) throw std::runtime_error("Missing resolved wreck material state.");
            auto wreck = *surface.material;
            wreck.setFlag(2, false);
            wreck.setColor(0xff231919, 0);
            fragment = cityFragment(surface, brightness, &wreck);
        }
        if (arrowMarker) fragment.tintAndCutoff[3] = -1;
        queueSurface(surface, fragment, citySurfaceCullBackfaces(surface, city.playback));
        drewVehicleMarker |= vehicleMarker && surface.indexCount != 0;
    }
    // OG-172: RetailActorScene actors, each in its drawAll order (retail_actor_scene_draw.h),
    // through the same queueSurface/emitSurface/flushTransparent as the city path's actor
    // surfaces. Back-face culling is not applied: GS3DStuff::SetCulling state is not modelled by
    // RetailActorScene (WORLD_LOAD.md step 9); the city path culls only its vehicle exteriors.
    city.actorFrame = {};
    for (const auto& actor : city.retailActors) {
        if (!actor.scene || !actor.registry) throw std::logic_error("Unbound RetailActorScene draw.");
        auto list = retailActorSceneDrawList(*actor.scene, actor.deformation.get(), *actor.registry);
        auto& frame = city.actorFrame;
        const auto vertexBase = static_cast<uint32_t>(frame.vertices.size());
        const auto indexBase = static_cast<uint32_t>(frame.indices.size());
        frame.vertices.insert(frame.vertices.end(), list.vertices.begin(), list.vertices.end());
        for (const auto index : list.indices) frame.indices.push_back(vertexBase + index);
        for (auto& surface : list.surfaces) {
            surface.firstIndex += indexBase;
            frame.surfaces.push_back(std::move(surface));
        }
        for (auto registration : list.registrations) {
            registration.vertexBase += vertexBase;
            frame.registrations.push_back(registration);
        }
    }
    if (!city.actorFrame.surfaces.empty()) {
        const auto& frame = city.actorFrame;
        const VkDeviceSize vertexBytes = frame.vertices.size() * sizeof(CityVertex);
        const VkDeviceSize bytes = vertexBytes + frame.indices.size() * sizeof(uint32_t);
        if (bytes > city.actorCapacity) {
            // Earlier frames' submissions read the previous allocation.
            VK_CALL(vkDeviceWaitIdle)(vk.device);
            if (city.actorBuffer) VK_CALL(vkDestroyBuffer)(vk.device, city.actorBuffer, nullptr);
            if (city.actorMemory) VK_CALL(vkFreeMemory)(vk.device, city.actorMemory, nullptr);
            city.actorBuffer = VK_NULL_HANDLE;
            city.actorMemory = VK_NULL_HANDLE;
            city.actorCapacity = 0;
            VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            info.size = bytes;
            info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
            check(VK_CALL(vkCreateBuffer)(vk.device, &info, nullptr, &city.actorBuffer), "vkCreateBuffer (actor scenes)");
            VkMemoryRequirements memory{};
            VK_CALL(vkGetBufferMemoryRequirements)(vk.device, city.actorBuffer, &memory);
            city.actorMemory = allocate(vk, memory, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            check(VK_CALL(vkBindBufferMemory)(vk.device, city.actorBuffer, city.actorMemory, 0),
                  "vkBindBufferMemory (actor scenes)");
            city.actorCapacity = bytes;
        }
        // finishFrame waits for the graphics queue before this allocation is written again.
        void* mapped = nullptr;
        check(VK_CALL(vkMapMemory)(vk.device, city.actorMemory, 0, bytes, 0, &mapped), "vkMapMemory (actor scenes)");
        std::memcpy(mapped, frame.vertices.data(), static_cast<size_t>(vertexBytes));
        std::memcpy(static_cast<char*>(mapped) + vertexBytes, frame.indices.data(), frame.indices.size() * sizeof(uint32_t));
        VK_CALL(vkUnmapMemory)(vk.device, city.actorMemory);
        actorIndexOffset = vertexBytes;
        for (size_t k = 0; k < frame.surfaces.size(); ++k) {
            const auto& surface = frame.surfaces[k];
            queueSurface(surface, cityFragment(surface, brightness), false, true, true,
                         frame.registrations.at(k).transparentList);
        }
    }
    if (!city.spawnPoses.empty() && city.payphoneGameplayMs && !failed) {
        const bool ambient = !postFightMs && !payphoneMs;
        for (size_t slot = 0; slot < city.spawnPoses.size(); ++slot) {
            // OG-332: the SpawnPoint car the player drives is the CityPlayback car, drawn in the mission scenes too.
            if (!city.spawnPoses[slot] || !(ambient || citySpawnSlotIsPlaybackCar(city, slot))) continue;
            const auto& mesh = city.spawnMeshes[slot];
            for (size_t index = mesh.firstSurface; index < mesh.firstSurface + mesh.surfaceCount; ++index) {
                const auto& surface = city.surfaces[index];
                queueSurface(surface, cityFragment(surface, brightness));
            }
        }
    }
    if (lightDraws) *lightDraws = 0;
    if (lights) {
        for (size_t i = 0; i < city.vehicleLights.size(); ++i) {
            if (!vehicle->lightEffects.at(i / lights->size())) continue;
            const auto& mesh = city.vehicleLights[i];
            for (size_t s = mesh.firstSurface; s < mesh.firstSurface + mesh.surfaceCount; ++s) {
                const auto& surface = city.surfaces[s];
                if (!surface.indexCount) continue;
                auto fragment = cityFragment(surface, brightness);
                fragment.tintAndCutoff[3] = -2;
                queueSurface(surface, fragment);
                if (lightDraws) ++*lightDraws;
            }
        }
    }
    for (auto& effect : city.vehicleEffects) {
        const auto count = static_cast<uint32_t>(effect.particles.size());
        if (!count) continue;
        effect.surface.indexCount = count * 6;
        // OG-238: GL_FOG from the scene material's flag 16 (setBasicRenderStates 0x2c6661).
        auto fragment = cityFragment(effect.surface, brightness);
        if (retailMaterialFogEnabled(effect.scene.materials.begin()->second.state)) fragment.stageState |= cityFogStageBit;
        queueSurface(effect.surface, fragment, false, false);
    }
    // OG-132: the step-8 sun glow (camera child, visible, layer -1), additive without depth test.
    if (city.sunGlow) transparentSurfaces.push_back({&city.sunGlowSurface, cityFragment(city.sunGlowSurface, brightness),
                                                     city.sunGlowPipeline, true});
    flushTransparent();
    if (actorBuffersBound) {
        // OG-172: the overlays below draw from the city geometry buffer.
        const VkDeviceSize origin = 0;
        VK_CALL(vkCmdBindVertexBuffers)(vk.command, 0, 1, &city.geometry, &origin);
        VK_CALL(vkCmdBindIndexBuffer)(vk.command, city.geometry, city.indexOffset, VK_INDEX_TYPE_UINT32);
        actorBuffersBound = false;
        batchIndicesBound = false;
    }
    const auto* dialogueLine = captions.dialogue;
    const auto overlay = [&](VkDescriptorSet descriptor, const CityCameraMatrix& screen,
                             uint32_t firstVertex, uint32_t vertexCount, VkPipeline pipeline = VK_NULL_HANDLE,
                             float shade = -1, float clipLeft = 0) {
        const CityFragmentConstants fragment{{clipLeft, 1, 1, clipLeft > 0 ? -3.f : -1.f},
                                             shade < 0 ? brightness : shade};
        VK_CALL(vkCmdBindPipeline)(vk.command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline ? pipeline : city.captionPipeline);
        VK_CALL(vkCmdBindDescriptorSets)(vk.command, VK_PIPELINE_BIND_POINT_GRAPHICS, city.layout, 0, 1,
                                         &descriptor, 0, nullptr);
        VK_CALL(vkCmdPushConstants)(vk.command, city.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof screen,
                                    screen.data());
        VK_CALL(vkCmdPushConstants)(vk.command, city.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, sizeof screen,
                                    sizeof fragment, &fragment);
        VK_CALL(vkCmdDraw)(vk.command, vertexCount, 1, firstVertex, 0);
    };
    constexpr CityCameraMatrix screen{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    if (city.payphoneGameplayMs && !city.payphoneRevealMs && !postFightMs && !failed && !city.weaponShopOpen) {
        const auto drawStatusGauge = [&](RetailStatusGauge id, int32_t value, int32_t maximum, bool hideFill) {
            const auto& gauge = city.statusGauges[id];
            if (!gauge.fillWidth) return;
            const float clip = static_cast<float>(retailGaugeFillLeft(gauge.fillWidth, value, maximum)) /
                               gauge.fillWidth;
            for (size_t i = 0; i < gauge.layers.size(); ++i) {
                if (i == 1 && (hideFill || !value)) continue;
                overlay(gauge.layers[i].descriptor, screen, gauge.vertices[i], 6, VK_NULL_HANDLE, 1,
                        i == 1 ? clip : 0);
            }
        };
        drawStatusGauge(lifeGauge, city.playback.playerHealth, CityPlayback::playerMaxHealth, city.healthBlink.hideFill);
        if (city.playback.playerArmor > 0 && !(vehicle && vehicle->occupied))
            drawStatusGauge(armorGauge, city.playback.playerArmor, CityPlayback::playerMaxArmor, false);
        // OG-162: WantedMeter::draw2d 0x32c7fd over WantedLevelManager +8: one PaintFrame per star
        // AnimObject, each a STAR_0n frame (its wantedStars texture) or the empty blink frame.
        if (city.wantedMeter) {
            RetailHudDrawList stars;
            city.wantedMeter->draw2d(*city.hudSprite, city.wanted.level(), stars);
            for (const auto& command : stars) {
                if (command.op != RetailHudCommand::Op::paintFrame || command.x || command.y || command.flags)
                    throw std::logic_error("WantedMeter issued an unexpected HUD command.");
                if (command.frame == city.wantedEmptyFrame) continue;
                const auto star = std::find(city.wantedStarFrames.begin(), city.wantedStarFrames.end(), command.frame);
                if (star == city.wantedStarFrames.end())
                    throw std::logic_error("WantedMeter painted a frame outside STAR_01..05.");
                const auto i = static_cast<size_t>(star - city.wantedStarFrames.begin());
                if (city.wantedStars[i].descriptor)
                    overlay(city.wantedStars[i].descriptor, screen, city.wantedStarVertices[i], 6);
            }
        }
        // OG-264: CHudManager +152 SpyGauge::draw2d 0x32b961 (PlayerTest::GetPlayer() is the playback
        // player): HudElement::draw2d's frame, the fill background, the overlay and the cursor frame 142
        // at x = fillRight, each a full-screen PaintFrame layer translated by its command's x.
        if (city.hud) {
            RetailHudDrawList gauge;
            city.hud->spyGauge.draw2d(city.playback.player.has_value(), gauge);
            for (const auto& command : gauge) {
                const auto found = std::find_if(city.spyGaugeFrames.begin(), city.spyGaugeFrames.end(),
                                                [&](const auto& frame) { return frame.frame == command.frame; });
                if (found == city.spyGaugeFrames.end() || command.op != RetailHudCommand::Op::paintFrame ||
                    command.y || command.flags || command.tinted || command.transformed ||
                    command.clip != std::array<int32_t, 4>{0, 0, -1, -1})
                    throw std::logic_error("SpyGauge issued an unexpected HUD command.");
                auto at = screen;
                at[0][3] = static_cast<float>(command.x) / 240.f;
                overlay(found->texture.descriptor, at, city.hudMessageVertex, 6);
            }
        }
    }
    if (showMinimap) {
        for (const size_t i : {1u, 0u})
            overlay(city.minimapTextures[i].descriptor, screen, city.minimapVertices[i], 6);
        // OG-124: MiniMap::draw2d paints MINIMAP_NORTH after MINIMAP_BG, before the markers.
        if (minimapNorth) {
            auto northTransform = screen;
            northTransform[0][3] = (*minimapNorth)[0] / 240.f;
            northTransform[1][3] = (*minimapNorth)[1] / 160.f;
            overlay(city.minimapTextures[3].descriptor, northTransform, city.minimapVertices[3], 6);
        }
        const auto drawMarker = [&](const std::array<float, 2>& position, size_t step) {
            auto markerTransform = screen;
            markerTransform[0][3] = position[0] / 240;
            markerTransform[1][3] = position[1] / 160;
            overlay(city.minimapCheckpointTextures[step].descriptor, markerTransform,
                    city.minimapCheckpointVertices[step], 6);
        };
        if (minimapMarker) drawMarker(*minimapMarker, minimapMarkerStep);
        if (!killTargetMarkers.empty()) {
            const auto step = retailMinimapAnimationStep(city.minimapCheckpointAnimation, city.payphoneGameplayMs.value_or(elapsedMs) * 0.03);
            for (const auto& marker : killTargetMarkers) drawMarker(marker, step);
        }
        overlay(city.minimapTextures[2].descriptor, screen, city.minimapVertices[2], 6);
    }
    const auto currentMission = city.mission.fields().currentMissionId;
    const auto currentTitle = missionTitleIndexOf(city, currentMission);
    if (city.missionDraw.introFrame && currentTitle) {
        // OG-147: Mission::draw state 2's introAnimation.Draw (the AFrame of the intro animation,
        // whose steps are this title's textures). The title text (Mission field28) is MenuManager
        // slot 11, which message172 publishes once its OBJECTIVE animation ends (syncCityMenuTexts).
        const auto& title = city.missionTitles[*currentTitle];
        const auto frame = static_cast<size_t>(*city.missionDraw.introFrame);
        if (frame >= title.textures.size()) throw std::logic_error("Mission intro AFrame outside the title steps.");
        overlay(title.textures[frame].descriptor, screen, city.cinematicBarsVertex, 6, VK_NULL_HANDLE, 1);
    } else if (failed) {
        // AnimObject advances by half a sprite tick per retail game update.
        const auto failureTime = city.playback.failureElapsedMs;
        const double tick = failureTime * city.retailFrameRate / 2000;
        if (!city.failureTextures.empty()) {
            const auto frame = std::upper_bound(city.failureFrameEnds.begin(), city.failureFrameEnds.end(), tick);
            const auto index = std::min<size_t>(frame - city.failureFrameEnds.begin(), city.failureTextures.size() - 1);
            overlay(city.failureTextures[index].descriptor, screen, city.cinematicBarsVertex, 6);
        }
        if (city.failureAnimationFinished(failureTime)) {
            if (city.failureTitle.descriptor)
                overlay(city.failureTitle.descriptor, screen, city.failureTitleVertex, 6);
            if (city.failurePrompt.descriptor && failureTime >= 1000 &&
                std::fmod(failureTime - 1000, 1024) < 512)
                overlay(city.failurePrompt.descriptor, screen, city.failurePromptVertex, 6);
        }
    } else {
        const bool postFightBars = postFightMs && !missionScene->cameras.empty() &&
            *postFightMs >= missionScene->cameras.front().startMs &&
            (!missionScene->followCameraMs ||
             *postFightMs < double(*missionScene->followCameraMs) + missionScene->followCameraTransitionMs);
        if ((dialogueLine || (payphoneMs && *payphoneMs >= 500) || postFightBars ||
             (city.startup && city.startup->showsBars())) &&
            city.cinematicBars.descriptor)
            overlay(city.cinematicBars.descriptor, screen, city.cinematicBarsVertex, 6);
        if (dialogueLine) {
            // The line itself is MenuManager slot 2 (syncCityMenuTexts), drawn with the Texts layer.
            if (const auto found = city.portraits.find(dialogueLine->portrait); found != city.portraits.end())
                overlay(found->second.descriptor, screen, city.cinematicBarsVertex, 6);
        }
        // A route objective is MenuManager slot 9 (syncCityMenuTexts); tutorials stay raster captions.
        if (captions.caption) overlay(city.captions[*captions.caption].descriptor, screen, city.captionVertex, 6);
        else if (captions.tutorial) overlay(captions.tutorial->descriptor, screen, city.captionVertex, 6);
        if (city.startup && city.startup->canSkip())
            overlay(city.cinematicSkip.descriptor, screen, city.cinematicSkipVertex, 6);
    }
    if (const auto bearing = failed ? std::nullopt : city.playback.payphoneBearing(city.opening)) {
        const auto cosine = std::cos(*bearing), sine = std::sin(*bearing);
        const auto aspect = float(size.width) / size.height;
        const CityCameraMatrix arrow{{{cosine/aspect, -sine/aspect, 0, 0}, {sine, cosine, 0, -0.85f},
                                       {0, 0, 1, 0}, {0, 0, 0, 1}}};
        overlay(city.textures.at("").descriptor, arrow, city.routeArrowVertex, 3);
    }
    if (city.weaponShopOpen) {
        const auto selected = city.weaponShopSelection;
        const auto& panel = city.weaponShopPurchaseDenied ? city.weaponShopInsufficientCash :
            city.weaponShopConfirmPurchase ? city.weaponShopConfirmation[selected] : city.weaponShopInventory[selected];
        overlay(panel.descriptor, screen, city.weaponShopInventoryVertex, 6);
    }
    const auto drawCash = [&](std::string_view label, uint32_t x, float y) {
        auto glyphTransform = screen;
        glyphTransform[1][3] = y / 160.f;
        for (const char character : label) {
            if (character == ' ') {
                x += 8;
                continue;
            }
            const auto glyph = retailCashCharacters.find(character);
            glyphTransform[0][3] = x / 240.f;
            overlay(city.cashGlyphs[glyph].descriptor, glyphTransform, city.cashGlyphVertices[glyph], 6,
                    VK_NULL_HANDLE, 1);
            x += city.cashGlyphWidths[glyph];
        }
    };
    if (city.repairShop == CityRender::RepairShop::confirm) {
        overlay(city.repairPaymentPrompt.descriptor, screen, city.weaponShopInventoryVertex, 6);
        if (city.cashGlyphs[0].descriptor) drawCash(formatRetailCash(city.repairQuote, city.cashLanguage), 196, 152.f);
    }
    if (city.cashGlyphs[0].descriptor && !failed &&
        (city.weaponShopOpen || (city.payphoneGameplayMs && !city.payphoneRevealMs && !postFightMs))) {
        if (city.displayedCash != city.playback.playerCash) {
            city.displayedCash = city.playback.playerCash;
            city.cashLabel = formatRetailCash(city.displayedCash, city.cashLanguage);
        }
        drawCash(city.cashLabel, 6, city.weaponShopOpen ? 8.f : 97.f);
    }
    if (city.hudSprite && !failed) {
        // OG-123: message172's Message::draw2d, registered after Cash and before Reward. Every
        // command is a whole OBJECTIVE frame painted at (0, 0) without tint, clip or transform.
        RetailHudDrawList draws;
        city.hudMessage.draw2d(*city.hudSprite, draws);
        for (const auto& command : draws) {
            const auto found = std::find_if(city.hudMessageFrames.begin(), city.hudMessageFrames.end(),
                                            [&](const auto& frame) { return frame.frame == command.frame; });
            if (found == city.hudMessageFrames.end() || command.op != RetailHudCommand::Op::paintFrame ||
                command.x || command.y || command.flags || command.tinted || command.transformed)
                throw std::runtime_error("Unexpected retail HUD message draw.");
            overlay(found->texture.descriptor, screen, city.hudMessageVertex, 6, VK_NULL_HANDLE, 1);
        }
    }
    // OG-147: CHudManager::reward. Reward::draw2d: if (!isInCinematic && active) { animation->Draw();
    // cash->draw2d(); } — the AFrame's MISSION_END step at (0, 0) and the Cash widget's amount while
    // it is shown (the rasterised reward of the title PlayerTest::addCash credited).
    if (city.hudSprite && !failed && !city.weaponShopOpen && city.reward.active && !cityInCinematic(city)) {
        if (city.rewardAnimation.animation >= 0 && !city.missionRewardFrames.empty()) {
            const auto step = static_cast<size_t>(retailSpriteAnimationFrameAt(*city.hudSprite,
                city.rewardAnimation.animation, static_cast<int32_t>(city.rewardAnimation.frame)));
            overlay(city.missionRewardFrames.at(step).descriptor, screen, city.cinematicBarsVertex, 6, VK_NULL_HANDLE, 1);
        }
        const auto* source = city.missionTitleSources[city.missionRewardIndex];
        if (city.rewardCash.visible && source && source->cashReward == city.rewardCash.amount &&
            city.missionRewardCash[city.missionRewardIndex].descriptor)
            overlay(city.missionRewardCash[city.missionRewardIndex].descriptor,
                    screen, city.cinematicBarsVertex, 6, VK_NULL_HANDLE, 1);
    }
    // OG-150: MenuFX after the HUD: the Texts clip with the fields MenuManager::setText showed.
    if (city.menuTextLayerVisible && city.menuTextLayer.descriptor)
        overlay(city.menuTextLayer.descriptor, screen, city.cinematicBarsVertex, 6, VK_NULL_HANDLE, 1);
    VK_CALL(vkCmdEndRenderPass)(vk.command);
    if (city.probe.timestamps)
        VK_CALL(vkCmdWriteTimestamp)(vk.command, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, city.probe.timestamps, 1);
    const bool dumpFrame = recordCityFrameDump(city, index, size);
    city.probe.cpuMs.push_back(std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - probeStart).count());
    finishFrame(vk, index, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    if (city.probe.timestamps) {
        uint64_t stamps[2]{};
        if (VK_CALL(vkGetQueryPoolResults)(vk.device, city.probe.timestamps, 0, 2, sizeof stamps, stamps,
                                           sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
            city.probe.gpuMs.push_back(double(stamps[1] - stamps[0]) * city.probe.timestampPeriodNs / 1e6);
    }
    if (dumpFrame) writeCityFrameDump(city, size);
    ++city.probe.presented;
    return drewVehicleMarker;
}

class StartupFrame final : public StateBase {
public:
    explicit StartupFrame(std::function<void()> draw, double duration = 0)
        : drawFrame(std::move(draw)), remaining(duration) {}

    void draw(const StateMachine*) override { drawFrame(); }
    void update(StateMachine* machine) override { remaining -= machine->getTimeStamp(); }
    bool finished() const { return remaining <= 0; }

private:
    std::function<void()> drawFrame;
    double remaining;
};

Image blendSplash(const SplashFrames& splash, unsigned opacity)
{
    if (!opacity) return splash.background;
    Image frame = splash.background;
    for (size_t i = 0; i < frame.bgra.size(); ++i) {
        const auto foreground = splash.outgoing.bgra[i];
        if (!(foreground >> 24)) continue;
        const auto background = frame.bgra[i];
        uint32_t pixel = 0xff000000;
        for (unsigned shift = 0; shift < 24; shift += 8) {
            const auto front = (foreground >> shift) & 255;
            const auto back = (background >> shift) & 255;
            pixel |= ((front * opacity + back * (256 - opacity) + 128) >> 8) << shift;
        }
        frame.bgra[i] = pixel;
    }
    return frame;
}

// ---------------------------------------------------------------- OG-284: the application's world session
// The run-time switch (STATE_MACHINE.md "OG-284"): `--retail-session` or OPENGANGSTAR_RETAIL_SESSION=1 replaces the
// MainMenu Continue / New Game CityRender start with a production RetailWorldSession on the application
// StateMachine. Off (the default) the old CityRender path runs unchanged until OG-288 / OG-289 / OG-290 retire it.
//
// ApplicationWorld holds the Application::Init 0x2d5591 owners that RetailApplication does not hold yet, in Init
// order, and the RetailWorldSession over them. They are not RetailApplication members while the switch exists:
// with it off, CityRender keeps its own RetailAudio / RetailHud / RetailCameraManager (the OG-151 duplicates) and
// a second SoundManager would open a second output. OG-290 removes the switch and moves them into
// RetailApplication. The rows whose original object is the world's are facades that resolve the session at the
// call (the session is built after them and borrows them); a row reached with no session, or before the world
// load step that creates its object, throws std::logic_error naming the original function.
// OG-398: Application +0x4c CHudManager (Application::Init 0x2d56a8) over "./huds.bsprite": built with the
// application (presentImages, bound with RetailApplication::bindHud) and borrowed by each ApplicationWorld.
struct ApplicationHud {
    explicit ApplicationHud(ResourceFileSystem& files);
    RetailSprite sprite;
    RetailHud hud;
};

class ApplicationWorld {
  public:
    ApplicationWorld(RetailApplication& application, ResourceFileSystem& files, Win32TouchInput& touch,
                     MenuRuntime& menu, ApplicationHud& applicationHud, RetailRandom48& random48,
                     RetailVirtualTimer& virtualTimer, bool gameContinue);
    ~ApplicationWorld();
    // OG-385: Application::Quit 0x2d4cd0's popState loop (0x2d4d0a..0x2d4d1a) and the session's GS3DStuff::tearDown
    // 0x2d4d1c steps (~RetailWorldSession), with the bindings into the application's MenuRuntime / GS* menus ended
    // first. The application-level tearDown steps (MenuManager::tearDown, Map::clean, CarSounds::Clean,
    // SoundManager::clear) are the quit sequence's (presentImages). Runs once; the destructor runs it if the
    // sequence did not.
    void quit();
    ApplicationWorld(const ApplicationWorld&) = delete;
    ApplicationWorld& operator=(const ApplicationWorld&) = delete;

    RetailWorldSession& session() { return *world; }
    // StateMachine::switchState<GSLoading> 0x2e7479 (Menus::MainMenu::Notify 0x2ea478's load start).
    void enterLoading() { world->enterLoading(); }
    // Application::_Update 0x2d4a00 (OG-288): the registered IUpdatables (CHudManager's components, EventManager,
    // CHudManager), stateMachine->update((double)ms) (vt+8, 0x2d4a38) through the session (which also binds its
    // step-2 owners), then MenuManager::update 0x2e4e7d. Returns true on the update whose top state changed
    // (Application::Update then skips _Draw).
    bool update(int32_t milliseconds);
    // OG-288 Application::_Draw 0x2d4fe1 after StateMachine::draw (the scene drawables, drawn by the caller): the
    // HUD drawables (CHudManager's components, regDrawableComponents 0x323be8), StateMachine::draw2d (vt+0x10),
    // ScriptManager::draw 0x33fe71 and MenuManager::draw 0x2e4695, over `frame` (the screen, its scene already
    // painted). Unported layers throw std::logic_error naming the original function.
    void drawOverlays(Image& frame);

  private:
    RetailWorldSession& require(const char* row);
    // CHudManager's per-frame reads (HealthBar / ArmorBar / CarBar / Ammo / MiniMap / WantedMeter / Cash), from
    // the session's owners; the MiniMap scene lives in hudMinimap* until the next call.
    RetailHud::Frame hudFrame(double elapsedMs);
    // PaintFrame's draw2DImage calls over ./huds.bmp (ASprite::ASprite("./huds.bsprite")'s texture).
    void paintHud(const RetailHudDrawList& commands);

    // K15: every RetailExplosionHost row on the session's RetailWorldExplosion (explosionHost()).
    struct Explosion final : RetailExplosionHost {
        ApplicationWorld& w;
        explicit Explosion(ApplicationWorld& world) : w(world) {}
        RetailWorldExplosion& k15() { return w.require("RetailExplosionHost (K15)").explosionHost(); }
        std::vector<RetailEffectObject> queryOwners(float lx, float ly, float ux, float uy) override {
            return k15().queryOwners(lx, ly, ux, uy);
        }
        RetailEffectPoint objectPosition(RetailEffectObject o) override { return k15().objectPosition(o); }
        void objectApplyDamage(RetailEffectObject o, std::int32_t a, RetailEffectObject s, bool f) override {
            k15().objectApplyDamage(o, a, s, f);
        }
        std::int32_t objectCategory(RetailEffectObject o) override { return k15().objectCategory(o); }
        std::uint32_t objectFlags240(RetailEffectObject o) override { return k15().objectFlags240(o); }
        std::int32_t objectHealth(RetailEffectObject o) override { return k15().objectHealth(o); }
        std::uint32_t objectFlags4(RetailEffectObject o) override { return k15().objectFlags4(o); }
        void storeObjectFlags4(RetailEffectObject o, std::uint32_t v) override { k15().storeObjectFlags4(o, v); }
        void* objectSceneNode(RetailEffectObject o) override { return k15().objectSceneNode(o); }
        void* objectShadowNode(RetailEffectObject o) override { return k15().objectShadowNode(o); }
        bool objectIsPlayer(RetailEffectObject o) override { return k15().objectIsPlayer(o); }
        RetailEffectObject lockTarget() override { return k15().lockTarget(); }
        void lockClearTarget() override { k15().lockClearTarget(); }
        void setNodeVisible(void* n, bool v) override { k15().setNodeVisible(n, v); }
        void loadExplosion(RetailExplosionGlobals& g) override { k15().loadExplosion(g); }
        void setNodePosition(void* n, const RetailEffectPoint& p) override { k15().setNodePosition(n, p); }
        void updateNodeAbsolutePosition(void* n, bool r) override { k15().updateNodeAbsolutePosition(n, r); }
        void setMaterialFlag(void* n, std::uint32_t f, bool v) override { k15().setMaterialFlag(n, f, v); }
        bool restartExplosionTimeline(void* n) override { return k15().restartExplosionTimeline(n); }
    };
    // K04: GS3DStuff::SetMaterialFiltering 0x2dc4a9 on the session's RetailWorldPlayerContext, the one owner of
    // the ITexture filter fields (built by GS3DStuff::load step 9, PlayerTest(b2World*) 0x303701).
    struct TextureFiltering final : RetailVehicleSceneTextureFiltering {
        ApplicationWorld& w;
        explicit TextureFiltering(ApplicationWorld& world) : w(world) {}
        void setMaterialFiltering(RetailActorSceneNode& node, bool bilinear, bool trilinear) override;
    };
    // K12: Weapon::playReloadSound 0x330acd on the Weapon object of the RetailWeapon (the session's K17
    // RetailWorldNpcHost::weaponState: the canonical Weapon objects and the WeaponManager lists).
    struct ReloadSound final : RetailWeaponReloadSound {
        ApplicationWorld& w;
        explicit ReloadSound(ApplicationWorld& world) : w(world) {}
        void playReloadSound(RetailWeapon& weapon) override;
    };
    // K05: the Player's combat view, RetailWorldPlayerCombat over the session's K18 RetailWorldCharacterCombat,
    // Character statics, K05 RetailWorldPlayerFrame and K17 host (built at the first call after step 9).
    struct PlayerCombat final : RetailPlayerCombatSource {
        ApplicationWorld& w;
        std::unique_ptr<RetailWorldPlayerCombat> source;
        explicit PlayerCombat(ApplicationWorld& world) : w(world) {}
        RetailCharacterCombatContext playerCombat(RetailTargetEntity& player) override;
    };
    // K04: PlayerTest::Respawn 0x3049e5, RetailWorldPlayerRespawn over the session's K28 owners (a
    // RetailWorldSessionScriptGameOwners view bound to the session), K33 RetailWorldScriptObjects and K14
    // RetailWorldPlayerWeaponHost.
    struct PlayerRespawn final : RetailPlayerRespawn {
        ApplicationWorld& w;
        RetailWorldSessionScriptGameOwners owners;
        std::unique_ptr<RetailWorldPlayerRespawn> respawner;
        explicit PlayerRespawn(ApplicationWorld& world) : w(world) {}
        void respawn() override;
    };
    // CHudManager +0x24 AnalogStick(sprite, 0, 1), +0x28 Wheel(sprite, 115), +0x50 SlideControl(sprite, 100, 101, 1),
    // +0x54 SlideControl(sprite, 102, 103, 0) (OG-277) over the application TouchScreenBase and Application +0x38
    // EventManager, and CControlManager +8 CDrivingControlHandler: the EventManager and CControlManager are the
    // session host's, so the controls are built with the session (bind); a call before throws.
    struct HudControls final : RetailWorldHudControls {
        std::optional<RetailAnalogStick> stick;
        std::optional<RetailWheel> wheel;
        std::optional<RetailSlideControl> slide80, slide84;
        std::optional<RetailWorldHudControlBinding> binding;
        // OG-288: the four slots' HudElement and draw2d for RetailHud (RetailHud::bindControls).
        std::optional<RetailControlHudDrawables> drawables;
        void bind(const RetailSprite& sprite, TouchScreenBase& screen, RetailEventManager& events,
                  RetailDrivingControlHandler& driving);
        RetailWorldHudControlBinding& bound(const char* callee);
        void analogStickMode(std::int32_t mode) override { bound("AnalogStick::switchMode 0x326341").analogStickMode(mode); }
        void enableAccelerometer() override { bound("CDrivingHud::show 0x3230ad").enableAccelerometer(); }
        void disableAccelerometer() override {
            bound("CDrivingControlHandler::disableAccelerometer 0x32d945").disableAccelerometer();
        }
        RetailHudElement* controlElement(std::uint16_t slot) override {
            return bound("CHudManager::blink 0x323705").controlElement(slot);
        }
    };
    // OG-288: RetailApplicationGSMenus' world rows (GSInGameMenu / GSWeaponShopMenu / GSCarRepairMenu /
    // GSCarRentalMenu / GSFade callees) on this world's owners: PlayerTest the session's Player, the Vehicle the
    // session's (K10 npcVehicles), AchievementManager the session's state (OG-353: CHudManager / SoundManager /
    // CameraManager are bound with bindWorldOwners).
    struct GSMenuRows final : RetailApplicationWorldRows {
        ApplicationWorld& w;
        explicit GSMenuRows(ApplicationWorld& world) : w(world) {}
        RetailPlayerObject& player(const char* callee);
        void stopPlayer() override { player("PlayerTest::Stop 0x301a3d").stop(); }
        RetailVehicle* playerVehicle() override;
        std::int32_t playerAmbientSound() override {
            return player("PlayerTest::getAmbientSound 0x300e0d").getAmbientSound();
        }
        void subPlayerCash(std::int32_t amount) override;
        void stopVehicle(RetailVehicle& vehicle) override { vehicle.stop(); }
        void repairVehicle(RetailVehicle& vehicle) override { vehicle.repair(); }
        void updateCarSounds(RetailVehicle& vehicle) override {
            const auto state = vehicle.state();
            w.require("Vehicle::UpdateCarSounds 0x30822d").vehicleHost().updateCarSounds(vehicle, state.enginePitchSpeed,
                                                                                         state.gear);
        }
        void immobilizeVehicle(RetailVehicle& vehicle) override { vehicle.immobilize(); }
        void mobilizeVehicle(RetailVehicle& vehicle) override { vehicle.mobilize(); }
        void recordRepair(std::int32_t amount) override {
            w.require("AchievementManager::recordRepair 0x345ac5").achievementState().recordRepair(amount);
        }
    };

    RetailApplication& app;
    ResourceFileSystem& files;
    Win32TouchInput& touch;
    MenuRuntime& menu;
    // OG-367: the device's irr::os::Timer virtual timer (presentImages, started at device creation), lent to the session.
    RetailVirtualTimer& virtualTimer;
    // Application +0x24 IVideoDriver: CNullDriver +0x100 option word (CNullDriver ctor 0x12).
    RetailVideoDriverOptions driverOptions;
    // Application +0x58: Application::Init 0x2d56f0 stores 60 (GS3DStuff::load step 1 rewrites it).
    std::int32_t targetFrameRate = 60;
    // Application::Init's s_materialRenderer (0x2d5750). OG-288: its MaterialRenderer registry (createMaterialRenderers,
    // the GameSWF render handler id 27) is the one MenuRuntime's renderer built (MenuRuntime::materialRenderers).
    std::shared_ptr<RetailMaterialRenderer> applicationMaterialRenderer;
    // SoundManager (Application::startSoundThread's SoundManager::init), with Preferences::LoadAndApply's bus volumes.
    RetailAudio audio;
    RetailCameraManager camera; // CameraManager::getInstance 0x332539
    // Menus::MainMenu +0x68 (GameContinue 0x2e738d): Notify 0x2ea478 stores 1 for Continue (button 0) only.
    RetailMainMenuState mainMenu;
    // Application +0x4c CHudManager over "./huds.bsprite" (Application::Init 0x2d56a8; OG-398: the application's
    // ApplicationHud, borrowed) and bIsInCutscene 0x4b67b0.
    const RetailSprite& hudSprite;
    // OG-288: ASprite::ASprite("./huds.bsprite")'s texture (the driver's getTexture over ./huds + .bmp / .png /
    // .tga / .psd), sampled by PaintModule's draw2DImage.
    Image hudAtlas;
    RetailHud& hud;
    bool hudInCutscene = false;
    HudControls hudControls;
    GSMenuRows gsMenuRows{*this};
    // hudFrame's MiniMap inputs (RetailHud::Frame::minimap points here).
    RetailMinimapFollowed hudMinimapFollowed;
    RetailMinimapScene hudMinimapScene;
    // OG-345: borrowed, the process's one irr::os::Randomizer and its one lrand48 stream (seeded once, at
    // Application::Init 0x2d56ea, by presentImages before this world exists).
    RetailIrrlichtRandomizer& randomizer = retailApplicationRandomizer();
    RetailRandom48& random;
    RetailFailureCutsceneStatics failureCutscenes; // GSFailure::s_bCutscene*
    // K21: AIManager::getInstance 0x2dbae9, built before the session (it outlives the session's EventManager); its
    // world rows resolve the session per call (RetailWorldSessionAiParts).
    RetailWorldSession* current = nullptr;
    RetailWorldSessionAiParts aiParts{[this]() { return current; }};
    RetailWorldAi ai;
    Explosion explosion{*this};
    TextureFiltering textureFiltering{*this};
    ReloadSound reloadSound{*this};
    PlayerCombat playerCombat{*this};
    PlayerRespawn playerRespawn{*this};
    std::unique_ptr<RetailWorldSession> world;
    // ScriptManager::getInstance 0x33d361: the session host's ScriptManager with its K29 / K31 hosts, bound into
    // the application (GS* menus) and the session (GSFailure / GSBustedMenu).
    std::unique_ptr<RetailWorldScriptManagerInstanceBinding> scriptManager;
    // OG-361: the IVideoDriver 2D state of Application::_Draw's overlays (beginScene2D .. endScene2D): the screen, the
    // world matrix the draws share and the driver's +0x4bc. The HUD drawables, the GS* states' draw2d and
    // ScriptManager::draw all draw through it.
    RetailVideoDriver2D driver2D{app.driver().orientation.ortho};
    // OG-354: ScriptManager::draw 0x33fe71 over the session (and the setup sprites' textures).
    std::unique_ptr<RetailWorldScriptManagerDraw> scriptManagerDraw;
};

RetailSprite readApplicationHudSprite(ResourceFileSystem& files)
{
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file) throw std::runtime_error("Application::Init 0x2d56a8: CHudManager's ./huds.bsprite is missing.");
    return readRetailSprite(*file);
}

ApplicationHud::ApplicationHud(ResourceFileSystem& files) : sprite(readApplicationHudSprite(files)), hud(sprite) {}

ApplicationWorld::ApplicationWorld(RetailApplication& application, ResourceFileSystem& assets, Win32TouchInput& screen,
                                   MenuRuntime& runtime, ApplicationHud& applicationHud, RetailRandom48& random48,
                                   RetailVirtualTimer& deviceTimer, bool gameContinue)
    : app(application), files(assets), touch(screen), menu(runtime), virtualTimer(deviceTimer),
      applicationMaterialRenderer(retailCreateApplicationMaterialRenderer()), audio(assets),
      hudSprite(applicationHud.sprite), hudAtlas(loadRetailSpriteAtlas(assets, "./huds.bsprite", hudSprite, true)),
      hud(applicationHud.hud), random(random48),
      ai(RetailWorldAiOwners{[this]() -> RetailEventManager& { return require("AIManager EventManager").host().events(); },
                             [this]() { return require("PlayerTest::GetPlayer 0x300dc9").player().get(); },
                             [this]() -> RetailWantedLevelManager& {
                                 return require("WantedLevelManager::getInstance 0x2dba05").host().wantedInstance();
                             },
                             [this]() {
                                 require("WantedLevelManager::_processWantedLevel 0x342e05").host().processWantedLevel();
                             },
                             [this]() { return require("ScriptManager::isInCinematic 0x33d04d").host().inCinematic(); },
                             [this]() { return require("GameObjectManager::s_gom").loader().manager(); },
                             [this]() -> RetailLevelObjectTables& { return require("LevelObject::s_type").tables(); },
                             [this]() { return require("PhysicAttributes::s_heightmap").terrain(); },
                             [this]() -> RetailScenePoolTimer& { return require("IrrlichtDevice timer").timer(); },
                             random, aiParts.dependencies()})
{
    // Application::Init: createMaterialRenderers and the GameSWF render handler (OG-168: id 27) ran once, in
    // MenuRuntime's renderer (OG-288: one registry; GS3DStuff::load stage 0 adds the session's renderers to it).
    if (!menu.gameSwfMaterialRenderer())
        throw std::logic_error("Application::Init: the GameSWF material renderer (id 27) was not built.");
    // Application::Init 0x2d571c Preferences::LoadAndApply: the saved bus volumes (as CityRender applies them).
    if (const std::unique_ptr<IFileStream> file(files.openSavedFile(retailPreferencesFilename)); file) {
        const auto preferences = readRetailAudioPreferences(*file);
        audio.setBusVolumes(preferences.effects, preferences.music);
    }
    // Menus::MainMenu::Notify 0x2ea478: +0x68 = 1 only for Continue (button 0); New Game leaves the ctor's 0.
    mainMenu.gameContinue = gameContinue;
    const auto screenSize = app.screenDimensions();
    world = std::make_unique<RetailWorldSession>(RetailWorldSessionOwners{
        files, screenSize[0], driverOptions, targetFrameRate, audio, camera, mainMenu, menu.materialRenderers(),
        applicationMaterialRenderer, menu.menuManager(), touch, hud, hudInCutscene, hudControls, randomizer, random,
        failureCutscenes, reloadSound, explosion, ai, textureFiltering, playerCombat, playerRespawn, app.driver(),
        app.orientation(),
        RetailWorldSessionMissionOwners{hudSprite, [this] { return app.screenDimensions(); },
                                        [this](bool visible) { menu.setDialogArrow(visible); }},
        app.stateMachine(), app.loadingScreen(), nullptr, app.drawAllWord(), &virtualTimer,
        &app.scriptManagerTutorials()});
    current = world.get();
    playerRespawn.owners.bind(*world);
    hudControls.bind(hudSprite, touch, world->host().events(), world->host().controlManager().driving());
    // OG-319 table B: the session's K27 pushState<GS*Menu> go through the application's GS* menu callees.
    world->applicationStates().bindMenus(app.gsMenus());
    // ScriptManager::getInstance 0x33d361: the session host's ScriptManager with its K29 / K31 hosts.
    scriptManager = std::make_unique<RetailWorldScriptManagerInstanceBinding>(
        world->host().scriptManagerInstance(), world->scriptManagerHost(), world->missionManagerHost());
    world->bindScriptManager(scriptManager.get());
    app.bindScriptManager(scriptManager.get());
    scriptManagerDraw = std::make_unique<RetailWorldScriptManagerDraw>(RetailWorldScriptManagerDraw::Owners{
        *world, files, screenSize[0], hudSprite, hudAtlas, [this] { return app.screenDimensions(); }, driver2D, hud});
    // MenuManager::update 0x2e4e7d's owners: the application TouchScreenBase and StateMachine::getTimeStamp 0x2d6195.
    menu.bindManagerOwners(touch, app.stateMachine());
    // OG-288: CHudManager's four control slots draw and route through their own HudElement (bound before any IHud
    // show), MenuManager's SoundManager::playEx is this SoundManager, GSLoading::s_bGameLoaded is the session
    // loader's word, and the application's GS* menu rows reach this world's owners.
    hud.bindControls(&*hudControls.drawables);
    menu.bindSoundManager(&audio);
    menu.bindGameLoaded(world->loader().gameLoadedWord());
    app.gsMenus().bindWorldRows(&gsMenuRows);
    app.gsMenus().bindWorldOwners(&world->hud(), &audio, &camera); // OG-353
    app.gsMenus().bindVideoDriver2D(&driver2D);                    // OG-361: the GS* states' draw2DRectangle
}

// OG-385: the application's quit sequence (presentImages, after the Win32 message loop) calls quit() before
// MenuManager::tearDown; a world destroyed any other way (an exception out of presentImages) runs it here.
ApplicationWorld::~ApplicationWorld() { quit(); }

void ApplicationWorld::quit()
{
    if (!world) return; // already run by the quit sequence
    // Application::Quit 0x2d4cd0: the session pops its states (they borrow its parts) before its owners die. The
    // application keeps its ScriptManager binding while they pop: the GS* menu dtors (retail_gs_menus.h) reach
    // ScriptManager::resume 0x33cffd through it.
    // OG-288: the bindings into the application's MenuRuntime / GS* menus end with the world. OG-398: the
    // application's RetailHud outlives this world's control objects (hudControls), so their binding is released.
    app.gsMenus().bindWorldRows(nullptr);
    app.gsMenus().bindWorldOwners(nullptr, nullptr, nullptr); // OG-353
    app.gsMenus().bindVideoDriver2D(nullptr);                 // OG-361
    menu.bindSoundManager(nullptr);
    menu.unbindGameLoaded();
    scriptManagerDraw.reset();
    world.reset();
    current = nullptr;
    hud.releaseControls();
    app.bindScriptManager(nullptr);
    // The late-built views borrow parts of the destroyed session: drop them before the binding they reach.
    playerCombat.source.reset();
    playerRespawn.respawner.reset();
    hudControls.binding.reset();
    scriptManager.reset();
}

RetailWorldSession& ApplicationWorld::require(const char* row)
{
    if (!current)
        throw std::logic_error(std::string("ApplicationWorld: ") + row +
                               " reached with no RetailWorldSession (OG-284: the session is built at the MainMenu "
                               "Continue / New Game load start).");
    return *current;
}

bool ApplicationWorld::update(int32_t milliseconds)
{
    // Application::_Update 0x2d4a00: first the registered IUpdatables in registration order (0x2d4a1a loop).
    // InitWin32's TouchScreenWin32 / AccelerometerWin32 come first (not composed: Win32TouchInput is polled by the
    // caller); then Application::Init's CHudManager ctor 0x3253c4 registers its components
    // (regUpdatableComponents 0x32399c: RetailHud::update, whose MenuManager::setText calls apply here), then the
    // EventManager (+0x38, 0x2d56c0: EventManager::update 0x3549e1) and CHudManager (+0x4c, 0x2d56c8:
    // CHudManager::update 0x324399, RetailWorldHud::update over the session ctor's RetailHud::bindInput). The
    // SoundManager registered by startSoundThread (GS3DStuff::load 0x2deb18) is not composed (OG-290). Then
    // stateMachine->update((double)ms) (vt+8, 0x2d4a38), then MenuManager::update 0x2e4e7d (0x2d4a42, its only
    // caller; GS3DStuff::update 0x2e078d does not call it).
    // OG-358: appRun 0x2d26cc's os::Timer::tick 0x1e0a00 precedes Application::Update (nothing reads the virtual
    // timer between them).
    world->virtualTimer().tick();
    const auto elapsed = static_cast<double>(milliseconds);
    std::vector<RetailHudText> texts;
    hud.update(hudFrame(elapsed), texts);
    for (const auto& text : texts) menu.setText(text);
    world->host().events().update(elapsed);
    world->hud().update(elapsed);
    const bool switched = world->update(elapsed);
    menu.menuManager().update();
    return switched;
}

RetailHud::Frame ApplicationWorld::hudFrame(double elapsedMs)
{
    RetailHud::Frame frame;
    frame.elapsedMs = elapsedMs;
    frame.screenDimensions = app.screenDimensions();
    auto& host = world->host();
    // HealthBar::update 0x328221 / ArmorBar / CarBar::update 0x327735 / Cash::update 0x327bbd: PlayerTest::GetPlayer
    // 0x300dc9 (NULL until GS3DStuff::load step 9).
    const auto& player = world->player();
    frame.playerPresent = player != nullptr;
    if (player) {
        frame.health = player->getHealth();       // Character vt+0x50
        frame.maxHealth = player->getMaxHealth(); // Character vt+0x4c
        const auto context = player->context();
        if (context < 0 || context >= static_cast<std::int32_t>(player->contextArmor.size()))
            throw std::logic_error("ArmorBar::update: PlayerTest +0x1ac context word outside contextArmor (+0x1fc).");
        frame.contextArmor = player->contextArmor[static_cast<std::size_t>(context)];
        frame.playerCash = player->weaponState().cash; // PlayerTest +0x1a4
        // CarBar::update 0x327735: flags240 & 0x400 and the getVehicle thunk; Vehicle::getHealth 0x307b69 (+0x398)
        // and getMaxHealth 0x307b61 (+0x394).
        if (player->flags240() & 0x400) {
            if (const auto seat = player->getVehicle()) {
                const auto& tuning = world->npcVehicles().vehicle(*seat).tuning();
                frame.inVehicle = true;
                frame.vehicleHealth = tuning.health;
                frame.vehicleMaxHealth = tuning.maxHealth;
            }
        }
    }
    frame.weapon = world->hud().ammoWeapon();
    frame.inCinematic = host.inCinematic(); // ScriptManager::isInCinematic 0x33d04d (Message / Reward)
    // WantedMeter::update 0x32c851 / draw2d 0x32c7fd: WantedLevelManager::getInstance +72 / +8.
    auto& wanted = host.wantedInstance();
    frame.wantedLevel = wanted.level;
    frame.wantedCopCount = wanted.copCount;
    // MiniMap::update 0x3294b9 / draw2d 0x32a0f9: the followed object (MiniMap +68, NULL until the load step that
    // sets it), CameraManager getLookAt / getPosition and the tracked LevelObjects.
    if (const auto* followed = world->minimapFollowed()) {
        auto& object = const_cast<RetailLevelObject&>(*followed);
        hudMinimapFollowed.position = {object.getPosition()[0], object.getPosition()[1], object.getPosition()[2]};
        const auto front = object.getFront();
        hudMinimapFollowed.front = {front[0], front[1], front[2]};
        hudMinimapFollowed.speed = object.getSpeed();
        hudMinimapScene.followed = &hudMinimapFollowed;
        const auto& lookAt = camera.lookAt();
        const auto& eye = camera.position();
        hudMinimapScene.cameraLookAt = {lookAt[0], lookAt[1], lookAt[2]};
        hudMinimapScene.cameraPosition = {eye[0], eye[1], eye[2]};
        hudMinimapScene.wantedLevel = wanted.level;
        // The tracked id is the LevelObject itself (retailMinimapObjectId).
        hudMinimapScene.object = [](std::uint64_t id) {
            auto& tracked = *reinterpret_cast<RetailLevelObject*>(static_cast<std::uintptr_t>(id));
            RetailMinimapObject value;
            value.category = tracked.getSpawnType(); // LevelObject::s_type[metatype]
            if (value.category == 15) {
                const auto* item = dynamic_cast<const RetailItem*>(&tracked);
                if (!item) throw std::logic_error("MiniMap::draw2d 0x32a0f9: a category-15 object is not an Item.");
                value.itemKind = item->itemType(); // +88
                value.itemUnlocked = item->unlocked(); // Item::unlocked 0x2fc12d
            }
            const auto position = tracked.getPosition();
            value.position = {position[0], position[1], position[2]};
            return value;
        };
        frame.minimap = &hudMinimapScene;
    }
    return frame;
}

void ApplicationWorld::paintHud(const RetailHudDrawList& commands)
{
    // OG-337: each PaintFrame's PaintModule draw2DImage through the driver's 2D quad path, under the
    // s_global_transform RetailHud::draw recorded. OG-361: through the driver's 2D state, with tinted paints
    // (s_global_color), setTransform(ETS_WORLD, identity) (Ammo / Cash::draw2d) and Background::draw2d's
    // draw2DRectangle.
    for (const auto& command : commands) {
        using Op = RetailHudCommand::Op;
        if (command.op == Op::external) {
            if (command.component != hudRetroEffect)
                throw std::logic_error("Application::_Draw 0x2d4fe1: CHudManager component +" +
                                       std::to_string(command.component) + "'s draw2d is not ported.");
            // RetroEffect::draw2d 0x32abe8: the MenuManager +0x1a4 widget 29 (when the count is above 29). Hidden
            // (+0xc bit 0 clear): the widget vt+8 Hide(true) when IsVisible, then return.
            const auto* element = hud.component(hudRetroEffect);
            if (!element) throw std::logic_error("RetroEffect::draw2d 0x32abe8: CHudManager +132 is missing.");
            if (element->isVisible())
                throw std::logic_error("RetroEffect::draw2d 0x32abe8: the visible path (the retro material draw) is "
                                       "not ported.");
            auto& widgets = menu.menuHost().menuFXStack();
            // 0x32ac04 / 0x32acea: the widget is +0x1a4[29] only when +0x1a8 > 29, else NULL; the hidden path's
            // MenuWidget::IsVisible 0x2ebe34 then reads NULL +0x10, which the port refuses rather than skipping.
            auto* widget = widgets.widgetCount() > 29 ? widgets.widget(29) : nullptr;
            if (!widget)
                throw std::logic_error("RetroEffect::draw2d 0x32abe8: MenuManager +0x1a4 widget 29 is NULL (count " +
                                       std::to_string(widgets.widgetCount()) +
                                       "); MenuWidget::IsVisible 0x2ebe34 would read NULL +0x10.");
            if (widget->isVisible()) widget->hide(true);
            continue;
        }
        driver2D.execute(hudSprite, hudAtlas, command, "Application::_Draw 0x2d4fe1 (HUD)");
    }
}

void ApplicationWorld::drawOverlays(Image& frame)
{
    // Application::_Draw 0x2d4fe1, after the scene drawables: beginScene2D (vt+0x28), then the HUD drawables list
    // (+0x14, draw2d vt+0xc: CHudManager's components in regDrawableComponents 0x323be8 order).
    struct Scene2D {
        RetailVideoDriver2D& driver;
        ~Scene2D() { driver.endScene2D(); }
    } scene2D{driver2D};
    driver2D.beginScene2D(frame);
    paintHud(hud.draw(hudFrame(0), app.spriteGlobals()));
    // StateMachine::draw2d (vt+0x10): the top states' draw2d (the GS* states' draw2DRectangle through driver2D).
    app.stateMachine().draw2d();
    // ScriptManager::draw 0x33fe71 (OG-354, retail_script_manager_draw.h).
    scriptManagerDraw->draw();
    driver2D.endScene2D();
    // endScene2D (vt+0x2c), then MenuManager::draw 0x2e4695: nothing while every widget is hidden (+0xc4) and no
    // text is visible (+0x194); the Map state (+0x44) draws _drawMap 0x2e6ab1; else RenderFX SetOrientation(0),
    // SetViewport(0, 0, w, h), Render.
    auto& manager = menu.menuManager();
    if (manager.allWidgetsHidden && manager.visibleTextCount == 0) return;
    if (manager.mapView != 0)
        throw std::logic_error("MenuManager::draw 0x2e4695: the Map view (_drawMap 0x2e6ab1, Map::draw) is not "
                               "ported.");
    frame = menu.draw(frame);
}

RetailPlayerObject& ApplicationWorld::GSMenuRows::player(const char* callee)
{
    const auto& value = w.require(callee).player();
    if (!value)
        throw std::logic_error(std::string(callee) + ": PlayerTest::GetPlayer 0x300dc9 is NULL before GS3DStuff::load "
                                                     "step 9.");
    return *value;
}

RetailVehicle* ApplicationWorld::GSMenuRows::playerVehicle()
{
    const auto seat = player("PlayerTest::getVehicle 0x301231").getVehicle();
    if (!seat) return nullptr;
    return &w.require("PlayerTest::getVehicle 0x301231").npcVehicles().vehicle(*seat);
}

void ApplicationWorld::GSMenuRows::subPlayerCash(std::int32_t amount)
{
    RetailWorldMissionFlowSessionBinding session{
        [this]() -> RetailWorldSession& { return w.require("PlayerTest::subCash 0x30189d"); }};
    retailWorldPlayerSubCash(session, amount);
}

void ApplicationWorld::TextureFiltering::setMaterialFiltering(RetailActorSceneNode& node, bool bilinear, bool trilinear)
{
    auto* context = w.require("GS3DStuff::SetMaterialFiltering 0x2dc4a9").playerContextHost();
    if (!context)
        throw std::logic_error("GS3DStuff::SetMaterialFiltering 0x2dc4a9 before GS3DStuff::load step 9: the ITexture "
                               "filter owner is the session's RetailWorldPlayerContext (PlayerTest(b2World*) "
                               "0x303701).");
    context->setMaterialFiltering(node, bilinear, trilinear);
}

void ApplicationWorld::ReloadSound::playReloadSound(RetailWeapon& weapon)
{
    w.require("Weapon::playReloadSound 0x330acd").npcHost().weaponState(weapon).playReloadSound(weapon);
}

RetailCharacterCombatContext ApplicationWorld::PlayerCombat::playerCombat(RetailTargetEntity& player)
{
    if (!source) {
        auto& s = w.require("PlayerTest combat context (K05)");
        auto* frame = s.playerFrame();
        if (!frame)
            throw std::logic_error("PlayerTest combat context (K05) before GS3DStuff::load step 9: the session's "
                                   "RetailWorldPlayerFrame does not exist yet.");
        auto* script = s.playerScript();
        if (!script)
            throw std::logic_error("PlayerTest combat context (K05) before GS3DStuff::load builds the K07 player "
                                   "script part (Character::positionInVehicle 0x2f4a79).");
        source = std::make_unique<RetailWorldPlayerCombat>(RetailWorldPlayerCombatOwners{
            s.characterCombat(), s.characterGlobals(), s.combatGlobals(), *frame, s.npcHost(), *script});
    }
    return source->playerCombat(player);
}

void ApplicationWorld::PlayerRespawn::respawn()
{
    if (!respawner) {
        auto& s = w.require("PlayerTest::Respawn 0x3049e5");
        respawner = std::make_unique<RetailWorldPlayerRespawn>(
            RetailWorldPlayerRespawnOwners{owners, s.scriptObjects(), s.playerWeaponHost()});
    }
    respawner->respawn();
}

void ApplicationWorld::HudControls::bind(const RetailSprite& sprite, TouchScreenBase& screen, RetailEventManager& events,
                                         RetailDrivingControlHandler& driving)
{
    stick.emplace(sprite, 0, 1, screen, events);
    wheel.emplace(sprite, 115, screen, events);
    slide80.emplace(sprite, 100, 101, RetailSlideControl::vertical, screen, events);
    slide84.emplace(sprite, 102, 103, RetailSlideControl::horizontal, screen, events);
    binding.emplace(*stick, *wheel, *slide80, *slide84, driving);
    drawables.emplace(*stick, *wheel, *slide80, *slide84);
}

RetailWorldHudControlBinding& ApplicationWorld::HudControls::bound(const char* callee)
{
    if (!binding)
        throw std::logic_error(std::string(callee) + ": the CHudManager controls and CControlManager +8 exist with the "
                                                     "world session's EventManager / CControlManager (OG-284).");
    return *binding;
}

void presentImages(HWND window, const StartupLogo* logo, IntroMovie* movie, const Image& image, bool smokeTest,
                   const SplashFrames* splash = nullptr, Win32TouchInput* touch = nullptr,
                   ResourceFileSystem* assets = nullptr, RetailLanguage language = RetailLanguage::english,
                   bool openingSmokeTest = false, bool retailSession = false)
{
    ShowWindow(window, SW_SHOW);
    Vulkan vk;
    openDevice(vk, window);
    const auto info = swapchainInfo(vk, window, logo != nullptr);
    check(VK_CALL(vkCreateSwapchainKHR)(vk.device, &info, nullptr, &vk.swapchain), "vkCreateSwapchainKHR");
    vk.swapchainFormat = info.imageFormat;
    vk.swapchainReadable = (info.imageUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    const VkExtent2D canvas{image.width, image.height};
    VkExtent2D textureSize = canvas;
    if (logo) {
        textureSize.width = std::max(textureSize.width, logo->atlas.width);
        textureSize.height = std::max(textureSize.height, logo->atlas.height);
    }
    if (movie) {
        textureSize.width = std::max(textureSize.width, movie->width());
        textureSize.height = std::max(textureSize.height, movie->height());
    }
    prepareUpload(vk, info.imageFormat, textureSize);
    prepareFrames(vk);
    const VkRect2D viewport{{0, 0}, info.imageExtent};
    const auto draw = [&](const Image& frame, VkExtent2D logicalSize, VkRect2D area,
                          const std::vector<SpriteRegion>& regions, const VkClearColorValue* clear) {
        uploadImage(vk, info, frame);
        present(vk, {frame.width, frame.height}, logicalSize, area, regions, clear);
    };
    VkPhysicalDeviceProperties adapter{};
    VK_CALL(vkGetPhysicalDeviceProperties)(vk.gpu, &adapter);
    const auto drawFull = [&](const Image& frame) {
        draw(frame, canvas, viewport, {{0, 0, 0, 0, frame.width, frame.height}}, nullptr);
    };
    const auto drawImage = [&] {
        drawFull(image);
        std::cout << "Presented image with x86-64 Vulkan on " << adapter.deviceName << ".\n" << std::flush;
    };
    // Application::LogoUpdate counts 100 frames. Use the retail game loop's frame rate.
    double logoDuration = 0;
    int32_t retailFrameRate = 30;
    if (logo) {
        const auto system = readRetailConstants(*assets, "system_pycst.bin");
        retailFrameRate = retailInteger(system, "GameLoop", "FramePerSecond");
        if (retailFrameRate <= 0) throw std::runtime_error("Invalid retail game loop frame rate.");
        logoDuration = 100.0 * 1000 / retailFrameRate;
    }
    // OG-319: the game start path (assets and the Win32 touch screen) is Application::InitWin32 0x2d5821:
    // RetailApplication owns the application StateMachine (Application +0x40), the StringManager (+0x44)
    // and the GS* menu callees, and leaves GS3DStuff's orientation at InitWin32's SetOrientation(GetOrientation()).
    // The --texture preview is not the game application and keeps a local StateMachine.
    // OG-367: appInit 0x2d2758 creates the device (createDevice 0x2d27ce) before Application::InitWin32 0x2d27e2: the
    // CIrrDeviceWin32 ctor's CIrrDeviceStub ctor (0x1df7e2) runs os::Timer::initTimer 0x1e095c (0x1deda8) ->
    // initVirtualTimer 0x1e0938 (StaticTime = StartRealTime = getRealTime(); the other statics keep .bss 0 / speed
    // .data 1.0f). The device clock is os::Timer::getRealTime's wall clock (RetailWallClockTimer, OG-345); the smokes
    // inject RetailSimulatedClock (0 ms). The process's one virtual timer starts here and lives as long as the device:
    // every ApplicationWorld / RetailWorldSession borrows it (RetailWorldSessionOwners::virtualTimer).
    RetailWallClockTimer wallClock;
    RetailSimulatedClock smokeClock;
    RetailScenePoolTimer& deviceClock = smokeTest || openingSmokeTest ? static_cast<RetailScenePoolTimer&>(smokeClock)
                                                                      : wallClock;
    std::optional<RetailVirtualTimer> deviceVirtualTimer;
    if (assets && touch) deviceVirtualTimer.emplace(deviceClock);
    std::optional<RetailApplication> application;
    if (assets && touch)
        application.emplace(RetailApplicationOwners{*assets, *touch, language,
                                                    {static_cast<std::int32_t>(image.width),
                                                     static_cast<std::int32_t>(image.height)}});
    // OG-398: Application::Init 0x2d56a8's CHudManager, application lifetime (Preferences::SampleAndSave reads its
    // +0x18 / +0x1c on the main menu too). The default CityRender path keeps its own HUD (CityRender::hud, OG-290).
    // While a CityRender plays, both RetailHuds live; they cannot disagree on what Preferences reads: their +0x18 /
    // +0x1c words keep the RetailHud ctor values (no production caller applies Preferences::LoadAndApply blocks 0 / 1
    // or reaches OptionControls), and no CityRender state pushes the MenuFX "Map" (GSInGameMenu is the
    // ApplicationWorld's), so Preferences::SampleAndSave runs only from the main menu there.
    std::optional<ApplicationHud> applicationHud;
    if (application) {
        applicationHud.emplace(*assets);
        application->bindHud(&applicationHud->hud);
    }
    // OG-332 / OG-345: the process's one libc lrand48 stream. Every CityRender (PlayerTest, the camera shake, the
    // pedestrian walk) and the ApplicationWorld (its RetailWorldSession and AIManager) borrow it. Application::Init
    // 0x2d56da..0x2d56ea seeds it once: srand48(device->getTimer()->getRealTime()), os::Timer::getRealTime's wall
    // clock (RetailWallClockTimer). The smokes inject a simulated device clock (RetailSimulatedClock, 0 ms at Init)
    // so their draws are reproducible.
    RetailRandom48 gameRandom48;
    if (application)
        retailApplicationSeedRandom48(gameRandom48, deviceClock);
    StateMachine previewMachine;
    StateMachine& machine = application ? application->stateMachine() : previewMachine;
    // OG-284b: GSLoading::draw 0x2e2d45 paints through the application's RetailApplicationLoadingScreen
    // (RetailApplication::loadingScreen, a world session's RetailWorldSessionOwners::loadingScreen). A
    // StateMachine::draw that completed one presents it: Application::_Draw's clear (setClearColor(SColor(255, 0,
    // 0, 0)), clearBuffers(3), 0x2d501e..0x2d5046) at GetScreenDimensions 0x2d483d, then the list's draw2DImage
    // calls (rasterize; ./splash.bsprite is authored for 568 x 320). _Draw's other layers (scene / HUD drawables,
    // ScriptManager::draw 0x2d509e, MenuManager::draw 0x2d50bc) are not composed with it. vulkan.cpp builds no
    // world session yet, so no StateMachine::draw here runs GSLoading until one calls enterLoading. OG-337:
    // rasterize paints through the driver's 2D quad path (GL_LINEAR under Application::Init's s_global_transform);
    // the frame is presented 1:1 (no second filter).
    // OG-288 (switch on): with the application's world session the whole Application::_Draw 0x2d4fe1 is composed
    // and presented every drawn frame: isDrawable, the black clear, ISceneManager update (0x2d5054; OG-358:
    // RetailWorldSessionBoundary::updateScene, whose root walk stops strictly), ISceneManager drawAll (Application
    // +0x68; OG-377: RetailSceneManager::drawAll, whose first unported row throws), StateMachine::draw (the scene drawables list +0xc; GSLoading's list rasterised),
    // then ApplicationWorld::drawOverlays (HUD drawables, StateMachine::draw2d, ScriptManager::draw, MenuManager::draw).
    // OG-385: the MenuRuntime (MenuManager::getInstance) is declared first so that it outlives the ApplicationWorld
    // that borrows it on every exit path; the quit sequence (quitApplication) releases both in Application::Quit's
    // order.
    std::unique_ptr<MenuRuntime> menu;
    std::unique_ptr<ApplicationWorld> applicationWorld;
    const auto drawState = [&] {
        if (!application) {
            machine.draw();
            return;
        }
        if (applicationWorld) {
            if (!machine.isDrawable()) return;
            const auto [width, height] = application->screenDimensions();
            Image frame{uint32_t(width), uint32_t(height),
                        std::vector<uint32_t>(size_t(uint32_t(width)) * uint32_t(height), 0xff000000u)};
            // 0x2d5048..0x2d5054: after the clear, the scene manager vt+0xc8 update(-123456.0f, false)
            // (CCustomSceneManager::update 0x2d7179) runs on every drawn frame, before the drawAll test (OG-358).
            auto& session = applicationWorld->session();
            session.boundary().updateScene(-123456.0f, false, session.virtualTimer());
            // 0x2d5058..: Application +0x68 set: the scene manager's vt+0xc4 drawAll(NULL) (CCustomSceneManager::drawAll
            // 0x2d87a9, OG-377) on the session's RetailSceneManager. Its driver rows land in the application's
            // RetailVideoDriverState; the first unported registration or render throws naming the original.
            if (application->drawAll())
                session.boundary().sceneManager().drawAll(session.boundary().sceneDrawAllHost());
            // OG-397: CColladaMeshSceneNode::render 0x2a2f5d's mesh draws (RetailVideoDriverMeshDraw, the city and actor
            // mesh nodes) have no Vulkan consumer in this (2D only) frame: a frame that recorded any stops here, after
            // its whole drawAll, instead of dropping them. The batch grid's and the OG-391 sky box / sun glow records
            // (also unconsumed here, OG-381 / OG-391) are counted in the stop.
            {
                const auto& driver = session.boundary().driver();
                if (!driver.meshDraws.empty())
                    throw std::logic_error(
                        "CCustomSceneManager::drawAll 0x2d87a9 (Application::_Draw 0x2d5058): its " +
                        std::to_string(driver.meshDraws.size()) + " CColladaMeshSceneNode::render 0x2a2f5d mesh draws "
                        "(and " + std::to_string(driver.batchDraws.size()) + " batch / " +
                        std::to_string(driver.vertexDraws.size()) + " vertex draws) on the session's video driver "
                        "have no Vulkan consumer on the switch-on path; their owner is the switch-on 3D frame "
                        "(OG-286 / OG-290).");
            }
            auto& loading = application->loadingScreen();
            const auto drawn = loading.completedDraws();
            machine.draw();
            if (loading.completedDraws() != drawn) loading.rasterize(frame, application->driver().orientation.ortho);
            applicationWorld->drawOverlays(frame);
            draw(frame, {frame.width, frame.height}, viewport, {{0, 0, 0, 0, frame.width, frame.height}}, nullptr);
            return;
        }
        auto& loading = application->loadingScreen();
        const auto drawn = loading.completedDraws();
        machine.draw();
        if (loading.completedDraws() == drawn) return;
        const auto [width, height] = application->screenDimensions();
        Image frame{uint32_t(width), uint32_t(height),
                    std::vector<uint32_t>(size_t(uint32_t(width)) * uint32_t(height), 0xff000000u)};
        loading.rasterize(frame, application->driver().orientation.ortho);
        draw(frame, {frame.width, frame.height}, viewport, {{0, 0, 0, 0, frame.width, frame.height}}, nullptr);
    };
    StartupFrame* logoFrame = nullptr;
    std::optional<MovieFrame> nextFrame;
    std::optional<MovieFrame> currentFrame;
    double movieTime = 0;
    unsigned displayedFrames = 0;
    bool introFinished = false;
    std::unique_ptr<CityRender> cityRender;
    // OG-385: Application::Quit 0x2d4cd0, the application's quit sequence at the end of the Win32 message loop (WM_QUIT;
    // the retail-session opening smoke runs it too, after its recorded frames, so the sequence is exercised),
    // in the original's order (llvm-objdump --mcpu=arm1136jf-s of the pinned libsanangeles.so):
    //   0x2d4cda GSLoading::isGameLoaded; when loaded and Mission::getState() != 4, SaveGame::SampleAndSave(
    //            GetDefaultFilename()) (0x2d4dfc..0x2d4e26). Documented gap: no native quit save (the retail-session
    //            world has no SaveGame::SampleAndSave owner yet), so quitting saves nothing.
    //   0x2d4ce6 Application::stopSoundThread 0x2d4440 (when +0x98: the sound thread stop, SoundManager::stopLowFpsMusic,
    //            +0x98 = 0) and 0x2d4cf4 UnRegisterForUpdate(SoundManager): documented gap, startSoundThread is not
    //            composed (ApplicationWorld::update, OG-290), so there is no thread to stop and no registration.
    //   0x2d4cfe AchievementManager::clear 0x345e54 (the achievement arrays): documented gap, the native
    //            RetailAchievementState is the world session's and is released with it below.
    //   0x2d4d0a..0x2d4d1a popState while the StateMachine is not empty, then 0x2d4d1c GS3DStuff::tearDown 0x2df418:
    //            ApplicationWorld::quit (~RetailWorldSession: the popState loop over the session's states, then the
    //            session's tearDown steps, WORLD_LOAD.md "GS3DStuff::tearDown order"). The legacy CityRender world
    //            (the switch off) is released at the same point.
    //   tearDown's application-level steps, in their relative order. Their owners are the application's, which outlive
    //   the session, so each runs after the session's remaining steps: the original runs 0x2df44a between
    //   ScriptManager::tearDown and the lightsNodes, so natively the session's steps from 0x2df44e to 0x2df50a run
    //   with the MenuRuntime still alive (documented order difference; the original's MenuManager has no MenuFX then):
    //   0x2df44a MenuManager::tearDown 0x2e6148 (the rental entries, MyMenuFX::ClearStates, the +0x1a4 widgets, delete
    //            MenuFX +0xbc, RenderFX::Finalize, the s_textures removeTexture loop): the MenuRuntime's destructor,
    //            after RetailApplication::bindMenu(nullptr) (MenuManager::getInstance is not reached after Quit).
    //   0x2df514 Map::clean 0x328b10 (driver removeTexture(+0), +0 = NULL), 0x2df518 CarSounds::Clean 0x35020c
    //            (SoundFade::Clean, CarSounds::UnregisterCallbacks), 0x2df522 SoundManager::clear 0x352750 (delete the
    //            SoundManager, s_instance = NULL): RetailAudio, the ApplicationWorld's own owner, released by its
    //            destruction (its RetailCarSounds / CarSounds callbacks and its media output, in RetailAudio's member
    //            order rather than as two separate calls). OG-398: the Map is the application RetailHud's
    //            (RetailHud::map(), ApplicationHud): Map::setMap's texture load is not composed, the RetailMapState
    //            holds only the texture's size, so there is no driver texture to remove; it ends with presentImages.
    //   0x2d4d20.. the Application owners (+0x3c .. +0x38, Vehicle::UnRegisterCarSoundsCallbacks 0x308398, the device
    //            +0x24, FileManager::Destroy): presentImages' remaining locals (RetailApplication, the touch screen,
    //            the resource file system, the Vulkan device) as the function returns.
    //   OG-398: the application's bindings into the menu runtime (bindMenu, bindSoundManager, bindPreferences) end
    //   before it dies on every path: the default path moved the runtime into cityRender (CityRender::menu).
    const auto quitApplication = [&] {
        if (applicationWorld) applicationWorld->quit();
        if (application) {
            application->bindMenu(nullptr, nullptr);
            application->bindSoundManager(nullptr);
        }
        if (menu) menu->bindPreferences(nullptr); // OG-395
        if (cityRender && cityRender->menu) cityRender->menu->bindPreferences(nullptr);
        cityRender.reset();
        menu.reset(); // MenuManager::tearDown 0x2e6148
        applicationWorld.reset(); // Map::clean 0x328b10, CarSounds::Clean 0x35020c, SoundManager::clear 0x352750
        if (application) application->bindHud(nullptr);
    };

    double nextMenuFrame = 0;
    std::optional<double> fadeTime;
    size_t shownFadeFrame = 0;
    const auto showSplash = [&] {
        machine._switchState(new StartupFrame(drawImage));
        drawState();
    };
    const auto showMovieFrame = [&] {
        const auto& pixels = currentFrame->image;
        const double scale = std::min(double(viewport.extent.width) / pixels.width,
                                      double(viewport.extent.height) / pixels.height);
        const auto width = std::max(1u, uint32_t(pixels.width * scale));
        const auto height = std::max(1u, uint32_t(pixels.height * scale));
        const VkRect2D area{{int32_t((viewport.extent.width - width) / 2),
                             int32_t((viewport.extent.height - height) / 2)}, {width, height}};
        const VkClearColorValue black{{0.f, 0.f, 0.f, 1.f}};
        draw(pixels, {pixels.width, pixels.height}, area, {{0, 0, 0, 0, pixels.width, pixels.height}}, &black);
        if (++displayedFrames == 1)
            std::cout << "Presented first intro.mp4 frame through Vulkan.\n" << std::flush;
    };
    if (logo) {
        if (!application)
            throw std::logic_error("Application::LogoDraw 0x2d4a6c runs after Application::Init: no application.");
        logoFrame = new StartupFrame([&] {
            // OG-337: LogoDraw's white clear and PaintFrame through the driver's 2D quad path under the
            // application's s_global_transform, presented 1:1.
            const auto frame = rasterStartupLogo(*logo, canvas.width, canvas.height, application->spriteGlobals(),
                                                 application->driver().orientation.ortho);
            draw(frame, canvas, viewport, {{0, 0, 0, 0, frame.width, frame.height}}, nullptr);
            std::cout << "Presented Gameloft startup sprite.\n" << std::flush;
        }, logoDuration);
        machine._switchState(logoFrame);
    } else {
        machine._switchState(new StartupFrame(drawImage));
    }
    drawState();
    // OG-284 (switch on): Application::Update over the application's world session. Application::_Update takes the
    // device clock's int milliseconds (the fraction is carried to the next frame), runs ApplicationWorld::update
    // (StateMachine::update, MenuManager::update), and Application::_Draw's StateMachine::draw (drawState) is
    // skipped on the update whose top state changed. Application::Update 0x2d515c / 0x2d5168 compares the
    // StateMachine's top state pointer around _Update; the decompiled StateMachine keeps its stack private, so the
    // skip covers only the change the session reports (GSLoading -> GS3DStuff). A GS* menu push / pop on the
    // application StateMachine still draws on its change frame (documented gap until StateMachine exposes the top).
    double applicationClock = 0;
    const auto updateWorld = [&](double milliseconds) {
        if (!smokeTest) touch->pollGamepad(window);
        applicationClock += milliseconds;
        const auto elapsed = static_cast<int32_t>(applicationClock);
        applicationClock -= elapsed;
        if (!applicationWorld->update(elapsed)) drawState();
        return false;
    };
    const auto update = [&](double milliseconds, bool scriptedPress = false) {
        if (applicationWorld) return updateWorld(milliseconds);
        machine.update(milliseconds);
        if (cityRender) {
            if (!smokeTest) touch->pollGamepad(window);
            auto& playback = cityRender->playback;
            if (cityRender->hummerRemovalReady) {
                playback.vehicle.reset();
                playback.postLcVehicleActive = false;
                cityRender->hummerRemovalReady = false;
                cityRender->hummerRemovalPending = false;
            }
            const auto previous = playback.elapsedMs;
            const auto now = std::chrono::steady_clock::now();
            const auto delta = openingSmokeTest ? milliseconds :
                std::chrono::duration<double, std::milli>(now - cityRender->lastTick).count();
            cityRender->lastTick = now;
            // OG-148: one GS3DStuff::update; its CameraManager::update runs in this frame's
            // presentCity, after the player, vehicle and script updates below.
            cityRender->cameraUpdating = true;
            cityRender->cameraElapsedMs += delta;
            const bool pressed = touch->takePress() || scriptedPress;
            bool skip = touch->takeCutsceneSkip();
            const bool interact = touch->takeVehiclePress();
            using RepairShop = CityRender::RepairShop;
            if (cityRender->repairShop == RepairShop::confirm || cityRender->repairShop == RepairShop::repairing) {
                const auto navigation = touch->takeMenuNavigation();
                touch->clearMenuPointerEvents();
                if (cityRender->repairShop == RepairShop::confirm) {
                    if (navigation.back || skip) {
                        activateCarDelivery(*cityRender);
                        touch->stopMenuPointer();
                    } else if (navigation.accept) {
                        playback.playerCash -= cityRender->repairQuote;
                        if (cityRender->achievements)
                            cityRender->achievements->recordRepair(cityRender->repairQuote);
                        cityRender->repairElapsedMs = 0;
                        cityRender->repairShop = RepairShop::repairing;
                    }
                } else {
                    const auto before = cityRender->repairElapsedMs;
                    cityRender->repairElapsedMs += delta;
                    if (before <= 250 && cityRender->repairElapsedMs > 250) {
                        auto& car = *playback.vehicle;
                        car.health = car.maxHealth;
                        car.destroyedMs = 0;
                        car.frontDeformation = 0;
                        car.rearDeformation = 0;
                    }
                    if (cityRender->repairElapsedMs > 1500) {
                        activateCarDelivery(*cityRender);
                        touch->stopMenuPointer();
                    }
                }
                presentCity(*cityRender, info.imageExtent);
                return false;
            }
            if (cityRender->weaponShopOpen) {
                const auto navigation = touch->takeMenuNavigation();
                touch->clearMenuPointerEvents();
                if (cityRender->weaponShopPurchaseDenied) {
                    if (navigation.accept || navigation.back)
                        cityRender->weaponShopPurchaseDenied = false;
                } else if (cityRender->weaponShopConfirmPurchase) {
                    if (navigation.back || navigation.accept) cityRender->weaponShopConfirmPurchase = false;
                    if (navigation.accept && !navigation.back) {
                        const auto selected = cityRender->weaponShopSelection;
                        const auto price = cityRender->weaponShopServicePrices[selected];
                        cityRender->weaponShopPurchaseDenied =
                            !playback.buyShopService(selected == 0 ? CityShopService::health : CityShopService::vest, price);
                        if (!cityRender->weaponShopPurchaseDenied && cityRender->achievements)
                            cityRender->achievements->recordCashSpent(static_cast<int32_t>(price));
                    }
                } else if (navigation.back || interact || skip) {
                    cityRender->weaponShopOpen = false;
                    cityRender->weaponShopSelection = 0;
                    touch->stopMenuPointer();
                } else {
                    if (navigation.step != 0) cityRender->weaponShopSelection = 1 - cityRender->weaponShopSelection;
                    if (navigation.accept) cityRender->weaponShopConfirmPurchase = true;
                }
                touch->takeTargetLockPress();
                touch->takePunchPress();
                touch->takeRadioStep();
                touch->takeCameraDrag();
                touch->takeCameraTaps();
                touch->takeCameraRecenter();
                presentCity(*cityRender, info.imageExtent);
                return false;
            }
            // OG-324: PlayerTest::Update 0x304ec9's floor (GetHeight 0x3053bc) precedes ScriptManager::update,
            // so a MoveTo(Player) teleport reaches the ground in the next game frame.
            playback.updatePlayerFloor(cityRender->terrain);
            // OG-147: ScriptManager::update's Mission, intro animation and Revive statements, one
            // call per retail game update; the title card is Mission states 1-3.
            const bool titleEnded = stepCityMission(*cityRender, delta, pressed);
            if (titleEnded && cityRender->missionTitleIndex != 0) {
                // The script after the blocking MissionStart: the mission's opening cinematic and
                // its vehicle, while Mission state 3 fades the screen back in.
                const auto& next = *cityRender->opening.payphone->postFight.nextCheckpoint;
                if (cityRender->missionTitleIndex == 12) {
                    cityRender->activeMissionCinematic = &next.script36Intro;
                } else if (cityRender->missionTitleIndex == 11) {
                    // Script 33 runs MoveTo(Marker_Pedro_C3M1_01A, Player) (PlayerTest::teleportTo) right
                    // after MissionStart and before it enables aLincoln_00: a player who arrived seated
                    // leaves that car before the Lincoln replaces the production vehicle.
                    cityRender->missionCommands.frame(&next.script33Intro, 0);
                    for (const auto& cue : next.script33Intro.placements)
                        if (cue.timeMs == 0 && cue.playerTeleport && cityRender->missionCommands.first(cue))
                            teleportCityPlayer(*cityRender, cue, false);
                    const auto& actor = bindMissionVehicle(*cityRender, "aLincoln_00",
                        cityRender->lincolnGeometry, cityRender->lincolnFootprint, next.lincolnSeated, next.lincolnClips);
                    const auto staged = cityStagedVehiclePose(next.script33Intro, actor.name, cityRender->terrain, 0);
                    if (!staged || !playback.spawnVehicle(actor, cityRender->terrain, staged->position, staged->yaw))
                        throw std::runtime_error("Missing Script 33 Lincoln placement.");
                    playback.nextMissionVehicleActive = playback.postLcVehicleActive = true;
                    cityRender->activeMissionCinematic = &next.script33Intro;
                } else if (cityRender->missionTitleIndex == 9 || cityRender->missionTitleIndex == 10) {
                    const auto& scene = cityRender->missionTitleIndex == 10 ? next.script20Intro : next.script19Intro;
                    const auto& actor = bindMissionVehicle(*cityRender, next.postBasketballVehicle,
                        cityRender->postBasketballVehicleGeometry, cityRender->postBasketballVehicleFootprint,
                        next.postBasketballVehicleSeated, next.postBasketballVehicleClips);
                    const auto staged = cityStagedVehiclePose(scene, actor.name, cityRender->terrain, 0);
                    if (!staged || !playback.spawnVehicle(actor, cityRender->terrain, staged->position, staged->yaw))
                        throw std::runtime_error("Missing Script 19 cinematic vehicle placement.");
                    playback.nextMissionVehicleActive = playback.postLcVehicleActive = true;
                    cityRender->activeMissionCinematic = &scene;
                } else if (cityRender->missionTitleIndex == 8) {
                    cityRender->activeMissionCinematic = &next.vanMissionIntro;
                } else if (cityRender->missionTitleIndex == 7) {
                    cityRender->activeMissionCinematic = &next.elToroIntro;
                } else if (cityRender->missionTitleIndex == 6) {
                    cityRender->activeMissionCinematic = &next.postBasketballIntro;
                } else if (cityRender->missionTitleIndex == 5) {
                    cityRender->activeMissionCinematic = &next.brawlNextIntro;
                } else if (cityRender->missionTitleIndex >= 3) {
                    const auto& scene = cityRender->missionTitleIndex == 4 ? next.cooperNextIntro : next.locoNextIntro;
                    cityRender->activeMissionCinematic = &scene;
                    cityRender->hummerRemovalPending = cityRender->hummerRemovalReady = false;
                    cityRender->locoCooper.reset();
                    cityRender->cooperRemovalPending = false;
                    const auto& actor = bindHummerGeometry(*cityRender);
                    const auto placement = std::find_if(scene.placements.begin(), scene.placements.end(),
                        [&](const auto& cue) {
                            return cue.visible && cue.actor == next.targetVehicle;
                        });
                    if (placement == scene.placements.end() ||
                        !playback.spawnVehicle(actor, cityRender->terrain, placement->position,
                                               placement->rotationDegrees[2]))
                        throw std::runtime_error("Missing retail mission Hummer placement.");
                    playback.postLcVehicleActive = true;
                } else cityRender->activeMissionCinematic =
                    cityRender->missionTitleIndex == 2 ? &next.postLcIntro : &next.cinematic;
                cityRender->postFightCinematic.emplace();
            }
            if (cityRender->payphoneRevealMs) {
                *cityRender->payphoneRevealMs += delta;
                if (*cityRender->payphoneRevealMs >= cityRender->opening.payphone->gameplayFadeMs)
                    cityRender->payphoneRevealMs.reset();
            }
            if (cityRender->script19FightFadeMs) {
                *cityRender->script19FightFadeMs += delta;
                if (*cityRender->script19FightFadeMs >=
                    cityRender->opening.payphone->postFight.nextCheckpoint->script19SecondFightFadeMs)
                    cityRender->script19FightFadeMs.reset();
            }
            if (cityRender->payphoneGameplayMs) *cityRender->payphoneGameplayMs += delta;
            if (cityRender->returnToLcFadeMs) {
                const auto& mission = *cityRender->opening.payphone->postFight.nextCheckpoint;
                // OG-178: script 18 151-161: WaitCheckpointCar, FadeOut 200, Wait, StopObject(aHummer_00)
                // (no exit), MissionClearConditions, cinematic start, and MoveTo(Marker_c2m1LC, Player):
                // the closing scene's teleport takes the player out (teleportCityPlayer).
                const auto stopMs = double(mission.returnToLcFadeMs) + mission.returnToLcWaitMs;
                const auto previousFade = *cityRender->returnToLcFadeMs;
                *cityRender->returnToLcFadeMs += delta;
                if (previousFade < stopMs && *cityRender->returnToLcFadeMs >= stopMs)
                    stopCityObject(*cityRender, mission.targetVehicle);
            }
            if (cityRender->nextMissionFadeMs) {
                *cityRender->nextMissionFadeMs += delta;
                const auto fadeMs = nextMissionFadeDuration(*cityRender);
                if (*cityRender->nextMissionFadeMs >= fadeMs) {
                    cityRender->nextMissionFadeMs.reset();
                    beginMissionTitle(*cityRender);
                }
            }
            const auto playCue = [&](const CityAudioCue& cue) {
                if (!cityRender->audio) return;
                try {
                    if (cue.action == CityAudioAction::playPriorityLoop && cityRender->radio)
                        cityRender->radio->stop();
                    cityRender->audio->playScriptCue(cue);
                } catch (const std::runtime_error& error) {
                    std::cerr << error.what() << '\n';
                }
            };
            if (cityRender->startup) {
                const auto& opening = cityRender->opening;
                for (const auto& event : touch->menuPointerEvents()) {
                    if (event.motion) continue;
                    const bool hit = cityRender->startup->canSkip() && event.x >= skipLeft && event.x < 480 &&
                        event.y >= 0 && event.y < skipHeight;
                    if (event.down) cityRender->skipArmed = hit;
                    else skip |= std::exchange(cityRender->skipArmed, false) && hit;
                }
                touch->clearMenuPointerEvents();
                if (cityRender->startup->advance(opening, delta, playCue, skip)) {
                    playback.elapsedMs = opening.handoffMs;
                    if (opening.missionTitle) {
                        if (cityRender->startup->beginMission(opening.nextScript) != opening.missionTitle->id)
                            throw std::runtime_error("Opening script selected a different mission title.");
                        beginMissionTitle(*cityRender);
                    }
                    // OG-148: the handoff frame's camera commands still reach CameraManager.
                    cityRender->startupCameraCommands = cityRender->startup->takeCameraCommands();
                    cityRender->startup.reset();
                    touch->stopMenuPointer();
                }
            } else if (missionTitleActive(*cityRender)) {
                // Mission states 1 and 2: the blocking MissionStart holds the opening playback.
            } else if (playback.missionFailure) {
                const auto& opening = cityRender->opening;
                const bool animationFinished = cityRender->failureAnimationFinished(playback.failureElapsedMs + delta);
                bindCityMission(*cityRender);
                if (playback.acknowledgeFailure(opening, delta, pressed, animationFinished, cityRender->mission,
                                                *cityRender->missionHost)) {
                    // OG-147: GSFailure::update 0x2e20dd on the press. A dead or busted player gets
                    // ScriptManager::respawnFromBustedOrDie(unknown424) 0x33e7ed (a new Revive) unless
                    // achievement 3 is complete and 4 is not, then PlayerTest::Respawn; popState
                    // resumes the ScriptManager that GSFailure::ctor paused.
                    if (cityRender->playerDeathFailure) {
                        const auto& achievements = cityRender->achievements;
                        if (!achievements || !achievements->completed(3) || achievements->completed(4)) {
                            cityRender->revive.reset();
                            cityRender->revive.emplace(*cityRender->reviveHost, cityRender->scriptMissionText, false);
                        }
                        // GSFailure::update's PlayerTest::Respawn (0x2e226a): Factions::init (0x304ba0).
                        cityRender->factions.init();
                        cityRender->playerDeathFailure = false;
                    }
                    cityRender->missionManager.resume();
                    if (cityRender->audio) cityRender->audio->stopAll();
                    cityRender->fireSoundActive = false;
                    if (cityRender->missionTitleIndex >= 4) {
                        cityRender->basketballTutorialVisible = false;
                        cityRender->basketballRouteScript.reset();
                        cityRender->basketballMarker.reset();
                        cityRender->postBasketballRouteScript.reset();
                        cityRender->postBasketballMarker.reset();
                        cityRender->postBasketballVehicleScript.reset();
                        cityRender->postBasketballEscapeScript.reset();
                        cityRender->missionCarDriveScript.reset();
                        cityRender->missionCarDriveMarker.reset();
                        playback.script33Race.reset();
                        cityRender->script36Travel = false;
                        cityRender->script36PickupScript.reset();
                        cityRender->script36SecondFight = false;
                        cityRender->script20RetreatScript.reset();
                        cityRender->script19FightObjectiveActive = false;
                        cityRender->script19FightFadeMs.reset();
                        cityRender->script19ReturnMarker.reset();
                        cityRender->elToroDestinationScript.reset();
                        cityRender->elToroDestinationMarker.reset();
                        cityRender->elToroDriveScript.reset();
                        cityRender->elToroDriveMarker.reset();
                        cityRender->vanAcquisitionScript.reset();
                        cityRender->vanDriveScript.reset();
                        cityRender->vanDriveMarker.reset();
                        cityRender->vanDriveLeg = 0;
                        cityRender->vanPoliceWaitScript.reset();
                        cityRender->vanPoliceEscapeScript.reset();
                        {
                            // OG-162: the native retry reset keeps the production host binding and
                            // the static WantedLevelManager::s_bTutoWantedLevel.
                            const bool tutorialShown = cityRender->wanted.manager().tutorialShown;
                            cityRender->wanted = {};
                            cityRender->wanted.bindHost(cityRender->wantedHost.get());
                            cityRender->wanted.manager().tutorialShown = tutorialShown;
                        }
                        cityRender->vanReentryScript.reset();
                        cityRender->vanProtectionScript.reset();
                        cityRender->vanHandshakeScript.reset();
                        cityRender->deliveryScript.reset();
                        cityRender->deliveryMarker.reset();
                        cityRender->repairDriveScript.reset();
                        cityRender->repairDriveMarker.reset();
                        cityRender->repairTutorialVisible = false;
                        cityRender->repairShop = CityRender::RepairShop::inactive;
                        cityRender->repairShopMarker.reset();
                        cityRender->taggedFightScript.reset();
                        cityRender->taggedFightNextScene = nullptr;
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        playback.playerPunchMs.reset();
                        cityRender->pendingHummerCinematic = nullptr;
                        cityRender->hummerArrivalFadeMs.reset();
                        cityRender->hummerRouteScript.reset();
                        cityRender->hummerRouteMarker.reset();
                        playback.postLcVehicleActive = false;
                        activatePostLcCheckpoint(*cityRender);
                    } else if (cityRender->locoGuardScript) {
                        cityRender->locoGuardScript.reset();
                        cityRender->locoGuardMarked = false; // the rewind's showHighlight(-1) of WaitKilled's action
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        playback.playerPunchMs.reset();
                        playback.postLcVehicleActive = false;
                        activatePostLcCheckpoint(*cityRender);
                    } else if (cityRender->postLcIntroFinished) activatePostLcDrive(*cityRender);
                    else if (playback.nextMissionVehicleActive) activateNextMissionVehicle(*cityRender);
                    else {
                        cityRender->nextAudio = std::lower_bound(opening.audio.begin(), opening.audio.end(), opening.handoffMs,
                            [](const CityAudioCue& cue, uint32_t time) { return cue.timeMs < time; }) - opening.audio.begin();
                        // The rewound opening script runs its MissionStart again at the handoff.
                        if (opening.missionTitle) {
                            cityRender->missionTitleIndex = 0;
                            beginMissionTitle(*cityRender);
                        }
                    }
                    cityRender->restoreVehicleGeometry = !cityRender->vehicleVertices.empty();
                    cityRender->lastMinimapTarget.reset();
                    for (auto& effect : cityRender->vehicleEffects) {
                        effect.elapsedMs = 0;
                        resetVehicleEffect(effect);
                    }
                }
            } else playback.advance(cityRender->opening, delta, pressed);
            if (cityRender->audio && !missionTitleActive(*cityRender)) {
                const auto& cues = cityRender->opening.audio;
                while (cityRender->nextAudio < cues.size() &&
                       cues[cityRender->nextAudio].timeMs <= playback.elapsedMs) {
                    playCue(cues[cityRender->nextAudio++]);
                }
                try {
                    cityRender->audio->update();
                } catch (const std::runtime_error& error) {
                    std::cerr << error.what() << '\n';
                }
            }
            const bool lockPressed = touch->takeTargetLockPress();
            const bool punchPressed = touch->takePunchPress();
            const int radioStep = touch->takeRadioStep();
            const auto cameraDrag = touch->takeCameraDrag();
            const auto cameraTaps = touch->takeCameraTaps();
            const bool recenterCamera = touch->takeCameraRecenter();
            const auto movement = cityRender->opening.movementMs;
            // OG-176: script 17's payphone checkpoint is followed by StopObject(Player) (99, no exit),
            // HideTutorial and the cinematic's own FadeOut, so the cinematic starts with the player
            // seated; its MoveTo(Marker_C2M0_CAR_P, Player) is the exit (PlayerTest::teleportTo).
            if (playback.payphoneReached && !(playback.vehicle && playback.vehicle->doorAction) &&
                !cityRender->payphoneCinematic && !cityRender->payphoneGameplayMs) {
                cityRender->payphoneCinematic.emplace();
                cityRender->payphoneTeleports = {};
            }
            const bool cinematic = cityRender->payphoneCinematic.has_value();
            const auto payphoneBefore = cinematic ? cityRender->payphoneCinematic->elapsedMs() : 0.;
            const bool payphoneFinished = cinematic && cityRender->payphoneCinematic->advance(
                *cityRender->opening.payphone, delta, pressed, playCue);
            if (cinematic) {
                const auto elapsed = cityRender->payphoneCinematic->elapsedMs();
                cityRender->payphoneTeleports.frame(&*cityRender->opening.payphone, elapsed);
                for (const auto& cue : cityRender->opening.payphone->cinematicPlacements)
                    if (cue.playerTeleport && payphoneBefore <= cue.timeMs && elapsed >= cue.timeMs &&
                        cityRender->payphoneTeleports.first(cue))
                        teleportCityPlayer(*cityRender, cue, true); // script 17: 57 cinematic start, 63 MoveTo
            }
            if (payphoneFinished) {
                const auto& route = *cityRender->opening.payphone;
                if (const auto* placement = cityPayphonePlacement(route, "Player", route.cinematicDurationMs);
                    placement && placement->visible && !placement->playerTeleport) {
                    // OG-179: a final MoveTo(Player) placement was applied by teleportTo at its time.
                    playback.player = CityPlayerPose{placement->position, placement->rotationDegrees[2]};
                    if (const auto ground = cityRender->terrain.groundContact(placement->position)) {
                        playback.player->position[2] = ground->height;
                        playback.player->groundTriangle = ground->triangle;
                    }
                }
                cityRender->payphoneCinematic.reset();
                cityRender->payphoneGameplayMs = route.cinematicDurationMs;
                if (route.gameplayFadeMs) cityRender->payphoneRevealMs = 0;
                const CityScriptCommand lock{108, route.lockCommandPayload};
                cityRender->payphoneLockTarget = cityPayphonePlacement(route,
                    decodeCityWaitForLock(lock), route.cinematicDurationMs);
                if (cityRender->payphoneLockTarget) {
                    auto& script = cityRender->payphoneLockScript.emplace(
                        CityScriptProgram{{lock, {29, route.attackCommandPayload}, {87, route.killedCommandPayload},
                                           {23, route.disableCommandPayload}}});
                    script.unlock(0, 0, 0);
                }
            }
            if (cityRender->payphoneLockTarget && !cityRender->payphoneRevealMs) {
                if (lockPressed && playback.playerHealth > 0 && !(playback.vehicle && playback.vehicle->occupied))
                    cityRender->payphoneTargetLocked = !cityRender->payphoneTargetLocked;
                if (cityRender->payphoneLockScript) {
                    RetailMissionHooks mission;
                    bindMissionLifecycle(*cityRender, mission); // OG-147: ScriptManager's mission wrappers run Mission
                    mission.actorLocked = [&](std::string_view) { return cityRender->payphoneTargetLocked; };
                    mission.actorKilled = [&](std::string_view target) {
                        return target == cityRender->payphoneLockTarget->actor && playback.payphoneOpponentHealth == 0;
                    };
                    mission.clearKilledTarget = [&](std::string_view) {
                        cityRender->payphoneLockMarker = nullptr;
                        cityRender->payphoneTargetLocked = false;
                        cityRender->payphoneLockTarget = nullptr;
                    };
                    mission.actorAttack = [&](const CityActorAttack& attack) { playback.payphoneAttack = attack; };
                    mission.disableActor = [&](std::string_view actor, bool immediate) {
                        if (!playback.payphoneAttack || actor != playback.payphoneAttack->attacker) return;
                        playback.payphoneDisablePending = !immediate;
                        playback.payphoneOpponentDisabled = immediate;
                    };
                    mission.markLockTarget = [&](std::string_view, bool marked) {
                        cityRender->payphoneLockMarker = marked ? cityRender->payphoneLockTarget : nullptr;
                    };
                    auto& script = *cityRender->payphoneLockScript;
                    RetailTravelHooks scriptWorld;
                    bindRetailScriptWorld(*cityRender, scriptWorld);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {},
                                   false, &scriptWorld, playCue, &mission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->payphoneLockScript.reset();
                        cityRender->activeMissionCinematic = &cityRender->opening.payphone->postFight;
                        cityRender->postFightCinematic.emplace();
                    }
                }
            }
            const bool pendingBriefing = cityRender->pendingHummerCinematic && cityRender->opening.payphone &&
                cityRender->opening.payphone->postFight.nextCheckpoint &&
                cityRender->pendingHummerCinematic ==
                    &cityRender->opening.payphone->postFight.nextCheckpoint->postBasketballBriefing;
            const auto* pendingRoute = cityRender->pendingHummerCinematic &&
                cityRender->opening.payphone && cityRender->opening.payphone->postFight.nextCheckpoint
                ? &*cityRender->opening.payphone->postFight.nextCheckpoint : nullptr;
            const bool pendingScript19Arrival = pendingRoute &&
                cityRender->pendingHummerCinematic == &pendingRoute->script19Arrival;
            const bool pendingScript19Interlude = pendingRoute &&
                cityRender->pendingHummerCinematic == &pendingRoute->script19Interlude;
            const bool pendingScript20Arrival = pendingRoute &&
                cityRender->pendingHummerCinematic == &pendingRoute->script20Arrival;
            const bool pendingScript33Race = pendingRoute &&
                cityRender->pendingHummerCinematic == &pendingRoute->script33RaceIntro;
            const bool pendingScript32 = pendingRoute &&
                cityRender->pendingHummerCinematic == &pendingRoute->script32Intro;
            // OG-178: these scenes open with a FadeOut (and script 19's Wait) the script runs before
            // the cinematic. None of them leaves the car there:
            // - script 29 93-95 (briefing): cinematic start, FadeOut 200, StopObject(Player);
            // - script 19 30-33 (arrival): FadeOut 300, Wait 200, StopObject(Player), cinematic start;
            // - script 19 61-63 (interlude): FadeOut 250, StopObject(Player), cinematic start;
            // - script 20 31-33 (arrival): FadeOut 500, cinematic start, MoveTo(Marker_C2M11P01, Player);
            // - script 32 2-3 (intro): FadeOut 500, MoveTo(Marker_Pedro_C3M0_01A, Player).
            // The StopObject runs when the fade (and wait) ends; the MoveTo is the scene's teleport
            // (teleportCityPlayer).
            const bool fadeBeforeScene = pendingBriefing || pendingScript19Arrival || pendingScript19Interlude ||
                pendingScript20Arrival || pendingScript32;
            if (fadeBeforeScene && !playback.missionFailure) {
                auto& fade = cityRender->hummerArrivalFadeMs;
                const auto previous = fade.value_or(0);
                fade = previous + delta;
                const auto wait = pendingScript19Arrival ? pendingRoute->script19ArrivalWaitMs : 0;
                const auto stopAt = double(hummerArrivalFadeDuration(*cityRender)) + wait;
                // OG-180: the briefing and the script 19 arrival and interlude stop the Player in their
                // entrance (CityMissionCinematic::entrance); script 20's arrival and script 32's intro do not.
                if (previous < stopAt && *fade >= stopAt)
                    stopSeatedPlayerBefore(*cityRender, cityRender->pendingHummerCinematic);
            }
            const bool pendingVanClosing = pendingRoute && cityRender->pendingHummerCinematic == &pendingRoute->vanClosing;
            const bool pendingScript19Closing = pendingRoute &&
                cityRender->pendingHummerCinematic == &pendingRoute->script19Closing;
            // OG-178: no retail script exits the car before a mission cinematic. ActorGetOut (39) of the
            // Player occurs only in scripts 5, 53, 59, 62 and 64, which this route does not run; the
            // StopObject (99) before a scene stops the car, and the only exit is the scene's own
            // MoveTo(Player) to a marker (PlayerTest::teleportTo, teleportCityPlayer). Every pending
            // scene therefore starts with the player where they are, seated or on foot; it waits only
            // for an entry or exit animation the player started.
            if (cityRender->pendingHummerCinematic && !playback.missionFailure && !playback.scriptedVehicleExit &&
                !(playback.vehicle && playback.vehicle->doorAction)) {
                bool fadeComplete = true;
                if (const auto duration = hummerArrivalFadeDuration(*cityRender)) {
                    auto& fade = cityRender->hummerArrivalFadeMs;
                    if (!fade) fade = 0;
                    else if (!fadeBeforeScene) *fade += delta;
                    const auto wait = pendingScript19Arrival ? pendingRoute->script19ArrivalWaitMs : 0;
                    const auto closingWait = pendingScript19Closing ? pendingRoute->script19ClosingWaitMs : 0;
                    fadeComplete = *fade >= double(duration) + wait + closingWait;
                }
                if (const auto& lcFade = cityRender->returnToLcFadeMs) {
                    // Script 18 152-156: FadeOut, Wait, StopObject(aHummer_00), MissionClearConditions,
                    // cinematic start.
                    const auto& mission = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    fadeComplete = fadeComplete && *lcFade >= double(mission.returnToLcFadeMs) + mission.returnToLcWaitMs;
                }
                if (fadeComplete) {
                    if (cityRender->returnToLcFadeMs) {
                        cityRender->returnToLcFadeMs.reset();
                        clearCityMissionConditions(*cityRender);
                    }
                    cityRender->hummerArrivalFadeMs.reset();
                    cityRender->activeMissionCinematic = std::exchange(cityRender->pendingHummerCinematic, nullptr);
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    if (cityRender->activeMissionCinematic == &route.elToroClosing || pendingVanClosing ||
                        pendingScript19Closing)
                        clearCityMissionConditions(*cityRender);
                    if (pendingScript19Closing) {
                        playback.vehicle.reset();
                        playback.postLcVehicleActive = false;
                    }
                    if (cityRender->activeMissionCinematic == &route.cooperNextArrival && playback.vehicle) {
                        auto& vehicle = *playback.vehicle;
                        const auto& checkpoint = *route.cooperNextDriveCheckpoint;
                        vehicle.position = checkpoint.position;
                        vehicle.yaw = checkpoint.rotationDegrees[2];
                        vehicle.speed = 0;
                        vehicle.groundTriangle.reset();
                    }
                    if (cityRender->activeMissionCinematic == &route.script36Debrief) {
                        auto& scene = cityRender->script36Debrief.emplace(route.script36Debrief);
                        const auto& juan = playback.locoOpponents.at("Juan_00").pose;
                        for (auto& cue : scene.placements) {
                            const auto& pose = cue.actor == "Player" ? *playback.player : juan;
                            cue.position = pose.position;
                            cue.rotationDegrees[2] = pose.yaw;
                        }
                        for (auto& motion : scene.motions) {
                            auto& travel = motion.travel;
                            const auto distance = std::hypot(travel.to[0] - travel.from[0], travel.to[1] - travel.from[1]);
                            const auto speed = distance > 0 && travel.durationMs
                                ? distance / travel.durationMs : cityRender->opening.walkSpeed / 1000.f;
                            const auto& actor = travel.actor == "Player" ? *playback.player : juan;
                            travel.from = actor.position;
                            for (const auto& prior : scene.motions) {
                                if (&prior == &motion) break;
                                if (prior.travel.actor == travel.actor)
                                    travel.from = cityCinematicTravelPosition(prior.travel, travel.startMs);
                            }
                            if (!travel.targetActor.empty())
                                travel.to = travel.targetActor == "Player" ? playback.player->position : juan.position;
                            travel.durationMs = static_cast<uint32_t>(std::ceil(
                                std::hypot(travel.to[0] - travel.from[0], travel.to[1] - travel.from[1]) / speed));
                        }
                        cityRender->missionCaptionBases[&scene] = cityRender->missionCaptionBases.at(&route.script36Debrief);
                        cityRender->activeMissionCinematic = &scene;
                    }
                    if (pendingScript33Race && playback.vehicle) {
                        auto& lincoln = *playback.vehicle;
                        const auto& scene = route.script33RaceIntro;
                        const auto staged = cityStagedVehiclePose(scene, "aLincoln_00", cityRender->terrain, scene.durationMs);
                        if (!staged) throw std::runtime_error("Missing Script 33 Lincoln race-grid placement.");
                        lincoln.position = staged->position;
                        lincoln.yaw = staged->yaw;
                        lincoln.speed = 0;
                        lincoln.groundTriangle = staged->groundTriangle;
                    }
                    if (cityRender->activeMissionCinematic == &route.script33Intro ||
                        cityRender->activeMissionCinematic == &route.script36Intro) {
                        cityRender->missionTitleIndex = cityRender->activeMissionCinematic == &route.script36Intro ? 12 : 11;
                        cityRender->activeMissionCinematic = nullptr;
                        beginMissionTitle(*cityRender);
                    } else {
                        cityRender->postFightCinematic.emplace();
                    }
                }
            }
            // OG-291: script 26 32-35: WaitKilled(LocoGuard_00), Wait 500, StopObject(Player), cinematic
            // start. The guard script (locoGuardCommands 87, 57, 99) runs the StopObject itself through
            // the VM's travel.stopObject when its Wait ends, and the cinematic start follows in the same
            // command run: the scene starts with the player where they are, seated or on foot (no
            // occupancy gate). Like every pending scene (OG-178) it waits only for an entry or exit
            // animation the player started.
            if (cityRender->locoCooperPending && !playback.scriptedVehicleExit &&
                !(playback.vehicle && playback.vehicle->doorAction)) {
                cityRender->locoCooperPending = false;
                cityRender->activeMissionCinematic = &cityRender->opening.payphone->postFight.nextCheckpoint->locoCooperIntro;
                cityRender->postFightCinematic.emplace();
            }
            const bool postFight = cityRender->postFightCinematic.has_value();
            if (postFight) {
                const auto& handoff = cityRender->opening.payphone->postFight;
                const auto& scene = *cityRender->activeMissionCinematic;
                playback.payphoneDefeatMs += delta;
                auto& cinematicPlayback = *cityRender->postFightCinematic;
                const auto before = cinematicPlayback.elapsedMs();
                const bool finished = cinematicPlayback.advance(scene, delta, pressed, playCue);
                cityRender->missionCommands.frame(&scene, cinematicPlayback.elapsedMs());
                // OG-232: Script::executeCommand case 67 (0x33a872) runs ScriptManager::missionOver ->
                // Mission::end once and the script moves on. Mission::end keeps returning true until
                // Mission::update state 5 clears currentMissionId, so a per-frame call repeats
                // recordMissionEnded (stat 49), recordMissionCash (stats 8/9), PlayerTest::addCash and
                // the HUD reward. Each scene's MissionOver fires once per run at its time (command: the
                // field that holds that time).
                const auto missionOver = [&](const void* command, uint32_t timeMs, bool afterDialogue) {
                    return cinematicPlayback.elapsedMs() >= timeMs &&
                        !(afterDialogue && cinematicPlayback.activeDialogue()) &&
                        cityRender->missionCommands.firstCommand(command);
                };
                for (const auto& [time, actor] : scene.deferredDisables) {
                    if (cinematicPlayback.elapsedMs() < time || cinematicPlayback.activeDialogue()) continue;
                    const auto found = playback.locoOpponents.find(actor);
                    if (found != playback.locoOpponents.end() && !found->second.disabled)
                        found->second.disablePending = true;
                    if (playback.vehicle && cityRender->opening.vehicleActor &&
                        cityRender->opening.actors.at(*cityRender->opening.vehicleActor).name == actor) {
                        if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanClosing) {
                            const auto vehicle = *playback.vehicle;
                            playback.player = CityPlayerPose{vehicle.position, vehicle.yaw};
                            playback.player->groundTriangle = vehicle.groundTriangle;
                            playback.vehicle.reset();
                            playback.postLcVehicleActive = false;
                        } else cityRender->hummerRemovalPending = true;
                    }
                }
                if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script19Closing &&
                    missionOver(&handoff.nextCheckpoint->script19MissionOverMs,
                                handoff.nextCheckpoint->script19MissionOverMs, true))
                    completeOpeningMission(*cityRender, 9, *handoff.nextCheckpoint->script19Title);
                if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script32Intro &&
                    scene.missionOverMs && missionOver(&scene.missionOverMs, *scene.missionOverMs, true))
                    completeOpeningMission(*cityRender, 10, *handoff.nextCheckpoint->script20Title);
                if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script33Closing &&
                    scene.missionOverMs && missionOver(&scene.missionOverMs, *scene.missionOverMs, true))
                    completeOpeningMission(*cityRender, 11, *handoff.nextCheckpoint->script33Title);
                if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script36Closing &&
                    scene.missionOverMs && missionOver(&scene.missionOverMs, *scene.missionOverMs, true))
                    completeOpeningMission(*cityRender, 12, *handoff.nextCheckpoint->script36Title);
                if (&scene == &handoff && handoff.missionOverMs && cityRender->opening.missionTitle &&
                    missionOver(&handoff.missionOverMs, *handoff.missionOverMs, false))
                    completeOpeningMission(*cityRender, 0, *cityRender->opening.missionTitle);
                if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->basketballClosing) {
                    const auto& route = *handoff.nextCheckpoint;
                    if (cinematicPlayback.elapsedMs() >= route.basketballTutorialHideMs)
                        cityRender->basketballTutorialVisible = false;
                    if (missionOver(&route.basketballMissionOverMs, route.basketballMissionOverMs, true))
                        completeOpeningMission(*cityRender, 5, *route.brawlNextTitle);
                }
                // OG-176: a MoveTo(Player) to a marker is ScriptManager::moveObject -> PlayerTest::teleportTo,
                // which ends a drive at once. It is the vehicle exit of every cinematic that has one
                // (the delivery closing, the van handshake, El Toro, Cooper, Script 20/33/36 scenes).
                for (const auto& cue : scene.placements)
                    if (cue.playerTeleport && before <= cue.timeMs && cinematicPlayback.elapsedMs() >= cue.timeMs &&
                        cityRender->missionCommands.first(cue))
                        teleportCityPlayer(*cityRender, cue, true);
                if (playback.vehicle && cityRender->opening.vehicleActor) {
                    const auto& actor = cityRender->opening.actors[*cityRender->opening.vehicleActor];
                    for (const auto& cue : scene.placements) {
                        if (cue.actor != actor.name || !cue.visible || before >= cue.timeMs ||
                            cinematicPlayback.elapsedMs() < cue.timeMs) continue;
                        auto& vehicle = *playback.vehicle;
                        vehicle.position = cue.position;
                        vehicle.yaw = cue.rotationDegrees[2];
                        vehicle.speed = 0;
                        vehicle.groundTriangle.reset();
                    }
                }
                if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanHandshake &&
                    playback.vehicle && handoff.nextCheckpoint->vanHandshakeEntryMs) {
                    const auto entry = *handoff.nextCheckpoint->vanHandshakeEntryMs;
                    if (before < entry && cinematicPlayback.elapsedMs() >= entry) {
                        playback.vehicle->occupied = true;
                        playback.vehicle->speed = 0;
                        playback.vehicle->seatedMs = 0;
                        playback.vehicle->doorAction.reset();
                    }
                }
                const auto restoreAt = scene.followCameraMs.value_or(scene.durationMs);
                if (before < restoreAt && cinematicPlayback.elapsedMs() >= restoreAt) {
                    // OG-179: when the scene's last Player placement is a MoveTo(Player) teleport
                    // with no later motion, PlayerTest::teleportTo already placed the player
                    // (teleportCityPlayer): the playback pose is that canonical state.
                    const CityCinematicPlacement* last = nullptr;
                    for (const auto& cue : scene.placements)
                        if (cue.actor == "Player" && cue.visible) last = &cue;
                    const bool teleported = last && last->playerTeleport && !cityCinematicMotion(scene, "Player", restoreAt);
                    for (const auto& cue : scene.placements) {
                        if (teleported || cue.actor != "Player" || !cue.visible) continue;
                        const auto* motion = cityCinematicMotion(scene, cue.actor, restoreAt);
                        const auto position = motion ? cityCinematicTravelPosition(motion->travel, restoreAt) : cue.position;
                        playback.player = CityPlayerPose{position, cue.rotationDegrees[2]};
                        if (const auto ground = cityRender->terrain.groundContact(position)) {
                            playback.player->position[2] = ground->height;
                            playback.player->groundTriangle = ground->triangle;
                        }
                    }
                }
                if (finished) {
                    cityRender->postFightCinematic.reset();
                    cityRender->activeMissionCinematic = nullptr;
                    if (&scene == &handoff && handoff.nextCheckpoint) {
                        activateNextMissionCheckpoint(*cityRender);
                        if (!smokeTest && playback.openingMissionsPaid[0] &&
                            handoff.unlockedScript == windowsOpeningCheckpointScript)
                            saveOpeningCheckpoint(*cityRender, *assets, windowsOpeningCheckpointScript);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->cinematic) {
                        activateNextMissionVehicle(*cityRender);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->pierCinematic &&
                               handoff.nextCheckpoint->weaponShopDriveCheckpoint) {
                        cityRender->weaponShopDrive = true;
                        auto& script = cityRender->hummerRouteScript.emplace(
                            CityScriptProgram{{{105, handoff.nextCheckpoint->weaponShopDriveWait}}});
                        script.unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->weaponShopCinematic &&
                               handoff.nextCheckpoint->weaponShopApproach) {
                        cityRender->weaponShopApproach = true;
                        auto& script = cityRender->nextMissionScript.emplace(
                            CityScriptProgram{{{64, handoff.nextCheckpoint->weaponShopApproachWait},
                                {47, handoff.nextCheckpoint->weaponShopTutorialCommand},
                                {77, handoff.nextCheckpoint->weaponShopUnlock},
                                {64, handoff.nextCheckpoint->weaponShopEntranceWait}, {48, {}}}});
                        script.unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->lcClosingCinematic) {
                        completeOpeningMission(*cityRender, 1, handoff.nextCheckpoint->title);
                        playback.vehicle.reset();
                        cityRender->returningToLc = false;
                        if (handoff.nextCheckpoint->lcUnlockedScript == windowsPostLcCheckpointScript) {
                            activatePostLcCheckpoint(*cityRender);
                            if (!smokeTest) saveOpeningCheckpoint(*cityRender, *assets, windowsPostLcCheckpointScript);
                        }
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->postLcIntro) {
                        activatePostLcDrive(*cityRender);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->postLcAmbush) {
                        playback.vehicle.reset();
                        playback.postLcVehicleActive = false;
                        cityRender->postLcAmbushFinished = true;
                        cityRender->postLcTailMs = 0;
                        clearCityMissionConditions(*cityRender);
                        for (const auto& [opcode, payload] : handoff.nextCheckpoint->postLcTailConditions)
                            registerCityMissionCondition(*cityRender, {opcode, payload});
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->postLcConfrontation) {
                        const auto& waits = handoff.nextCheckpoint->postLcWalkWaits;
                        auto& script = cityRender->postLcWalkScript.emplace(CityScriptProgram{{{64, waits[0]}, {64, waits[1]}}});
                        script.unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->postLcPhone) {
                        const auto& wait = handoff.nextCheckpoint->postLcWalkWaits[2];
                        auto& script = cityRender->postLcWalkScript.emplace(CityScriptProgram{{{64, wait}}});
                        script.unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->cooperNextClosing) {
                        const auto& route = *handoff.nextCheckpoint;
                        completeOpeningMission(*cityRender, 4, *route.cooperNextTitle);
                        clearCityMissionConditions(*cityRender);
                        if (route.brawlUnlockedScript == windowsPostBrawlCheckpointScript) {
                            activatePostLcCheckpoint(*cityRender);
                            if (!smokeTest) saveOpeningCheckpoint(*cityRender, *assets, windowsPostBrawlCheckpointScript);
                        }
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->basketballClosing) {
                        if (handoff.nextCheckpoint->basketballUnlockedScript == windowsPostBasketballCheckpointScript) {
                            activatePostLcCheckpoint(*cityRender);
                            if (!smokeTest)
                                saveOpeningCheckpoint(*cityRender, *assets, windowsPostBasketballCheckpointScript);
                        }
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->postBasketballAmbush) {
                        const auto& targets = handoff.nextCheckpoint->postBasketballAmbushTargets;
                        const auto time = scene.followCameraMs.value_or(scene.durationMs);
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        playback.playerPunchMs.reset();
                        for (const auto& target : targets) {
                            const auto initial = std::find_if(scene.placements.rbegin(), scene.placements.rend(),
                                [&](const auto& cue) { return cue.actor == target && cue.timeMs <= time; });
                            if (initial == scene.placements.rend() || !initial->visible)
                                throw std::logic_error("Missing retail script 29 ambush placement.");
                            auto placement = *initial;
                            if (const auto* motion = cityCinematicMotion(scene, target, time))
                                placement.position = cityCinematicTravelPosition(motion->travel, time);
                            playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, placement, false);
                            playback.locoOpponents.at(target).taggedForKill = true;
                        }
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : handoff.nextCheckpoint->postBasketballEscapeCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->postBasketballEscapeScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->deliveryClosing) {
                        const auto& route = *handoff.nextCheckpoint;
                        completeOpeningMission(*cityRender, 6, *route.postBasketballTitle);
                        if (!route.deliveryUnlockedScripts.empty() &&
                            route.deliveryUnlockedScripts.front() == windowsPostDeliveryCheckpointScript) {
                            activatePostLcCheckpoint(*cityRender);
                            if (!smokeTest)
                                saveOpeningCheckpoint(*cityRender, *assets, windowsPostDeliveryCheckpointScript);
                        }
                        playback.vehicle.reset();
                        playback.postLcVehicleActive = false;
                        cityRender->hummerRemovalPending = cityRender->hummerRemovalReady = false;
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanMissionIntro) {
                        const auto& route = *handoff.nextCheckpoint;
                        const auto& actor = bindMissionVehicle(*cityRender, "aVan_00", cityRender->vanGeometry,
                            cityRender->vanFootprint, route.vanVehicleSeated, route.vanVehicleClips);
                        const auto staged = cityStagedVehiclePose(scene, actor.name, cityRender->terrain, scene.durationMs);
                        if (!staged || !playback.spawnVehicle(actor, cityRender->terrain, staged->position, staged->yaw))
                            throw std::runtime_error("Missing playable van after script 31 opening.");
                        playback.nextMissionVehicleActive = true;
                        playback.nextMissionVehicleAcquired = false;
                        playback.postLcVehicleActive = true;
                        clearCityMissionConditions(*cityRender);
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.vanAcquisitionCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->vanAcquisitionScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanPoliceReveal) {
                        const auto& route = *handoff.nextCheckpoint;
                        // OG-162: _processWantedLevel's recordWantedLevel stores achievement stat 26.
                        cityRender->wanted.setLevel(*route.vanPoliceWantedLevel);
                        cityRender->vanEnteredForEscape = cityRender->vanEscapeCleared = false;
                        playback.nextMissionVehicleAcquired = false;
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.vanPoliceEscapeCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->vanPoliceEscapeScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && (&scene == &handoff.nextCheckpoint->script20Arrival ||
                                                         &scene == &handoff.nextCheckpoint->script20Interlude)) {
                        const auto& route = *handoff.nextCheckpoint;
                        const bool first = &scene == &route.script20Arrival;
                        if (first) {
                            playback.locoOpponents.clear();
                            clearCityMissionConditions(*cityRender);
                        }
                        playback.locoLockTarget.reset();
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : first ? route.script20FightCommands : route.script20SecondFightCommands)
                            program.front().push_back({opcode, payload});
                        for (auto placement : scene.placements) {
                            if (!placement.visible) continue;
                            if (const auto* motion = cityCinematicMotion(scene, placement.actor, scene.durationMs))
                                placement.position = cityCinematicTravelPosition(motion->travel, scene.durationMs);
                            if (scene.npcWeapons.count(placement.actor)) {
                                playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, placement, false);
                            } else if (auto ally = playback.locoOpponents.find(placement.actor);
                                       ally != playback.locoOpponents.end()) {
                                auto& pose = ally->second.pose;
                                pose.position = placement.position;
                                if (const auto ground = cityRender->terrain.groundContact(pose.position)) {
                                    pose.position[2] = ground->height;
                                    pose.groundTriangle = ground->triangle;
                                }
                            }
                        }
                        using Side = CityFightOpponent::Side;
                        for (const auto& command : program.front()) {
                            if (command.opcode == 85) {
                                playback.locoOpponents.at(decodeCityKillTarget(command)).side = Side::hostile;
                            } else if (command.opcode == 69) {
                                const auto condition = decodeCityMissionCondition(command);
                                playback.locoOpponents.at(condition->target).side = Side::friendly;
                            }
                        }
                        cityRender->taggedFightNextScene = first ? &route.script20Interlude : &route.script20Retreat;
                        cityRender->taggedFightScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script20Retreat) {
                        const auto& route = *handoff.nextCheckpoint;
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.script20RetreatCommands) {
                            CityScriptCommand command{opcode, payload};
                            if (opcode == 29) {
                                const auto attack = decodeCityActorAttack(command);
                                const auto location = std::find_if(scene.placements.rbegin(), scene.placements.rend(),
                                    [&](const auto& cue) { return cue.actor == attack.attacker; });
                                if (location == scene.placements.rend() || !location->visible)
                                    throw std::logic_error("Missing staged Script 20 retreat attacker.");
                                auto placement = *location;
                                if (const auto* motion = cityCinematicMotion(scene, placement.actor, scene.durationMs))
                                    placement.position = cityCinematicTravelPosition(motion->travel, scene.durationMs);
                                playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, placement, false);
                            }
                            program.front().push_back(std::move(command));
                        }
                        cityRender->script20RetreatScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && (&scene == &handoff.nextCheckpoint->script36Arrival ||
                                                          &scene == &handoff.nextCheckpoint->script36Reinforcements)) {
                        const auto& route = *handoff.nextCheckpoint;
                        const bool second = &scene == &route.script36Reinforcements;
                        cityRender->script36SecondFight = second;
                        if (!second) {
                            playback.locoOpponents.clear();
                            clearCityMissionConditions(*cityRender);
                        }
                        playback.locoLockTarget.reset();
                        for (auto placement : scene.placements) {
                            if (!placement.visible || (second && placement.actor == "Juan_00") ||
                                (!scene.npcWeapons.count(placement.actor) &&
                                 !route.script36Arrival.npcWeapons.count(placement.actor))) continue;
                            if (const auto* motion = cityCinematicMotion(scene, placement.actor, scene.durationMs))
                                placement.position = cityCinematicTravelPosition(motion->travel, scene.durationMs);
                            playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, placement, false);
                        }
                        playback.locoOpponents.at("Juan_00").side = CityFightOpponent::Side::friendly;
                        cityRender->taggedFightNextScene = second ? &route.script36Closing : &route.script36Debrief;
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : second ? route.script36SecondFightCommands : route.script36FightCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->taggedFightScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && cityRender->script36Debrief &&
                               &scene == &*cityRender->script36Debrief) {
                        const auto& route = *handoff.nextCheckpoint;
                        auto& juan = playback.locoOpponents.at("Juan_00");
                        if (const auto* motion = cityCinematicMotion(scene, "Juan_00", scene.durationMs))
                            juan.pose.position = cityCinematicTravelPosition(motion->travel, scene.durationMs);
                        const auto& actor = bindMissionVehicle(*cityRender, "aPickup_00", cityRender->pickupGeometry,
                            cityRender->pickupFootprint, route.pickupSeated, route.pickupClips);
                        const auto staged = cityStagedVehiclePose(route.script36Arrival, actor.name,
                            cityRender->terrain, route.script36Arrival.durationMs);
                        if (!staged || !playback.spawnVehicle(actor, cityRender->terrain, staged->position, staged->yaw))
                            throw std::runtime_error("Missing Script 36 pickup placement.");
                        playback.nextMissionVehicleActive = playback.postLcVehicleActive = true;
                        playback.nextMissionVehicleAcquired = true;
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.script36PickupCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->script36PickupMs = 0;
                        cityRender->script36PickupScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script36Closing) {
                        const auto& route = *handoff.nextCheckpoint;
                        clearCityMissionConditions(*cityRender);
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        playback.vehicle.reset();
                        playback.postLcVehicleActive = false;
                        if (route.script36UnlockedScript == windowsPostScript36CheckpointScript) {
                            cityRender->nextMissionMarker = cityRender->payphoneGameplayMs.value_or(0);
                            if (!smokeTest)
                                saveOpeningCheckpoint(*cityRender, *assets, windowsPostScript36CheckpointScript,
                                                      windowsPostScript33ParallelScript);
                        }
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script36Intro) {
                        cityRender->script36Travel = true;
                        cityRender->nextMissionMarker = cityRender->payphoneGameplayMs.value_or(0);
                        cityRender->nextMissionScript.emplace(
                            CityScriptProgram{{{64, handoff.nextCheckpoint->script36TravelWait}}}).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script33Closing) {
                        playback.script33Race.reset();
                        const auto& route = *handoff.nextCheckpoint;
                        if (route.script33UnlockedScripts == std::array<uint32_t, 2>{
                                windowsPostScript33CheckpointScript, windowsPostScript33ParallelScript}) {
                            activateScript36Checkpoint(*cityRender);
                            if (!smokeTest)
                                saveOpeningCheckpoint(*cityRender, *assets, windowsPostScript33CheckpointScript,
                                                      windowsPostScript33ParallelScript);
                        }
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script33RaceIntro) {
                        const auto& route = *handoff.nextCheckpoint;
                        const auto rival = cityStagedVehiclePose(scene, route.script33Rival, cityRender->terrain, scene.durationMs);
                        if (!rival) throw std::runtime_error("Missing Script 33 race opponent placement.");
                        playback.script33Race.emplace(*rival);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script32Intro) {
                        const auto& route = *handoff.nextCheckpoint;
                        if (cityRender->achievements) cityRender->achievements->recordChapterEnd();
                        if (route.script32UnlockedScript == windowsPostScript32CheckpointScript) {
                            // OG-236: script 32's UnlockScript(33) is the route step, not its MissionOver's
                            // pay. After a Continue from the post-Script-20 save (written by script 20's
                            // Script::finalize 0x339c81 while mission 3 still runs), LoadAndApply's
                            // resetGame -> missionIdle left the Mission idle, so Mission::end 0x336961 paid
                            // nothing and did not set this flag through creditOpeningMission.
                            playback.openingMissionsPaid[10] = true;
                            activateScript33Checkpoint(*cityRender);
                            if (!smokeTest)
                                saveOpeningCheckpoint(*cityRender, *assets, windowsPostScript32CheckpointScript);
                        }
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script20Closing) {
                        const auto& route = *handoff.nextCheckpoint;
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        if (route.script20UnlockedScript == windowsPostScript20CheckpointScript) {
                            activateScript32Checkpoint(*cityRender);
                            if (!smokeTest) saveOpeningCheckpoint(*cityRender, *assets, windowsPostScript20CheckpointScript);
                        }
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script19Arrival) {
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        for (auto placement : scene.placements) {
                            if (!placement.visible) continue;
                            if (const auto* motion = cityCinematicMotion(scene, placement.actor, scene.durationMs))
                                placement.position = cityCinematicTravelPosition(motion->travel, scene.durationMs);
                            playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, placement, false);
                        }
                        const auto& route = *handoff.nextCheckpoint;
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.script19FightCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->taggedFightScript.emplace(std::move(program)).unlock(0, 0, 0);
                        cityRender->taggedFightNextScene = &route.script19Interlude;
                        cityRender->script19FightObjectiveActive = true;
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script19Interlude) {
                        const auto& route = *handoff.nextCheckpoint;
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        for (const auto& placement : route.script19SecondFightPlacements)
                            playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, placement, false);
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.script19SecondFightCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->taggedFightScript.emplace(std::move(program)).unlock(0, 0, 0);
                        cityRender->taggedFightNextScene = &route.script19SecondDebrief;
                        cityRender->script19FightObjectiveActive = true;
                        if (route.script19SecondFightFadeMs) cityRender->script19FightFadeMs = 0;
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script19SecondDebrief) {
                        const auto& route = *handoff.nextCheckpoint;
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        for (const auto& placement : route.script19ThirdFightPlacements)
                            playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, placement, false);
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.script19ThirdFightCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->taggedFightScript.emplace(std::move(program)).unlock(0, 0, 0);
                        cityRender->script19FightObjectiveActive = true;
                    } else if (handoff.nextCheckpoint && (&scene == &handoff.nextCheckpoint->script19Intro ||
                                                          &scene == &handoff.nextCheckpoint->script20Intro ||
                                                          &scene == &handoff.nextCheckpoint->script33Intro)) {
                        const auto& route = *handoff.nextCheckpoint;
                        playback.nextMissionVehicleAcquired = false;
                        clearCityMissionConditions(*cityRender);
                        CityScriptProgram program(1);
                        const auto& commands = &scene == &route.script33Intro ? route.script33DriveCommands :
                            &scene == &route.script20Intro ? route.script20DriveCommands : route.script19DriveCommands;
                        for (const auto& [opcode, payload] : commands)
                            program.front().push_back({opcode, payload});
                        cityRender->missionCarDriveObjectiveActive = false;
                        cityRender->missionCarDriveScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->script19Closing) {
                        const auto& route = *handoff.nextCheckpoint;
                        if (route.script19UnlockedScript == windowsPostScript19CheckpointScript) {
                            activatePostLcCheckpoint(*cityRender);
                            if (!smokeTest) saveOpeningCheckpoint(*cityRender, *assets, windowsPostScript19CheckpointScript);
                        }
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanClosing) {
                        const auto& route = *handoff.nextCheckpoint;
                        completeOpeningMission(*cityRender, 8, *route.vanMissionTitle);
                        if (route.vanUnlockedScript == windowsPostVanCheckpointScript) {
                            activatePostLcCheckpoint(*cityRender);
                            if (!smokeTest) saveOpeningCheckpoint(*cityRender, *assets, windowsPostVanCheckpointScript);
                        }
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanFourthArrival) {
                        const auto& route = *handoff.nextCheckpoint;
                        const auto staged = cityStagedVehiclePose(scene, "aVan_00", cityRender->terrain, scene.durationMs);
                        if (!staged || !playback.vehicle)
                            throw std::runtime_error("Missing staged van after the fourth arrival.");
                        auto& vehicle = *playback.vehicle;
                        vehicle.position = staged->position;
                        vehicle.yaw = staged->yaw;
                        vehicle.groundTriangle = staged->groundTriangle;
                        vehicle.speed = 0;
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        playback.nextMissionVehicleAcquired = false;
                        cityRender->vanReentryScript.emplace(CityScriptProgram{{{89, route.vanFinalEntryWait}}})
                            .unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanEscapeDebrief) {
                        const auto& route = *handoff.nextCheckpoint;
                        cityRender->vanDriveLeg = 3;
                        cityRender->vanDriveScript.emplace(CityScriptProgram{{{105, route.vanFourthDriveWait}}})
                            .unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanThirdArrival) {
                        const auto& route = *handoff.nextCheckpoint;
                        const auto juan = std::find_if(scene.placements.rbegin(), scene.placements.rend(),
                            [](const auto& cue) { return cue.actor == "Juan_00" && cue.visible; });
                        if (juan == scene.placements.rend()) throw std::logic_error("Missing retail police scene Juan.");
                        playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, *juan, false);
                        cityRender->vanPoliceWaitScript.emplace(CityScriptProgram{{{57, route.vanPoliceWait}}}).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanHandshake) {
                        const auto& route = *handoff.nextCheckpoint;
                        clearCityMissionConditions(*cityRender);
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.vanHandshakeCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->vanHandshakeScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanSecondArrival) {
                        const auto& route = *handoff.nextCheckpoint;
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        for (const auto& placement : route.vanProtectionApproach.placements)
                            playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, placement, false);
                        for (const auto name : {"Juan_00", "YakuzaB_00"}) {
                            const auto& source = name == std::string_view("Juan_00") ? scene : route.vanArrival;
                            const auto placement = std::find_if(source.placements.rbegin(), source.placements.rend(),
                                [&](const auto& cue) { return cue.actor == name && cue.visible; });
                            if (placement == source.placements.rend())
                                throw std::logic_error("Missing retail protected actor placement.");
                            playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, *placement, false);
                            playback.locoOpponents.at(name).disabled = name == std::string_view("YakuzaB_00");
                        }
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.vanProtectionCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->vanProtectionMs = 0;
                        cityRender->vanProtectionScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->vanArrival) {
                        const auto& route = *handoff.nextCheckpoint;
                        playback.nextMissionVehicleAcquired = false;
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.vanReentryCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->vanReentryScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint &&
                               (&scene == &handoff.nextCheckpoint->vanBriefing ||
                                &scene == &handoff.nextCheckpoint->vanReentryBriefing ||
                                &scene == &handoff.nextCheckpoint->vanHandshakeBriefing)) {
                        const auto& route = *handoff.nextCheckpoint;
                        cityRender->vanDriveLeg = &scene == &route.vanHandshakeBriefing ? 2 :
                            &scene == &route.vanReentryBriefing ? 1 : 0;
                        const std::array waits{&route.vanDriveWait, &route.vanSecondDriveWait, &route.vanThirdDriveWait};
                        const auto& wait = *waits[cityRender->vanDriveLeg];
                        cityRender->vanDriveScript.emplace(CityScriptProgram{{{105, wait}}}).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->elToroClosing) {
                        const auto& route = *handoff.nextCheckpoint;
                        completeOpeningMission(*cityRender, 7, *route.elToroTitle);
                        // OG-178: script 30 188 Release(aCooper_00) (LevelObject flags |= 0x400) leaves
                        // the car in the world. A player still seated (no Player MoveTo in 158-189)
                        // keeps driving it. OG-320: an empty Cooper stays too: GS3DStuff::checkForDespawn
                        // keeps a released car that is PlayerTest +316 and otherwise despawns it by its
                        // distance from s_outterCenterCar (cityReleasedCarCheck).
                        cityRender->hummerRemovalPending = playback.vehicle.has_value();
                        cityRender->hummerRemovalReady = false;
                        if (route.elToroUnlockedScript == windowsPostCooperDeliveryCheckpointScript) {
                            activatePostLcCheckpoint(*cityRender);
                            if (!smokeTest)
                                saveOpeningCheckpoint(*cityRender, *assets, windowsPostCooperDeliveryCheckpointScript);
                        }
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->elToroDeparture) {
                        const auto& route = *handoff.nextCheckpoint;
                        const auto& actor = bindMissionVehicle(*cityRender, "aCooper_00", cityRender->cooperGeometry,
                            cityRender->cooperFootprint, route.elToroCooperSeated, route.elToroCooperClips);
                        const auto staged = cityStagedVehiclePose(scene, actor.name, cityRender->terrain, scene.durationMs);
                        if (!staged || !playback.spawnVehicle(actor, cityRender->terrain, staged->position, staged->yaw))
                            throw std::runtime_error("Missing playable Cooper at script 30 departure.");
                        playback.vehicle->occupied = true;
                        // OG-320: this seat stands in for the player's entry, whose PlayerTest::setVehicle
                        // 0x301f01 -> setLastUsedVehicle 0x301ebd makes the Cooper +316 (read by
                        // GS3DStuff::checkForDespawn after 30 188 Release(aCooper_00)).
                        cityRender->scriptPlayerLastUsedVehicle = cityPlayerObjectWord(*cityRender, actor.name);
                        playback.nextMissionVehicleActive = true;
                        playback.postLcVehicleActive = true;
                        playback.nextMissionVehicleAcquired = true;
                        // OG-148: the production seats the player outside a script command.
                        cityCameraEnterMode(cityRender->camera, cityCameraScene(*cityRender), 2,
                                            CityCameraWorld::vehicle, 0.0f, 0);
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        clearCityMissionConditions(*cityRender);
                        registerCityMissionCondition(*cityRender, {70, route.elToroCooperProtection});
                        cityRender->elToroDriveScript.emplace(CityScriptProgram{{{105, route.elToroDriveWait}}}).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->elToroIntro) {
                        const auto& wait = handoff.nextCheckpoint->elToroDestinationWait;
                        cityRender->elToroDestinationScript.emplace(CityScriptProgram{{{64, wait}}}).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->postBasketballBriefing) {
                        const auto& wait = handoff.nextCheckpoint->repairDriveWait;
                        cityRender->repairDriveScript.emplace(CityScriptProgram{{{105, wait}}}).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->repairArrival) {
                        cityRender->repairTutorialVisible = true;
                        cityRender->repairShop = CityRender::RepairShop::approach;
                        cityRender->repairShopMarker = cityRender->payphoneGameplayMs.value_or(0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->postBasketballIntro) {
                        const auto& wait = handoff.nextCheckpoint->postBasketballDestinationWait;
                        cityRender->postBasketballRouteScript.emplace(CityScriptProgram{{{64, wait}}}).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->brawlNextIntro) {
                        const auto& wait = handoff.nextCheckpoint->basketballWait;
                        cityRender->basketballRouteScript.emplace(CityScriptProgram{{{64, wait}}}).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint &&
                               (&scene == &handoff.nextCheckpoint->basketballArrival ||
                                &scene == &handoff.nextCheckpoint->cooperNextArrival ||
                                &scene == &handoff.nextCheckpoint->elToroArrival ||
                                &scene == &handoff.nextCheckpoint->elToroInterlude)) {
                        const auto& route = *handoff.nextCheckpoint;
                        const bool basketball = &scene == &route.basketballArrival;
                        const bool elToro = &scene == &route.elToroArrival;
                        const bool secondFight = &scene == &route.elToroInterlude;
                        const auto& targets = secondFight ? route.elToroSecondFightTargets :
                            elToro ? route.elToroFightTargets :
                            basketball ? route.basketballFightTargets : route.cooperFightTargets;
                        const auto& commands = secondFight ? route.elToroSecondFightCommands :
                            elToro ? route.elToroFightCommands :
                            basketball ? route.basketballFightCommands : route.cooperFightCommands;
                        playback.locoOpponents.clear();
                        playback.locoLockTarget.reset();
                        playback.playerPunchMs.reset();
                        for (const auto& target : targets) {
                            const auto origin = std::find_if(scene.placements.rbegin(), scene.placements.rend(),
                                [&](const auto& cue) { return cue.actor == target; });
                            if (origin == scene.placements.rend() || !origin->visible)
                                throw std::logic_error("Missing retail fight actor placement.");
                            auto placement = *origin;
                            if (elToro) {
                                if (const auto* motion = cityCinematicMotion(scene, target, scene.durationMs))
                                    placement.position = cityCinematicTravelPosition(motion->travel, scene.durationMs);
                            }
                            playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, placement, false);
                        }
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : commands)
                            program.front().push_back({opcode, payload});
                        cityRender->taggedFightScript.emplace(std::move(program)).unlock(0, 0, 0);
                        cityRender->taggedFightNextScene = elToro ? &route.elToroInterlude :
                            secondFight ? &route.elToroDeparture :
                            basketball ? &route.basketballClosing : &route.cooperNextClosing;
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->cooperNextIntro) {
                        clearCityMissionConditions(*cityRender);
                        playback.nextMissionVehicleAcquired = false;
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : handoff.nextCheckpoint->cooperNextDriveCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->hummerRouteScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->locoNextIntro) {
                        activateLocoGuard(*cityRender);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->locoCooperIntro) {
                        const auto& route = *handoff.nextCheckpoint;
                        const auto& actor = cityRender->opening.actors.at(*cityRender->cooperActor);
                        cityRender->locoCooper = cityStagedVehiclePose(scene, actor.name, cityRender->terrain, scene.durationMs);
                        if (!cityRender->locoCooper || !route.cooperDriverPlacement)
                            throw std::runtime_error("Missing retail Cooper or its driver at the chase handoff.");
                        cityRender->locoCooper->occupied = true;
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : route.cooperEscapeCommands)
                            program.front().push_back({opcode, payload});
                        cityRender->locoCooperScript.emplace(std::move(program)).unlock(0, 0, 0);
                    } else if (handoff.nextCheckpoint && &scene == &handoff.nextCheckpoint->postLcFightIntro) {
                        CityScriptProgram program(1);
                        for (const auto& [opcode, payload] : handoff.nextCheckpoint->postLcFightCommands)
                            program.front().push_back({opcode, payload});
                        auto& script = cityRender->postLcFightScript.emplace(std::move(program));
                        script.unlock(0, 0, 0);
                    }
                }
            }
            // OG-297: ScriptManager::update 0x33f511 sets state 0 when the bars animation is over
            // (0x33f93e..0x33f958), then runs Mission::update and its script loop (0x33f6b2..0x33f6dc): the
            // cinematic end (16, 0x33b3e6) returns true and the same Script::execute 0x33cf55 call goes on
            // with the next commands. A program handed off at a scene's end therefore takes its first step
            // in the scene's last frame (tests/retail_script_scene_end.cpp). The object, PlayerTest and
            // Vehicle updates precede ScriptManager::update (GSGameplay, STATE_MACHINE.md). In that frame the
            // native PlayerTest update and the script steps run; the walk, drive, fight, camera, payphone, repair
            // shop and radio updates stay under the cinematic, as in the scene's earlier frames.
            const bool sceneEnded = postFight && !cityRender->postFightCinematic;
            const bool walking = movement && playback.elapsedMs >= *movement && !cityRender->terrain.ground.empty();
            const bool occupied = playback.vehicle && playback.vehicle->occupied;
            const bool scriptedArrival = cityRender->returnToLcFadeMs || cityRender->locoCooperPending ||
                hummerArrivalFadeDuration(*cityRender) != 0 ||
                (cityRender->missionTitleIndex >= 4 && cityRender->pendingHummerCinematic);
            const auto input = scriptedArrival ? std::array<float, 2>{} : touch->movement(occupied);
            if (walking && !playback.missionFailure && !cinematic && (!postFight || sceneEnded) &&
                !cityRender->nextMissionFadeMs && !(cityRender->missionTitleIndex != 0 && missionTitleActive(*cityRender))) {
                const bool reached = playback.timeAfterCheckpointMs.has_value();
                if (!sceneEnded && !scriptedArrival && !cityRender->hummerTutorialVisible && !occupied &&
                    playback.playerHealth > 0 && !playback.playerPunchMs &&
                    !(playback.vehicle && playback.vehicle->doorAction))
                    playback.walk(cityRender->opening, cityRender->terrain, input, delta,
                                  cityCameraMoveForward(cityRender->camera, cityCameraScene(*cityRender)));
                const auto* shopEntrance = cityRender->weaponShopUnlocked
                    ? &*cityRender->opening.payphone->postFight.nextCheckpoint->weaponShopEntranceMarker
                    : nullptr;
                const bool enterShop = !sceneEnded && !scriptedArrival && interact && shopEntrance &&
                    playback.canEnterShop(*shopEntrance);
                if (enterShop && (!cityRender->nextMissionScript || playback.openingMissionsPaid[1])) {
                    cityRender->weaponShopOpen = true;
                    touch->startMenuPointer();
                }
                const auto previousJump = playback.longestJumpMeters;
                const auto previousRamps = playback.visitedJumpRamps;
                const auto previousSpeed = playback.highestVehicleSpeedKmh;
                const auto previousDistance = playback.drivenKilometers;
                // OG-332: an enter press nearest a parked SpawnPoint car makes it the CityPlayback car, which drive()
                // then enters; a traffic car (driver hijack) stops strictly.
                if (!sceneEnded && playback.playerHealth > 0 && !playback.playerPunchMs && !cityRender->hummerTutorialVisible &&
                    interact && !enterShop && !scriptedArrival)
                    cityPlaybackCarEntry(*cityRender);
                const auto doorSounds = !sceneEnded && playback.playerHealth > 0 && !playback.playerPunchMs &&
                    !cityRender->hummerTutorialVisible
                    ? playback.drive(cityRender->opening, cityRender->terrain, input, delta,
                                     interact && !enterShop && !scriptedArrival)
                    : CityDoorSounds{};
                // OG-140: the door animation drive() advanced feeds PlayerTest +372. OG-297: PlayerTest::Update
                // precedes ScriptManager::update, so the scene's last frame updates it too before the program's
                // first step (a scene's Disable of the player's car leaves the player on foot).
                feedCityPlayerDoorAnimation(*cityRender, cinematic);
                if (!sceneEnded) {
                    playback.pursuePayphoneTarget(cityRender->opening, cityRender->terrain, delta);
                    if (cityRender->postLcFightScript || cityRender->locoGuardScript || cityRender->taggedFightScript ||
                        cityRender->vanProtectionScript || cityRender->script20RetreatScript)
                        playback.punchLocoOpponent(cityRender->opening, cityRender->terrain, delta, punchPressed, lockPressed);
                    else playback.punchPayphoneOpponent(cityRender->opening, cityRender->terrain, delta,
                                                       punchPressed, cityRender->payphoneTargetLocked);
                    playback.updateLocoFight(cityRender->opening, cityRender->terrain, delta);
                }
                if (cityRender->vanProtectionScript) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    auto& time = cityRender->vanProtectionMs;
                    time += std::clamp(delta, 0., 1000.);
                    for (const auto& motion : route.vanProtectionApproach.motions) {
                        auto& actor = playback.locoOpponents.at(motion.travel.actor);
                        if (actor.health == 0 || actor.rangedTarget) continue;
                        const auto oldPosition = actor.pose.position;
                        actor.pose.position = cityCinematicTravelPosition(motion.travel, time);
                        if (const auto ground = cityRender->terrain.groundContact(actor.pose.position, actor.pose.groundTriangle)) {
                            actor.pose.position[2] = ground->height;
                            actor.pose.groundTriangle = ground->triangle;
                        }
                        const auto dx = actor.pose.position[0] - oldPosition[0];
                        const auto dy = actor.pose.position[1] - oldPosition[1];
                        if (dx != 0 || dy != 0)
                            actor.pose.yaw = std::atan2(dx, -dy) * (180.f / 3.14159265f);
                        actor.pose.walking = time < motion.travel.durationMs;
                        actor.pose.clipTimeMs = time;
                    }
                    RetailMissionHooks fight;
                    bindMissionLifecycle(*cityRender, fight); // OG-149: the Mission owns the conditions at this site too
                    fight.actorAttack = [&](const CityActorAttack& attack) {
                        playback.locoOpponents.at(attack.attacker).rangedTarget = attack.target;
                    };
                    fight.tagKillTarget = [&](std::string_view name) {
                        playback.locoOpponents.at(std::string(name)).taggedForKill = true;
                    };
                    fight.actorKilled = [&](std::string_view name) {
                        return playback.locoOpponents.at(std::string(name)).health == 0;
                    };
                    fight.clearKilledTarget = [&](std::string_view name) {
                        playback.locoOpponents.at(std::string(name)).taggedForKill = false;
                    };
                    auto& script = *cityRender->vanProtectionScript;
                    RetailTravelHooks scriptWorld;
                    bindRetailScriptWorld(*cityRender, scriptWorld);
                    script.execute(0, static_cast<int32_t>(std::clamp(delta, 0., 1000.)), 0,
                                   [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &scriptWorld, playCue, &fight);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->vanProtectionScript.reset();
                        // OG-176: no exit here. The handshake's own MoveTo(Marker_C2M9P02, Player)
                        // (script 31 command 125) teleports a seated player out of the van.
                        cityRender->pendingHummerCinematic = &route.vanHandshake;
                    }
                }
                if (cityRender->script20RetreatScript && playback.player) {
                    RetailTravelHooks travel;
                    RetailMissionHooks mission;
                    bindMissionLifecycle(*cityRender, mission); // OG-147: ScriptManager's mission wrappers run Mission
                    mission.actorAttack = [&](const CityActorAttack& attack) {
                        playback.locoOpponents.at(attack.attacker).rangedTarget = attack.target;
                    };
                    mission.disableActor = [&](std::string_view name, bool immediate) {
                        auto& opponent = playback.locoOpponents.at(std::string(name));
                        opponent.disabled = immediate;
                        opponent.disablePending = !immediate;
                    };
                    auto& script = *cityRender->script20RetreatScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, static_cast<int32_t>(std::clamp(delta, 0., 1000.)), 0,
                                   [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &travel, playCue, &mission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->script20RetreatScript.reset();
                        // OG-176: script 20 closes with cinematic start, StopObject(Player), Dialog and
                        // cinematic end (commands 226-229): the player is stopped, not taken out.
                        cityRender->pendingHummerCinematic =
                            &cityRender->opening.payphone->postFight.nextCheckpoint->script20Closing;
                        stopSeatedPlayerBefore(*cityRender, cityRender->pendingHummerCinematic);
                    }
                }
                if (cityRender->postBasketballEscapeScript && playback.player) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    RetailTravelHooks travel;
                    RetailMissionHooks mission;
                    bindMissionLifecycle(*cityRender, mission); // OG-147: ScriptManager's mission wrappers run Mission
                    mission.disableActor = [&](std::string_view name, bool immediate) {
                        auto& enemy = playback.locoOpponents.at(std::string(name));
                        enemy.disabled = immediate;
                        enemy.disablePending = !immediate;
                        enemy.taggedForKill = false;
                    };
                    // NPC::attackTarget: the live opponent's ranged target, as at the other fight sites.
                    mission.actorAttack = [&](const CityActorAttack& attack) {
                        playback.locoOpponents.at(attack.attacker).rangedTarget = attack.target;
                    };
                    auto& script = *cityRender->postBasketballEscapeScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, static_cast<int32_t>(std::clamp(delta, 0., 1000.)), 0,
                                   [](const auto&, int32_t) { return false; },
                                   [] {}, [] {}, false, &travel, playCue, &mission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->postBasketballEscapeScript.reset();
                        cityRender->pendingHummerCinematic = &route.postBasketballBriefing;
                    }
                }
                if (cityRender->postLcFightScript && playback.player) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const auto& scene = route.postLcFightIntro;
                    RetailTravelHooks travel;
                    RetailMissionHooks fight;
                    bindMissionLifecycle(*cityRender, fight); // OG-147: ScriptManager's mission wrappers run Mission
                    fight.actorAttack = [&](const CityActorAttack& attack) {
                        const auto placement = std::find_if(scene.placements.rbegin(), scene.placements.rend(),
                            [&](const auto& cue) { return cue.actor == attack.attacker; });
                        if (placement == scene.placements.rend() || !placement->visible)
                            throw std::logic_error("Missing live Loco fight placement.");
                        playback.spawnFightOpponent(cityRender->opening, cityRender->terrain, *placement, true);
                    };
                    fight.disableActor = [&](std::string_view name, bool immediate) {
                        const auto opponent = playback.locoOpponents.find(name);
                        if (opponent == playback.locoOpponents.end())
                            throw std::logic_error("Missing live Loco opponent.");
                        opponent->second.disabled = immediate;
                        opponent->second.disablePending = !immediate;
                    };
                    fight.finishMission = [&] {
                        // OG-147: MissionOver already ran Mission::end (RetailMissionHooks::mission).
                        if (route.locoUnlockedScript == windowsPostLocoCheckpointScript) {
                            activatePostLcCheckpoint(*cityRender);
                            if (!smokeTest) saveOpeningCheckpoint(*cityRender, *assets, windowsPostLocoCheckpointScript);
                        }
                    };
                    auto& script = *cityRender->postLcFightScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {},
                                   false, &travel, playCue, &fight);
                    if (script.state(0) == RetailScriptState::locked) cityRender->postLcFightScript.reset();
                }
                if (cityRender->locoGuardScript) {
                    RetailMissionHooks guard;
                    bindMissionLifecycle(*cityRender, guard); // OG-147: ScriptManager's mission wrappers run Mission
                    guard.actorKilled = [&](std::string_view name) {
                        const auto found = playback.locoOpponents.find(name);
                        return found != playback.locoOpponents.end() && found->second.health == 0;
                    };
                    guard.clearKilledTarget = [&](std::string_view) {
                        playback.locoLockTarget.reset();
                        cityRender->locoGuardMarked = false;
                    };
                    // OG-261: WaitKilled's showHighlight(guard, 0) + displayOnMinimap(guard, true) (the
                    // adapter's markLockTarget, as at WaitForLock 108): the guard's minimap target.
                    guard.markLockTarget = [&](std::string_view, bool marked) { cityRender->locoGuardMarked = marked; };
                    auto& script = *cityRender->locoGuardScript;
                    RetailTravelHooks scriptWorld;
                    bindRetailScriptWorld(*cityRender, scriptWorld);
                    script.execute(0, static_cast<int32_t>(std::clamp(delta, 0., 1000.)), 0,
                                   [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &scriptWorld, playCue, &guard);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->locoGuardScript.reset();
                        cityRender->locoCooperPending = true;
                    }
                }
                if (cityRender->taggedFightScript && !cityRender->script19FightFadeMs) {
                    const auto getOpponent = [&](std::string_view name) -> CityFightOpponent& {
                        const auto found = playback.locoOpponents.find(name);
                        if (found == playback.locoOpponents.end())
                            throw std::logic_error("Missing retail tagged fight target.");
                        return found->second;
                    };
                    RetailMissionHooks fight;
                    bindMissionLifecycle(*cityRender, fight); // OG-149: the Mission owns the conditions at this site too
                    fight.tutorialsEnabled = [] { return true; };
                    bindCityScriptTutorialMenu(*cityRender, fight, &CityRender::basketballTutorialVisible); // OG-331
                    fight.setFightSide = [&](std::string_view name, bool friendly) {
                        auto& opponent = getOpponent(name);
                        opponent.side = friendly ? CityFightOpponent::Side::friendly : CityFightOpponent::Side::hostile;
                        opponent.faction = friendly ? 1 : 2; // AttackAsGood/Bad's NPC +424 store (0x33acbc / 0x33ac90)
                        const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                        opponent.scriptedMelee = !cityRender->script36SecondFight ||
                            !route.script36Reinforcements.npcWeapons.count(std::string(name));
                    };
                    fight.clearActorAttacks = [&] {
                        for (auto& [name, opponent] : playback.locoOpponents) {
                            opponent.attacking = false;
                            opponent.punchMs.reset();
                            opponent.rangedTarget.reset();
                            opponent.pose.walking = false;
                        }
                    };
                    fight.tagKillTarget = [&](std::string_view name) {
                        getOpponent(name).taggedForKill = true;
                    };
                    fight.actorKilled = [&](std::string_view name) {
                        return getOpponent(name).health == 0;
                    };
                    fight.clearKilledTarget = [&](std::string_view name) {
                        getOpponent(name).taggedForKill = false;
                    };
                    fight.disableActor = [&](std::string_view name, bool immediate) {
                        auto& opponent = getOpponent(name);
                        opponent.disabled = immediate;
                        opponent.disablePending = !immediate;
                    };
                    RetailTravelHooks travel;
                    if (cityRender->missionTitleIndex == 9) {
                        fight.showObjective = [&](uint32_t) { cityRender->script19FightObjectiveActive = false; };
                        travel.setActive = [&](std::string_view, bool active) {
                            if (active) cityRender->script19ReturnMarker = cityRender->payphoneGameplayMs.value_or(0);
                            else cityRender->script19ReturnMarker.reset();
                        };
                    }
                    auto& script = *cityRender->taggedFightScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, static_cast<int32_t>(std::clamp(delta, 0., 1000.)), 0,
                                   [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &travel, playCue, &fight);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->taggedFightScript.reset();
                        if (cityRender->missionTitleIndex == 12) {
                            for (auto& [name, opponent] : playback.locoOpponents) {
                                opponent.scriptedMelee = false;
                                opponent.punchMs.reset();
                                opponent.pose.walking = false;
                            }
                        }
                        if (cityRender->missionTitleIndex == 9 && !cityRender->taggedFightNextScene) {
                            cityRender->pendingHummerCinematic =
                                &cityRender->opening.payphone->postFight.nextCheckpoint->script19Closing;
                            cityRender->hummerArrivalFadeMs = 0;
                            // OG-291: script 19 105-110: WaitCheckpoint(Checkpoint_C2M101), FadeOut, Wait,
                            // MissionClearConditions, Release(aPimpCarF_00), cinematic start; no
                            // StopObject. The stop is the WaitCheckpoint's own: Checkpoint_C2M101's +96
                            // (stops player) is set, so the VM's case 64 (0x33a8fe) already called
                            // PlayerTest::Stop through travel.stopObject when the script locked.
                        }
                        if (cityRender->taggedFightNextScene) {
                            cityRender->pendingHummerCinematic = std::exchange(cityRender->taggedFightNextScene, nullptr);
                            if (cityRender->pendingHummerCinematic ==
                                &cityRender->opening.payphone->postFight.nextCheckpoint->script19Interlude) {
                                cityRender->script19FightObjectiveActive = false;
                                cityRender->hummerArrivalFadeMs = 0;
                            } else {
                                if (cityRender->pendingHummerCinematic ==
                                    &cityRender->opening.payphone->postFight.nextCheckpoint->script19SecondDebrief)
                                    cityRender->script19FightObjectiveActive = false;
                                // OG-176: no exit here; the scene's own MoveTo(Player), if it has one, is
                                // the exit (teleportCityPlayer).
                                stopSeatedPlayerBefore(*cityRender, cityRender->pendingHummerCinematic);
                                if (cityRender->pendingHummerCinematic ==
                                    &cityRender->opening.payphone->postFight.nextCheckpoint->script36Closing)
                                    cityRender->hummerArrivalFadeMs = 0;
                            }
                        }
                    }
                }
                if (cityRender->script36PickupScript) {
                    auto& juan = playback.locoOpponents.at("Juan_00");
                    const auto& scene = *cityRender->script36Debrief;
                    cityRender->script36PickupMs += delta;
                    const auto time = scene.durationMs + cityRender->script36PickupMs;
                    const auto& run = scene.motions.back().travel;
                    if (time >= run.startMs) {
                        juan.pose.position = cityCinematicTravelPosition(run, time);
                        juan.pose.walking = time < run.startMs + run.durationMs;
                        juan.pose.clipTimeMs += delta;
                    }
                    RetailMissionHooks mission;
                    bindMissionLifecycle(*cityRender, mission); // OG-147: ScriptManager's mission wrappers run Mission
                    mission.actorKilled = [&](std::string_view target) {
                        return target == "aPickup_00" && playback.vehicle && playback.vehicle->health <= 0;
                    };
                    // OG-306: WaitKilled (87) 0x33a526 on aPickup_00: the adapter's showHighlight(0) /
                    // displayOnMinimap(true) is markLockTarget(true), showHighlight(-1) / displayOnMinimap(false)
                    // clearKilledTarget. The program (57, 87, 99, 57; loadCityAssets checks it) has no other
                    // showHighlight caller: a hide through markLockTarget (WaitForLock 108) stays unbound.
                    mission.markLockTarget = [&](std::string_view target, bool marked) {
                        if (!marked)
                            throw RetailScriptError("unbound host: LevelObject::showHighlight 0x00316d09 (markLockTarget "
                                                    "hide of " + std::string(target) + " at the Script 36 pickup)");
                        markCityMissionCarKillTarget(*cityRender, target, true);
                    };
                    mission.clearKilledTarget = [&](std::string_view target) {
                        markCityMissionCarKillTarget(*cityRender, target, false);
                    };
                    auto& script = *cityRender->script36PickupScript;
                    RetailTravelHooks scriptWorld;
                    bindRetailScriptWorld(*cityRender, scriptWorld);
                    script.execute(0, static_cast<int32_t>(std::clamp(delta, 0., 1000.)), 0,
                        [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &scriptWorld, playCue, &mission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->script36PickupScript.reset();
                        cityRender->pendingHummerCinematic =
                            &cityRender->opening.payphone->postFight.nextCheckpoint->script36Reinforcements;
                    }
                }
                if (cityRender->locoCooperScript && playback.player && cityRender->locoCooper) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    auto& cooper = *cityRender->locoCooper;
                    const auto& position = playback.vehicle && playback.vehicle->occupied
                        ? playback.vehicle->position : playback.player->position;
                    RetailTravelHooks travel;
                    RetailMissionHooks escape;
                    bindMissionLifecycle(*cityRender, escape); // OG-147: ScriptManager's mission wrappers run Mission
                    escape.disableActor = [&](std::string_view name, bool) {
                        if (name == cityRender->opening.actors.at(*cityRender->cooperActor).name)
                            cityRender->cooperRemovalPending = true;
                        else if (name == route.targetVehicle) cityRender->hummerRemovalPending = true;
                    };
                    escape.finishMission = [&] {
                        // OG-147: MissionOver already ran Mission::end (RetailMissionHooks::mission).
                        if (route.cooperUnlockedScript == windowsPostCooperCheckpointScript) {
                            activatePostLcCheckpoint(*cityRender);
                            if (!smokeTest) saveOpeningCheckpoint(*cityRender, *assets, windowsPostCooperCheckpointScript);
                        }
                    };
                    auto& script = *cityRender->locoCooperScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {},
                                   false, &travel, playCue, &escape);
                    if (script.state(0) == RetailScriptState::locked) cityRender->locoCooperScript.reset();
                    else pursueCityVehicle(cooper, cityRender->terrain, position,
                                           route.locoCooperIntro.vehicleDrives.front().speedCmPerMs, delta);
                }
                if (cityRender->nextMissionScript) {
                    const auto& next = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const bool postLc = playback.openingMissionsPaid[1];
                    const auto currentCheckpoint = [&]() -> const CityCheckpoint& {
                        if (cityRender->script36Travel) return *next.script36TravelCheckpoint;
                        if (playback.openingMissionsPaid[11]) return *next.script33UnlockedCheckpoints[0];
                        if (playback.openingMissionsPaid[10]) return *next.script33Checkpoint;
                        if (cityRender->script32Unlocked) return *next.script32Checkpoint;
                        if (playback.openingMissionsPaid[6]) return *next.elToroCheckpoint;
                        if (postLc) return next.marker;
                        if (cityRender->weaponShopUnlocked) return *next.weaponShopEntranceMarker;
                        return cityRender->weaponShopApproach ? *next.weaponShopApproach : next.marker;
                    };
                    RetailTravelHooks travel;
                    travel.setActive = [&](std::string_view name, bool active) {
                        if (name != currentCheckpoint().name) return;
                        if (active) cityRender->nextMissionMarker = cityRender->payphoneGameplayMs.value_or(0);
                        else if (!cityRender->weaponShopUnlocked || postLc) cityRender->nextMissionMarker.reset();
                    };
                    // Shop::triggered: the player's interact press at the weapon shop entrance.
                    travel.shopTriggered = [&](std::string_view name) {
                        return name == next.weaponShopEntrance && enterShop;
                    };
                    auto& script = *cityRender->nextMissionScript;
                    RetailMissionHooks shop;
                    bindMissionLifecycle(*cityRender, shop); // OG-147: ScriptManager's mission wrappers run Mission
                    shop.tutorialsEnabled = [] { return true; };
                    bindCityScriptTutorialMenu(*cityRender, shop, &CityRender::weaponShopTutorialVisible); // OG-331
                    shop.setShopUnlocked = [&](std::string_view name, bool unlocked) {
                        if (name == next.weaponShopEntrance) cityRender->weaponShopUnlocked = unlocked;
                    };
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {},
                                   false, &travel, playCue, &shop);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->nextMissionScript.reset();
                        if (cityRender->script32Unlocked) {
                            cityRender->script32Unlocked = false;
                            cityRender->pendingHummerCinematic = &next.script32Intro;
                            cityRender->hummerArrivalFadeMs = 0;
                            // OG-178: script 32 1-3 (WaitCheckpoint, FadeOut, MoveTo(Player)) issues no
                            // StopObject; the teleport leaves a seated player's car as it is.
                        } else if (playback.openingMissionsPaid[11]) {
                            // OG-176: script 36's entrances are WaitCheckpoint, StopObject(Player) and
                            // FadeOut; the exit is the scene's MoveTo(Marker_Pedro_C3M2_01A/_02, Player).
                            cityRender->pendingHummerCinematic = cityRender->script36Travel
                                ? &next.script36Arrival : &next.script36Intro;
                            stopSeatedPlayerBefore(*cityRender, cityRender->pendingHummerCinematic);
                            cityRender->script36Travel = false;
                            cityRender->hummerArrivalFadeMs = 0;
                        } else if (playback.openingMissionsPaid[10]) {
                            // OG-176: script 33 opens with WaitCheckpoint, StopObject(Player), FadeOut and
                            // MissionStart; the exit is MoveTo(Marker_Pedro_C3M1_01A, Player) after the title.
                            cityRender->pendingHummerCinematic = &next.script33Intro;
                            stopSeatedPlayerBefore(*cityRender, cityRender->pendingHummerCinematic);
                            cityRender->hummerArrivalFadeMs = 0;
                        } else if (postLc) {
                            cityRender->missionTitleIndex = playback.openingMissionsPaid[9] ? 10 :
                                playback.openingMissionsPaid[8] ? 9 :
                                playback.openingMissionsPaid[7] ? 8 :
                                playback.openingMissionsPaid[6] ? 7 :
                                playback.openingMissionsPaid[5] ? 6 :
                                playback.openingMissionsPaid[4] ? 5 :
                                playback.openingMissionsPaid[3] ? 4 :
                                playback.openingMissionsPaid[2] ? 3 : 2;
                            if (nextMissionFadeDuration(*cityRender)) cityRender->nextMissionFadeMs = 0;
                            else beginMissionTitle(*cityRender);
                        } else if (cityRender->weaponShopUnlocked) {
                            cityRender->weaponShopOpen = true;
                            touch->startMenuPointer();
                            activateReturnToLc(*cityRender);
                        } else if (!cityRender->weaponShopApproach) {
                            cityRender->missionTitleIndex = 1;
                            if (next.fadeMs) cityRender->nextMissionFadeMs = 0;
                            else {
                                cityRender->missionTitleIndex = 1;
                                beginMissionTitle(*cityRender);
                            }
                        }
                    }
                }
                if (cityRender->achievements) {
                    if (playback.longestJumpMeters > previousJump)
                        cityRender->achievements->recordJump(playback.longestJumpMeters);
                    if (playback.visitedJumpRamps != previousRamps)
                        cityRender->achievements->recordJumpRamps(playback.visitedJumpRamps);
                    if (playback.highestVehicleSpeedKmh > previousSpeed)
                        cityRender->achievements->recordVehicleSpeed(playback.highestVehicleSpeedKmh);
                    if (playback.drivenKilometers > previousDistance)
                        cityRender->achievements->recordKilometerDriven();
                }
                if (playback.vehicle && !sceneEnded) {
                    if (cityRender->achievements)
                        cityRender->achievements->recordDamage(playback.vehicle->peakCollisionDamage);
                    const auto& actor = cityRender->opening.actors.at(*cityRender->opening.vehicleActor);
                    updateCityVehicleSuspension(actor, *playback.vehicle, cityPlaybackWheels(*cityRender), cityRender->terrain, delta);
                }
                // OG-148: the default touch receiver's CameraManager::processTouch/
                // processTouchRelease. The Windows camera input (right-button drag in 480x320
                // units, or the right stick) reports one summed displacement per frame: a frame
                // with movement is one touch event with id 0, the first still frame after it the
                // release. Taps arrive as release times; each is a zero-displacement touch and
                // its release at that time. Gamepad right-stick click performs the double-tap
                // action. The manager decides tap/double tap/drag with the original's thresholds.
                if (!sceneEnded) {
                    auto& world = cityRender->camera;
                    const auto scene = cityCameraScene(*cityRender);
                    const bool cameraCinematic = cinematic || postFight;
                    const auto flags240 = cityRender->scriptPlayerCar.flags240;
                    const auto now = static_cast<uint32_t>(GetTickCount64());
                    // PlayerTest::_SetTarget(0, true) also drops the payphone pursuer lock.
                    const auto clearedTarget = [&](bool wasVehicle) {
                        if (!wasVehicle) cityRender->payphoneTargetLocked = false;
                    };
                    const auto release = [&](uint32_t time) {
                        const bool wasVehicle = world.manager.mode == 2;
                        if (cityCameraRelease(world, scene, time, false, cameraCinematic, flags240) ==
                            RetailCameraReleaseAction::doubleTap)
                            clearedTarget(wasVehicle);
                    };
                    if (cameraDrag != std::array<float, 2>{}) {
                        cityCameraTouch(world, cameraDrag, now, false, cameraCinematic);
                        cityRender->cameraDragHeld = true;
                    } else if (std::exchange(cityRender->cameraDragHeld, false)) {
                        release(now);
                    }
                    for (const auto tap : cameraTaps) {
                        cityCameraTouch(world, {}, static_cast<uint32_t>(tap), false, cameraCinematic);
                        release(static_cast<uint32_t>(tap));
                    }
                    if (recenterCamera && !cameraCinematic && world.manager.touchScreenInputs) {
                        const bool wasVehicle = world.manager.mode == 2;
                        cityCameraDoubleTap(world, scene, flags240);
                        clearedTarget(wasVehicle);
                    }
                }
                if (cityRender->audio && (doorSounds.closed || doorSounds.opening)) {
                    try {
                        if (doorSounds.closed) cityRender->audio->play(CityDoorSounds::closeId, false);
                        if (doorSounds.opening) cityRender->audio->play(CityDoorSounds::openId, false);
                    } catch (const std::runtime_error& error) {
                        std::cerr << error.what() << '\n';
                    }
                }
                const bool payphoneActive = playback.payphoneActive;
                const bool payphoneReached = playback.payphoneReached;
                bindCityMission(*cityRender);
                if (!sceneEnded) playback.advancePayphone(cityRender->opening, delta, cityRender->mission, *cityRender->missionHost);
                // OG-180: script 17 follows the payphone WaitCheckpoint with StopObject(Player) (city_assets
                // checks it): the bound travel.stopObject (PlayerTest::Stop). It is no exit; the payphone
                // cinematic's MoveTo(Marker_C2M0_CAR_P, Player) is (teleportCityPlayer).
                if (!payphoneReached && playback.payphoneReached) stopCityObject(*cityRender, "Player");
                const bool nowOccupied = playback.vehicle && playback.vehicle->occupied;
                if (!sceneEnded && (cityRender->repairShop == RepairShop::approach || cityRender->repairShop == RepairShop::entrance)) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const auto inside = [](const CityCheckpoint& gate, const std::array<float, 3>& position) {
                        return std::hypot(position[0] - gate.position[0], position[1] - gate.position[1],
                                          position[2] - gate.position[2]) < gate.radius;
                    };
                    const auto& position = nowOccupied ? playback.vehicle->position : playback.player->position;
                    if (cityRender->repairShop == RepairShop::approach && inside(*route.repairShopApproach, position))
                        cityRender->repairShop = RepairShop::entrance;
                    if (cityRender->repairShop == RepairShop::entrance && nowOccupied &&
                        inside(*route.repairShopEntrance, position)) {
                        auto& car = *playback.vehicle;
                        if (car.health < car.maxHealth && car.maxHealth > 0 && !car.exploded) {
                            const auto loss = int64_t(car.maxHealth) - car.health;
                            const auto price = int64_t(route.repairPriceAtZeroHealth) * loss / car.maxHealth;
                            cityRender->repairQuote = static_cast<int32_t>(std::min<int64_t>(price, INT32_MAX));
                            if (cityRender->repairQuote <= playback.playerCash) {
                                car.speed = 0;
                                cityRender->repairShop = RepairShop::confirm;
                                touch->startMenuPointer();
                            }
                        } else if (car.health == car.maxHealth && !car.exploded) {
                            activateCarDelivery(*cityRender);
                        }
                        if (cityRender->repairShop != RepairShop::entrance) {
                            cityRender->repairTutorialVisible = false;
                            cityRender->repairShopMarker.reset();
                        }
                    }
                }
                if (cityRender->repairDriveScript || cityRender->deliveryScript || cityRender->elToroDriveScript) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const bool delivering = cityRender->deliveryScript.has_value();
                    const bool cooperDrive = cityRender->elToroDriveScript.has_value();
                    const auto& checkpoint = *(cooperDrive ? route.elToroDriveCheckpoint :
                        delivering ? route.deliveryCheckpoint : route.repairDriveCheckpoint);
                    auto& marker = cooperDrive ? cityRender->elToroDriveMarker :
                        delivering ? cityRender->deliveryMarker : cityRender->repairDriveMarker;
                    RetailTravelHooks travel;
                    travel.setActive = [&](std::string_view name, bool active) {
                        if (name != checkpoint.name) throw std::logic_error("Missing retail mission car drive marker.");
                        if (active) marker = cityRender->payphoneGameplayMs.value_or(0);
                        else marker.reset();
                    };
                    // OG-261: WaitCheckpointCar (105) disables the checkpoint while the player is out of the
                    // required car and tests LevelObject::isEnabled 0x31683d before enabling it again (the
                    // marker setActive drives, as at the van drive site), and highlights the car meanwhile
                    // (showHighlight 1 / -1), the same mission-car marker as the other drive sites.
                    travel.checkpointEnabled = [&](std::string_view name) -> std::optional<bool> {
                        if (name != checkpoint.name) return std::nullopt;
                        return marker.has_value();
                    };
                    travel.trackVehicle = [&](std::string_view, bool tracked) { playback.nextMissionVehicleAcquired = !tracked; };
                    auto& execution = cooperDrive ? cityRender->elToroDriveScript :
                        delivering ? cityRender->deliveryScript : cityRender->repairDriveScript;
                    auto& script = *execution;
                    bindRetailScriptWorld(*cityRender, travel);
                    // OG-261: WaitCheckpoint 0x33a8fe reads WantedLevelManager +8 when the player arrives
                    // and ScriptManager::message reaches Mission::message: the one Mission and manager.
                    RetailMissionHooks checkpointMission;
                    bindMissionLifecycle(*cityRender, checkpointMission);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &travel, playCue,
                                   &checkpointMission);
                    if (script.state(0) == RetailScriptState::locked) {
                        execution.reset();
                        if (cooperDrive) {
                            // OG-178: script 30 157-164: WaitCheckpointCar, StopObject(Player), FadeOut,
                            // MissionClearConditions, cinematic start, MoveTo(Marker_c2m8_CarStopped,
                            // aCooper_00). No Player MoveTo: the player stays in the Cooper.
                            // OG-291: the StopObject is the scene's derived entrance (script 30 158).
                            stopSeatedPlayerBefore(*cityRender, &route.elToroClosing);
                            cityRender->pendingHummerCinematic = &route.elToroClosing;
                        } else if (delivering) {
                            // OG-291: script 29 125-127: WaitCheckpointCar(CheckpointDrive_C2M701),
                            // MissionClearConditions, cinematic start; no StopObject. The stop is the
                            // WaitCheckpointCar's own: the checkpoint's +96 (stops player) is set, so the
                            // VM's case 105 (0x33a8fe) already called PlayerTest::Stop through
                            // travel.stopObject when the script locked.
                            clearCityMissionConditions(*cityRender);
                            cityRender->activeMissionCinematic = &route.deliveryClosing;
                            cityRender->postFightCinematic.emplace();
                        } else {
                            // OG-178: script 29 103-114: WaitCheckpointCar, cinematic start,
                            // StopObject(Player), no Player MoveTo: the player stays in the car.
                            // OG-291: the StopObject is the scene's derived entrance (script 29 105).
                            stopSeatedPlayerBefore(*cityRender, &route.repairArrival);
                            cityRender->pendingHummerCinematic = &route.repairArrival;
                        }
                    }
                }
                if (cityRender->elToroDestinationScript && playback.player) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const auto& target = *route.elToroDestination;
                    RetailTravelHooks travel;
                    travel.setActive = [&](std::string_view name, bool active) {
                        if (name != target.name) throw std::logic_error("Missing retail script 30 destination.");
                        if (active) cityRender->elToroDestinationMarker = cityRender->payphoneGameplayMs.value_or(0);
                        else cityRender->elToroDestinationMarker.reset();
                    };
                    auto& script = *cityRender->elToroDestinationScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    // OG-261: WaitCheckpoint 0x33a8fe reads WantedLevelManager +8 when the player arrives
                    // and ScriptManager::message reaches Mission::message: the one Mission and manager.
                    RetailMissionHooks checkpointMission;
                    bindMissionLifecycle(*cityRender, checkpointMission);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &travel, playCue,
                                   &checkpointMission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->elToroDestinationScript.reset();
                        // OG-178: script 30 21-26: WaitCheckpoint, StopObject(Player), cinematic start,
                        // MoveTo(Marker_C2M8P01, Player): the scene's teleport.
                        // OG-291: the StopObject is the scene's derived entrance (script 30 22).
                        stopSeatedPlayerBefore(*cityRender, &route.elToroArrival);
                        cityRender->pendingHummerCinematic = &route.elToroArrival;
                    }
                }
                if (cityRender->postBasketballRouteScript && playback.player) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const auto& target = *route.postBasketballDestination;
                    RetailTravelHooks travel;
                    travel.setActive = [&](std::string_view name, bool active) {
                        if (name != target.name) throw std::logic_error("Missing retail script 29 destination.");
                        if (active) cityRender->postBasketballMarker = cityRender->payphoneGameplayMs.value_or(0);
                        else cityRender->postBasketballMarker.reset();
                    };
                    auto& script = *cityRender->postBasketballRouteScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    // OG-261: WaitCheckpoint 0x33a8fe reads WantedLevelManager +8 when the player arrives
                    // and ScriptManager::message reaches Mission::message: the one Mission and manager.
                    RetailMissionHooks checkpointMission;
                    bindMissionLifecycle(*cityRender, checkpointMission);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &travel, playCue,
                                   &checkpointMission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->postBasketballRouteScript.reset();
                        stagePostBasketballVehicle(*cityRender);
                    }
                }
                if (cityRender->vanPoliceEscapeScript) {
                    RetailTravelHooks travel;
                    travel.trackVehicle = [&](std::string_view, bool tracked) { playback.nextMissionVehicleAcquired = !tracked; };
                    RetailMissionHooks mission;
                    bindMissionLifecycle(*cityRender, mission); // OG-147: ScriptManager's mission wrappers run Mission
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    mission.showObjective = [&](uint32_t id) {
                        if (id == route.vanEscapeClearedObjectiveId) cityRender->vanEscapeCleared = true;
                        else cityRender->vanEnteredForEscape = true;
                    };
                    auto& script = *cityRender->vanPoliceEscapeScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, static_cast<int32_t>(std::clamp(delta, 0., 1000.)), 0,
                                   [](const auto&, int32_t) { return false; }, [] {}, [] {},
                                   false, &travel, playCue, &mission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->vanPoliceEscapeScript.reset();
                        // OG-178: script 31 190-194: Wait 2000, cinematic start, StopObject(Player),
                        // Dialog, cinematic end. No exit: the player stays in the van.
                        // OG-291: the StopObject is the scene's derived entrance (script 31 192).
                        stopSeatedPlayerBefore(*cityRender, &route.vanEscapeDebrief);
                        cityRender->pendingHummerCinematic = &route.vanEscapeDebrief;
                    }
                }
                if (cityRender->vanPoliceWaitScript) {
                    auto& script = *cityRender->vanPoliceWaitScript;
                    RetailTravelHooks scriptWorld;
                    bindRetailScriptWorld(*cityRender, scriptWorld);
                    script.execute(0, static_cast<int32_t>(std::clamp(delta, 0., 1000.)), 0,
                                   [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &scriptWorld, playCue);
                    if (script.state(0) == RetailScriptState::locked) {
                        // OG-178: script 31 171-183: Wait 6000, cinematic start, the police scene. No
                        // Player command: the player stays where they are.
                        cityRender->vanPoliceWaitScript.reset();
                        cityRender->pendingHummerCinematic =
                            &cityRender->opening.payphone->postFight.nextCheckpoint->vanPoliceReveal;
                    }
                }
                if (cityRender->vanAcquisitionScript || cityRender->vanReentryScript || cityRender->vanHandshakeScript) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    RetailTravelHooks travel;
                    travel.trackVehicle = [&](std::string_view, bool tracked) { playback.nextMissionVehicleAcquired = !tracked; };
                    RetailMissionHooks mission;
                    bindMissionLifecycle(*cityRender, mission); // OG-149: the Mission owns the conditions at this site too
                    // OG-174: the acquisition's StopObject(aVan_00) is opcode 99 (0x33a280), which only
                    // calls LevelObject::Stop (Vehicle::Stop); travel.stopObject stops the van. The
                    // script's ActorGetOut is opcode 39 (0x33af0c), which this program does not contain.
                    const bool reentry = cityRender->vanReentryScript.has_value();
                    const bool afterHandshake = cityRender->vanHandshakeScript.has_value();
                    auto& execution = afterHandshake ? cityRender->vanHandshakeScript :
                        reentry ? cityRender->vanReentryScript : cityRender->vanAcquisitionScript;
                    // LevelObject::disable of the handshake actors (Disable, opcode 22).
                    mission.placeActor = [&](const CityScriptActorPlacement& placement) {
                        if (!afterHandshake || placement.action != CityScriptActorAction::disable)
                            throw RetailScriptError("unbound host: ScriptManager::moveObject/LevelObject::enable "
                                                    "outside the van handshake disable");
                        playback.locoOpponents.at(placement.actor).disabled = true;
                    };
                    auto& script = *execution;
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, static_cast<int32_t>(std::clamp(delta, 0., 1000.)), 0,
                                   [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &travel, playCue, &mission);
                    if (script.state(0) == RetailScriptState::locked) {
                        execution.reset();
                        if (afterHandshake) {
                            cityRender->activeMissionCinematic = &route.vanHandshakeBriefing;
                            cityRender->postFightCinematic.emplace();
                        } else if (reentry) {
                            playback.vehicle->speed = 0;
                            if (cityRender->vanDriveLeg == 3) {
                                clearCityMissionConditions(*cityRender);
                                cityRender->pendingHummerCinematic = &route.vanClosing;
                            } else {
                                cityRender->activeMissionCinematic = &route.vanReentryBriefing;
                                cityRender->postFightCinematic.emplace();
                            }
                        } else {
                            cityRender->pendingHummerCinematic = &route.vanBriefing;
                        }
                    }
                }
                if (cityRender->vanDriveScript) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const auto& checkpoint = vanDriveCheckpoint(route, cityRender->vanDriveLeg);
                    RetailTravelHooks travel;
                    travel.setActive = [&](std::string_view, bool active) {
                        if (active) cityRender->vanDriveMarker = cityRender->payphoneGameplayMs.value_or(0);
                        else cityRender->vanDriveMarker.reset();
                    };
                    // OG-174: the checkpoint's enabled flag is the marker setActive drives.
                    travel.checkpointEnabled = [&](std::string_view name) -> std::optional<bool> {
                        if (name != checkpoint.name) return std::nullopt;
                        return cityRender->vanDriveMarker.has_value();
                    };
                    // OG-174: WaitCheckpointCar (105) highlights aVan_00 while the player is not in it
                    // (showHighlight/displayOnMinimap 0x316d09) and shows the 0x3021-0x3024 messages
                    // through ScriptManager::message -> Mission::message, as at the other drive sites.
                    travel.trackVehicle = [&](std::string_view, bool tracked) { playback.nextMissionVehicleAcquired = !tracked; };
                    RetailMissionHooks mission;
                    bindMissionLifecycle(*cityRender, mission);
                    auto& script = *cityRender->vanDriveScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &travel, playCue,
                                   &mission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->vanDriveScript.reset();
                        const std::array arrivals{&route.vanArrival, &route.vanSecondArrival,
                                                  &route.vanThirdArrival, &route.vanFourthArrival};
                        // OG-178: script 31 27-35 / 75-82 / 158-164 / 196-205: WaitCheckpointCar,
                        // StopObject(aVan_00), FadeOut, cinematic start, MoveTo(Marker_C2M9P01/P02/P03/P04,
                        // Player): the scene's teleport takes the player out.
                        stopCityObject(*cityRender, "aVan_00");
                        cityRender->pendingHummerCinematic = arrivals.at(cityRender->vanDriveLeg);
                    }
                }
                if (cityRender->missionCarDriveScript) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const bool script20 = cityRender->missionTitleIndex == 10;
                    const bool script33 = cityRender->missionTitleIndex == 11;
                    const auto& checkpoint = *(script33 ? route.script33DriveCheckpoint :
                        script20 ? route.script20DriveCheckpoint : route.script19DriveCheckpoint);
                    RetailTravelHooks travel;
                    travel.trackVehicle = [&](std::string_view, bool tracked) { playback.nextMissionVehicleAcquired = !tracked; };
                    travel.setActive = [&](std::string_view, bool active) {
                        if (active) cityRender->missionCarDriveMarker = cityRender->payphoneGameplayMs.value_or(0);
                        else cityRender->missionCarDriveMarker.reset();
                    };
                    RetailMissionHooks mission;
                    bindMissionLifecycle(*cityRender, mission); // OG-149: the Mission owns the conditions at this site too
                    mission.showObjective = [&](uint32_t) { cityRender->missionCarDriveObjectiveActive = true; };
                    auto& script = *cityRender->missionCarDriveScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {}, false,
                                   &travel, playCue, &mission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->missionCarDriveScript.reset();
                        cityRender->pendingHummerCinematic = script33 ? &route.script33RaceIntro :
                            script20 ? &route.script20Arrival : &route.script19Arrival;
                        cityRender->hummerArrivalFadeMs = 0;
                        // OG-178: only script 33 stops the car here (33:81 WaitCheckpointCar, 82
                        // StopObject(aLincoln_00), read by city_assets as raceClearSeats). Script 19
                        // stops the player after its fade and wait (19:32, the pending block); script
                        // 20 issues no StopObject before its MoveTo(Player) teleport (20:30-33).
                        if (script33) stopCityObject(*cityRender, "aLincoln_00");
                    }
                }
                if (cityRender->postBasketballVehicleScript) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    RetailTravelHooks travel;
                    travel.trackVehicle = [&](std::string_view name, bool tracked) {
                        if (name == route.postBasketballVehicle) playback.nextMissionVehicleAcquired = !tracked;
                    };
                    RetailMissionHooks mission;
                    bindMissionLifecycle(*cityRender, mission); // OG-149: the Mission owns the conditions at this site too
                    auto& script = *cityRender->postBasketballVehicleScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {},
                                   false, &travel, playCue, &mission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->postBasketballVehicleScript.reset();
                        playback.vehicle->speed = 0;
                        cityRender->activeMissionCinematic = &route.postBasketballAmbush;
                        cityRender->postFightCinematic.emplace();
                    }
                }
                if (cityRender->basketballRouteScript && playback.player) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const auto& target = *route.basketballCheckpoint;
                    RetailTravelHooks travel;
                    travel.setActive = [&](std::string_view name, bool active) {
                        if (name != target.name) throw std::logic_error("Missing retail basketball marker.");
                        if (active) cityRender->basketballMarker = cityRender->payphoneGameplayMs.value_or(0);
                        else cityRender->basketballMarker.reset();
                    };
                    auto& script = *cityRender->basketballRouteScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    // OG-261: WaitCheckpoint 0x33a8fe reads WantedLevelManager +8 when the player arrives
                    // and ScriptManager::message reaches Mission::message: the one Mission and manager.
                    RetailMissionHooks checkpointMission;
                    bindMissionLifecycle(*cityRender, checkpointMission);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &travel, playCue,
                                   &checkpointMission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->basketballRouteScript.reset();
                        // OG-178: script 28 21-41: WaitCheckpoint, StopObject(Player), FadeOut, Wait,
                        // cinematic start ... cinematic end. No Player MoveTo: no exit.
                        // OG-291: the StopObject is the scene's derived entrance (script 28 22).
                        stopSeatedPlayerBefore(*cityRender, &route.basketballArrival);
                        cityRender->pendingHummerCinematic = &route.basketballArrival;
                    }
                }
                if (cityRender->postLcWalkScript) {
                    const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const auto& checkpoints = route.postLcWalkCheckpoints;
                    size_t releasedCheckpoint = 0;
                    RetailTravelHooks travel;
                    travel.setActive = [&](std::string_view name, bool active) {
                        const auto found = std::find_if(checkpoints.begin(), checkpoints.end(),
                            [&](const auto& checkpoint) { return checkpoint && checkpoint->name == name; });
                        if (found == checkpoints.end()) throw std::logic_error("Missing retail Loco walking checkpoint.");
                        if (active) {
                            cityRender->postLcWalkMarker = CityRender::WalkingMarker{
                                static_cast<size_t>(found - checkpoints.begin()), cityRender->payphoneGameplayMs.value_or(0)};
                            cityRender->lastMinimapTarget.reset();
                        } else {
                            releasedCheckpoint = static_cast<size_t>(found - checkpoints.begin());
                            cityRender->postLcWalkMarker.reset();
                        }
                    };
                    auto& script = *cityRender->postLcWalkScript;
                    bindRetailScriptWorld(*cityRender, travel);
                    // OG-261: WaitCheckpoint 0x33a8fe reads WantedLevelManager +8 when the player arrives
                    // and ScriptManager::message reaches Mission::message: the one Mission and manager.
                    RetailMissionHooks checkpointMission;
                    bindMissionLifecycle(*cityRender, checkpointMission);
                    script.execute(0, 0, 0, [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &travel, playCue,
                                   &checkpointMission);
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->postLcWalkScript.reset();
                        clearCityMissionConditions(*cityRender);
                        cityRender->activeMissionCinematic = releasedCheckpoint == 1 ? &route.postLcPhone : &route.postLcFightIntro;
                        cityRender->postFightCinematic.emplace();
                    }
                }
                if (cityRender->hummerRouteScript) {
                    const auto& mission = *cityRender->opening.payphone->postFight.nextCheckpoint;
                    const bool cooperNextDrive = cityRender->missionTitleIndex == 4;
                    const auto& checkpoint = *(cooperNextDrive ? mission.cooperNextDriveCheckpoint :
                        cityRender->postLcIntroFinished ? mission.postLcDriveCheckpoint :
                        cityRender->returningToLc ? mission.returnToLcCheckpoint :
                        cityRender->weaponShopDrive ? mission.weaponShopDriveCheckpoint : mission.vehicleCheckpoint);
                    const auto& vehicleName = cityRender->opening.actors.at(*cityRender->opening.vehicleActor).name;
                    RetailTravelHooks travel;
                    travel.trackVehicle = [&](std::string_view name, bool tracked) {
                        if (name == mission.targetVehicle && !tracked) playback.nextMissionVehicleAcquired = true;
                    };
                    travel.setActive = [&](std::string_view name, bool active) {
                        if (name != checkpoint.name) return;
                        if (active) cityRender->hummerRouteMarker = cityRender->payphoneGameplayMs.value_or(0);
                        else cityRender->hummerRouteMarker.reset();
                    };
                    auto& script = *cityRender->hummerRouteScript;
                    RetailMissionHooks tutorials;
                    bindMissionLifecycle(*cityRender, tutorials); // OG-149: the Mission owns the conditions at this site too
                    tutorials.tutorialsEnabled = [] { return true; };
                    tutorials.blockingTutorial = [&](const CityScriptTutorial&) {
                        const bool dismissed = cityRender->hummerTutorialVisible && (pressed || interact || skip);
                        cityRender->hummerTutorialVisible = !dismissed;
                        return dismissed;
                    };
                    bindRetailScriptWorld(*cityRender, travel);
                    script.execute(0, static_cast<int32_t>(std::clamp(delta, 0., 1000.)), 0,
                                   [](const auto&, int32_t) { return false; }, [] {}, [] {}, false, &travel, playCue, &tutorials);
                    if (nowOccupied && vehicleName == mission.targetVehicle)
                        playback.nextMissionVehicleAcquired = true;
                    if (script.state(0) == RetailScriptState::locked) {
                        cityRender->hummerRouteScript.reset();
                        // OG-178: each drive ends with WaitCheckpointCar and StopObject(aHummer_00); none
                        // exits the car. The exit, where there is one, is the scene's MoveTo(Player):
                        // - script 27 21-43: cinematic start, MoveTo(Marker_C2M5P00, Player);
                        // - script 25 46-77: CarDriveTo(aHummer_00), Disable(aHummer_00),
                        //   MoveTo(Marker_C2M2p, Player);
                        // - script 18 112-124 (weapon shop): MoveTo(Marker_C2M1p0, Player);
                        // - script 18 81-111 (pier): no Player MoveTo and no cinematic end before the
                        //   next drive, so the player stays in the Hummer;
                        // - script 18 151-161 (LC): FadeOut and Wait first (returnToLcFadeMs).
                        if (cooperNextDrive) {
                            stopCityObject(*cityRender, mission.targetVehicle);
                            cityRender->pendingHummerCinematic = &mission.cooperNextArrival;
                        } else if (cityRender->postLcIntroFinished) {
                            stopCityObject(*cityRender, mission.targetVehicle);
                            cityRender->pendingHummerCinematic = &mission.postLcAmbush;
                        } else if (cityRender->returningToLc) {
                            cityRender->returnToLcFadeMs = 0;
                            cityRender->pendingHummerCinematic = &mission.lcClosingCinematic;
                        } else {
                            stopCityObject(*cityRender, mission.targetVehicle);
                            cityRender->pendingHummerCinematic = cityRender->weaponShopDrive
                                ? &mission.weaponShopCinematic : &mission.pierCinematic;
                        }
                    }
                }
                if (cityRender->radio && !sceneEnded) {
                    try {
                        if (occupied != nowOccupied) {
                            if (nowOccupied) {
                                const auto& vehicle = cityRender->opening.actors[*cityRender->opening.vehicleActor];
                                if (vehicle.radioStation) cityRender->radio->start(*vehicle.radioStation);
                            } else {
                                cityRender->radio->stop();
                            }
                        }
                        if (nowOccupied) {
                            cityRender->radio->change(radioStep);
                            cityRender->radio->update();
                        }
                    } catch (const std::runtime_error& error) {
                        cityRender->radio->stop();
                        std::cerr << error.what() << '\n';
                    }
                }
                if (!reached && playback.timeAfterCheckpointMs)
                    std::cout << "Reached retail checkpoint " << cityRender->opening.checkpoint->name << ".\n" << std::flush;
                if (occupied != nowOccupied)
                    std::cout << (nowOccupied ? "Entered " : "Exited ")
                              << cityRender->opening.actors[*cityRender->opening.vehicleActor].name << ".\n" << std::flush;
                if (!payphoneActive && playback.payphoneActive)
                    std::cout << "Activated retail payphone checkpoint.\n" << std::flush;
                if (!payphoneReached && playback.payphoneReached)
                    std::cout << "Reached retail checkpoint " << cityRender->opening.payphone->destination.name << ".\n" << std::flush;
            }
            const bool missionAlreadyFailed = playback.missionFailure.has_value();
            const bool vehicleAlreadyExploded = playback.vehicle && playback.vehicle->exploded;
            if (cityRender->postLcTailMs) {
                const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                const auto& tail = route.postLcTail;
                auto& time = *cityRender->postLcTailMs;
                if (!playback.missionFailure && playback.player) {
                    time = std::min(time + (postFight ? 0 : delta), double(tail.durationMs));
                    if (time >= tail.durationMs) {
                        clearCityMissionConditions(*cityRender);
                        cityRender->postLcTailMs.reset();
                        cityRender->postLcAmbushFinished = false;
                        cityRender->activeMissionCinematic = &route.postLcConfrontation;
                        cityRender->postFightCinematic.emplace();
                    }
                    // OG-149: the tail's StayBetween is evaluated by Mission::update state 4
                    // (cityMissionConditionFrame tracks the tailing actors at postLcTailMs); OG-264: it
                    // drives CityRender::hud's +152 SpyGauge, which presentCity draws.
                }
            } else playback.updateMission(cityRender->opening, delta, cityRender->mission);
            updateCityMissionCarExplosion(*cityRender, delta); // OG-294
            // OG-149: a Mission::fail this frame (failures + 1) that no production failure source
            // reported is Mission::update's failing condition (lastFailureCause = cause()) or a
            // script's MissionFail; the production failure screen presents it with failureCause.
            const bool missionFailedItself =
                playback.presentMissionFailure(cityRender->mission, cityRender->missionFailuresPresented);
            if (!postFight && playback.script33Race && !playback.script33Race->finished && !playback.missionFailure) {
                auto& race = *playback.script33Race;
                const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                const auto* car = playback.vehicle && !playback.vehicle->exploded ? &*playback.vehicle : nullptr;
                if (race.update(route, cityRender->terrain, car, delta))
                    playCue({0, 211, CityAudioAction::playOnce});
                if (race.finished) {
                    if (race.rank == 1) {
                        // OG-178: script 33 100-112: wait race end, StopObject(Player), MissionClearConditions,
                        // StopObject(aPimpCar_00), FadeOut, Disable(aPimpCar_00), MoveTo(Marker_Pedro_C3M1_03,
                        // Player), cinematic start: the closing scene's teleport takes the player out.
                        // OG-291: the StopObject is the scene's derived entrance (script 33 102).
                        stopSeatedPlayerBefore(*cityRender, &route.script33Closing);
                        clearCityMissionConditions(*cityRender);
                        cityRender->pendingHummerCinematic = &route.script33Closing;
                    } else {
                        playback.missionFailure = -1;
                        ++playback.missionFailureCount;
                    }
                }
            }
            if (cityRender->postFightCinematic && playback.script33Race) {
                const auto& route = *cityRender->opening.payphone->postFight.nextCheckpoint;
                if (cityRender->activeMissionCinematic == &route.script33Closing &&
                    std::any_of(route.script33Closing.placements.begin(), route.script33Closing.placements.end(),
                        [&](const auto& cue) {
                            return cue.actor == route.script33Rival && !cue.visible &&
                                cue.timeMs <= cityRender->postFightCinematic->elapsedMs();
                        }))
                    playback.script33Race.reset();
            }
            if (!playback.nextMissionVehicleActive) updateVehicleEffects(*cityRender, delta);
            if (cityRender->audio && cityRender->opening.vehicleActor) {
                const auto& actor = cityRender->opening.actors.at(*cityRender->opening.vehicleActor);
                const auto& car = playback.vehicle;
                const bool running = actor.gearProfile && actor.v6EngineSpeedRange && car &&
                    car->occupied && !car->exploded && !playback.missionFailure;
                try {
                    cityRender->audio->updateV6Engine(running,
                        running ? car->v6EngineRpm(*actor.gearProfile, *actor.v6EngineSpeedRange) : 1000,
                        running && input[1] * car->speed >= 0 ? std::abs(input[1]) : 0);
                } catch (const std::runtime_error& error) {
                    std::cerr << error.what() << '\n';
                }
            }
            const bool onFire = playback.vehicle &&
                playback.vehicle->damageEffect() == CityVehiclePose::DamageEffect::fire;
            if (cityRender->audio && cityRender->fireSoundActive != onFire) {
                cityRender->fireSoundActive = onFire;
                try {
                    if (onFire) cityRender->audio->play(CityVehiclePose::fireSoundId, true);
                    else cityRender->audio->stop(CityVehiclePose::fireSoundId);
                } catch (const std::runtime_error& error) {
                    std::cerr << error.what() << '\n';
                }
            }
            if (!vehicleAlreadyExploded && playback.vehicle && playback.vehicle->exploded && cityRender->audio) {
                try {
                    cityRender->audio->play(CityVehiclePose::explosionSoundId, false);
                } catch (const std::runtime_error& error) {
                    std::cerr << error.what() << '\n';
                }
            }
            if ((cityRender->postLcFightScript || cityRender->locoGuardScript || cityRender->taggedFightScript ||
                 cityRender->script20RetreatScript ||
                 cityRender->vanProtectionScript) &&
                !playback.missionFailure &&
                playback.playerHealth == 0) {
                playback.missionFailure = -1;
                ++playback.missionFailureCount;
                // OG-147: PlayerTest flags240 0x4000: ScriptManager::update's s_failure 5 path.
                cityRender->playerDeathFailure = true;
            }
            if (!missionAlreadyFailed && playback.missionFailure) {
                // OG-147: a lost race fails the running Mission (Mission::fail 0x335d8d: state 4 -> 6,
                // failures + 1), which the next ScriptManager::update turns into the s_failure 1 path.
                // A death takes the s_failure 5 path instead. OG-149: a failing condition already ran
                // Mission::fail inside Mission::update (missionFailedItself).
                if (!cityRender->playerDeathFailure && !missionFailedItself && cityRender->missionHost)
                    cityRender->mission.fail(*cityRender->missionHost);
                if (cityRender->radio) cityRender->radio->stop();
                try {
                    if (cityRender->audio) cityRender->audio->play(22, false);
                } catch (const std::runtime_error& error) {
                    std::cerr << error.what() << '\n';
                }
                std::cout << "Opening mission failed with cause " << *playback.missionFailure
                          << " (attempt " << playback.missionFailureCount << ").\n" << std::flush;
            }
            if (cityRender->payphoneGameplayMs && !cityRender->postFightCinematic) {
                cityRender->healthBlink.update(playback.playerHealth, delta);
            }
            updateCityHud(*cityRender, delta);
            presentCity(*cityRender, info.imageExtent, nullptr, static_cast<uint32_t>(std::clamp(delta, 0., 250.)));
            if (previous < cityRender->opening.handoffMs && playback.elapsedMs >= cityRender->opening.handoffMs)
                std::cout << "Started the visual track of retail script " << cityRender->opening.nextScript
                          << " at " << cityRender->opening.handoffMs << " ms.\n" << std::flush;
            return playback.elapsedMs >= cityRender->opening.durationMs && !walking;
        }
        if (menu) {
            for (const auto& event : touch->menuPointerEvents())
                menu->pointer(event.x, event.y, event.down);
            touch->clearMenuPointerEvents();
            if (!smokeTest) touch->pollGamepad(window);
            menu->navigate(touch->takeMenuNavigation());
            menu->advance(milliseconds);
            // OG-398: Widgets::Language::OnEvent 0x2efc31 switches the application StringManager's pack (and saves
            // it with the preferences); the game load reads the language from that pack.
            language = retailLanguagePacks.at(static_cast<size_t>(application->strings().currentPack()));
            if (menu->takeExitRequest()) {
                PostQuitMessage(0);
                return true;
            }
            const bool continueGame = menu->takeContinueRequest();
            if (openingSmokeTest || continueGame || menu->takeNewGameRequest()) {
                if (retailSession) {
                    // OG-284: Menus::MainMenu::Notify 0x2ea478's load start: MainMenu +0x68 (Continue only), then
                    // StateMachine::switchState<GSLoading> 0x2e7479 on the application StateMachine over a
                    // production RetailWorldSession; the menu runtime stays the application's MenuManager.
                    applicationWorld = std::make_unique<ApplicationWorld>(*application, *assets, *touch, *menu,
                                                                          *applicationHud, gameRandom48,
                                                                          *deviceVirtualTimer, continueGame);
                    touch->clearMenuPointerEvents();
                    menu->enterGame();
                    applicationWorld->enterLoading();
                    std::cout << "Entered GSLoading on the application StateMachine over a RetailWorldSession ("
                              << (continueGame ? "Continue" : "New Game") << ").\n" << std::flush;
                    return false;
                }
                try {
                    // GS3DStuff::load step 11's ScriptManager::loadScript, then (Continue) loadGame(false):
                    // SaveGame::LoadAndApply over that ScriptManager (findScript bounds it at +8).
                    auto scriptProgram = loadCityScriptProgram(*assets);
                    std::optional<RetailSavedState> checkpoint;
                    if (continueGame) {
                        checkpoint = readWindowsOpeningCheckpoint(*assets, static_cast<int32_t>(scriptProgram.size()));
                        if (!checkpoint) throw std::runtime_error("The Windows checkpoint is missing.");
                        // OG-315: the restored running scripts must have a production site before the load.
                        requireWindowsCheckpointHandoff(*checkpoint);
                    }
                    const auto city = loadCityAssets(*assets);
                    // OG-389: the load's one animation-library owner (CResFileManager stand-in), shared by the
                    // opening, the SpawnPoint actors / cars and Vehicle::loadExplosion's CColladaDatabase.
                    RetailColladaAnimatorDatabase animators(*assets);
                    const auto opening = loadCityOpening(*assets, city, language, animators);
                    const auto size = info.imageExtent;
                    auto geometry = prepareCityView(city, opening);
                    auto render = std::make_unique<CityRender>(vk);
                    render->random48 = &gameRandom48; // OG-332
                    render->camera.random = &gameRandom48; // OG-345: CameraManager::update's shake
                    render->animatorDatabase.emplace(std::move(animators)); // OG-294: Vehicle::loadExplosion's CColladaDatabase
                    // OG-306: GS3DStuff::load step 11's LevelObject::loadHighlights 0x316a85 ("./Highlights.array"):
                    // findOrCreatePool(name, 6, CGameFactory) per highlight scene, then s_highlightsIcons.
                    render->levelObjectHighlights =
                        std::make_unique<CityRender::LevelObjectHighlights>(*render->animatorDatabase, *assets);
                    retailLoadHighlights(*assets, "./Highlights.array", render->levelObjectHighlights->pools,
                                         render->levelObjectHighlights->gameFactory, render->levelObjectHighlights->tables);
                    render->factions.init(); // the world load's PlayerTest ctor: Factions::init (0x3039e6)
                    render->opening = opening;
                    try {
                        render->achievements.emplace(readRetailAchievements(*assets));
                    } catch (const std::runtime_error& error) {
                        std::cerr << "Could not load retail achievements. " << error.what() << '\n';
                    }
                    bindCityWanted(*render);
                    render->startup.emplace(std::move(scriptProgram), opening.startupScript);
                    render->scriptObjects.emplace(buildRetailScriptObjectIndex(city, loadCityMetatypeCatalog(*assets)));
                    render->retailFrameRate = retailFrameRate;
                    const bool hasRadio = opening.vehicleActor && opening.actors[*opening.vehicleActor].radioStation;
                    render->audio = std::make_unique<RetailAudio>(*assets);
                    try {
                        const std::unique_ptr<IFileStream> file(assets->openSavedFile(retailPreferencesFilename));
                        if (file) {
                            const auto preferences = readRetailAudioPreferences(*file);
                            render->audio->setBusVolumes(preferences.effects, preferences.music);
                        }
                    } catch (const std::runtime_error& error) {
                        std::cerr << "Could not load retail audio preferences: " << error.what() << '\n';
                    }
                    if (openingSmokeTest) render->audio->setBusVolumes(0, 0);
                    if (hasRadio) {
                        try {
                            render->radio = std::make_unique<RadioPlayback>(*render->audio, loadRetailRadio(*assets));
                        } catch (const std::runtime_error& error) {
                            std::cerr << error.what() << '\n';
                        }
                    }
                    render->checkpointFirstSurface = geometry.checkpointFirstSurface;
                    render->payphoneFirstSurface = geometry.payphoneFirstSurface;
                    render->vehicleObjectiveFirstSurface = geometry.vehicleObjectiveFirstSurface;
                    render->nextMissionFirstSurface = geometry.nextMissionFirstSurface;
                    render->hummerRouteFirstSurface = geometry.hummerRouteFirstSurface;
                    render->weaponShopDriveFirstSurface = geometry.weaponShopDriveFirstSurface;
                    render->weaponShopApproachFirstSurface = geometry.weaponShopApproachFirstSurface;
                    render->weaponShopEntranceFirstSurface = geometry.weaponShopEntranceFirstSurface;
                    render->returnToLcFirstSurface = geometry.returnToLcFirstSurface;
                    render->postLcDriveFirstSurface = geometry.postLcDriveFirstSurface;
                    render->cooperNextDriveFirstSurface = geometry.cooperNextDriveFirstSurface;
                    render->basketballFirstSurface = geometry.basketballFirstSurface;
                    render->postBasketballFirstSurface = geometry.postBasketballFirstSurface;
                    render->repairDriveFirstSurface = geometry.repairDriveFirstSurface;
                    render->repairShopFirstSurface = geometry.repairShopFirstSurface;
                    render->deliveryFirstSurface = geometry.deliveryFirstSurface;
                    render->elToroFirstSurface = geometry.elToroFirstSurface;
                    render->elToroDestinationFirstSurface = geometry.elToroDestinationFirstSurface;
                    render->elToroDriveFirstSurface = geometry.elToroDriveFirstSurface;
                    render->vanDriveFirstSurface = geometry.vanDriveFirstSurface;
                    render->vanSecondDriveFirstSurface = geometry.vanSecondDriveFirstSurface;
                    render->vanThirdDriveFirstSurface = geometry.vanThirdDriveFirstSurface;
                    render->vanFourthDriveFirstSurface = geometry.vanFourthDriveFirstSurface;
                    render->script19DriveFirstSurface = geometry.script19DriveFirstSurface;
                    render->script19ReturnFirstSurface = geometry.script19ReturnFirstSurface;
                    render->script20DriveFirstSurface = geometry.script20DriveFirstSurface;
                    render->script32FirstSurface = geometry.script32FirstSurface;
                    render->script33FirstSurface = geometry.script33FirstSurface;
                    render->script33DriveFirstSurface = geometry.script33DriveFirstSurface;
                    render->script33RaceFirstSurface = geometry.script33RaceFirstSurface;
                    render->script33UnlockedFirstSurfaces = geometry.script33UnlockedFirstSurfaces;
                    render->script36TravelFirstSurface = geometry.script36TravelFirstSurface;
                    render->script37FirstSurface = geometry.script37FirstSurface;
                    render->postLcWalkFirstSurfaces = geometry.postLcWalkFirstSurfaces;
                    const auto appendOverlay = [&](float left, float right, float top, float bottom) {
                        const auto vertex = static_cast<uint32_t>(geometry.vertices.size());
                        const CityVertex a{{left, top, 0}, {0, 0}}, b{{right, top, 0}, {1, 0}};
                        const CityVertex c{{left, bottom, 0}, {0, 1}}, d{{right, bottom, 0}, {1, 1}};
                        geometry.vertices.insert(geometry.vertices.end(), {a, b, c, c, b, d});
                        return vertex;
                    };
                    if (render->startup || !opening.dialogue.empty() || opening.vehicleProtection)
                        render->cinematicBarsVertex = appendOverlay(-1, 1, -1, 1);
                    render->hudMessageVertex = appendOverlay(-1, 1, -1, 1);
                    render->cinematicSkipVertex = appendOverlay(2.f * skipLeft / 480 - 1, 1, -1,
                                                                2.f * skipHeight / 320 - 1);
                    if (opening.vehicleProtection && !opening.vehicleProtection->failureTitle.empty())
                        render->failureTitleVertex = appendOverlay(-0.9f, 0.9f, -0.2125f, 0.2125f);
                    if (opening.vehicleProtection && !opening.vehicleProtection->failurePrompt.empty())
                        render->failurePromptVertex = appendOverlay(-0.9f, 0.9f, 0.5125f, 0.9375f);
                    if (!opening.dialogue.empty() || opening.checkpoint) {
                        constexpr float left = -0.9f, right = 0.9f, top = 0.5125f, bottom = 0.9375f;
                        render->captionVertex = appendOverlay(left, right, top, bottom);
                    }
                    if (opening.payphone && opening.payphone->postFight.nextCheckpoint)
                        render->weaponShopInventoryVertex = appendOverlay(-2.f / 3, 2.f / 3, -0.8f, 0.8f);
                    std::optional<RetailMinimapAssets> minimap;
                    if (opening.movementMs) {
                        try {
                            minimap = loadRetailMinimap(*assets);
                            render->trackOpeningVehicle = opening.vehicleObjective &&
                                                          opening.vehicleObjective->icon == minimap->checkpointAnimationId;
                        } catch (const std::runtime_error& error) {
                            std::cerr << "Could not load the retail city minimap. " << error.what() << '\n';
                        }
                    }
                    if (minimap) {
                        const auto& frame = minimap->frames.at("MINIMAP_BG");
                        const auto& player = minimap->frames.at("MINIMAP_PLAYER");
                        const auto [left, right, top, bottom] = frame.bounds;
                        constexpr float inset = 18;
                        const auto appendHud = [&](float x0, float y0, float x1, float y1) {
                            return appendOverlay(x0 / 240 - 1, x1 / 240 - 1, y0 / 160 - 1, y1 / 160 - 1);
                        };
                        render->minimapWidth = minimap->map.width;
                        render->minimapHeight = minimap->map.height;
                        render->minimapHalfWidth = (right - left) / 2.f - inset;
                        render->minimapHalfHeight = (bottom - top) / 2.f - inset;
                        const auto centerX = (left + right) / 2.f, centerY = (top + bottom) / 2.f;
                        const auto halfPlayerWidth = player.image.width / 2.f, halfPlayerHeight = player.image.height / 2.f;
                        render->minimapVertices[0] = appendHud(left, top, right, bottom);
                        render->minimapVertices[1] = appendHud(left + inset, top + inset, right - inset, bottom - inset);
                        render->minimapVertices[2] = appendHud(centerX - halfPlayerWidth, centerY - halfPlayerHeight,
                                                             centerX + halfPlayerWidth, centerY + halfPlayerHeight);
                        // OG-124: MINIMAP_NORTH at the origin; PaintFrame(22, x, y) translates it.
                        const auto& north = minimap->frames.at("MINIMAP_NORTH").bounds;
                        render->minimapVertices[3] = appendHud(float(north.left), float(north.top),
                                                             float(north.right), float(north.bottom));
                        render->minimapCenter = {centerX, centerY};
                        render->minimapCheckpointAnimation = minimap->checkpointAnimation;
                        int32_t maxX = 0, maxY = 0;
                        for (const auto& step : render->minimapCheckpointAnimation) {
                            const auto& b = minimap->frames.at(step.frame).bounds;
                            render->minimapCheckpointVertices.push_back(
                                appendHud(centerX + b.left, centerY + b.top, centerX + b.right, centerY + b.bottom));
                            maxX = std::max({maxX, std::abs(b.left), std::abs(b.right)});
                            maxY = std::max({maxY, std::abs(b.top), std::abs(b.bottom)});
                        }
                        render->minimapMarkerLimits = {
                            std::max(1.f, render->minimapHalfWidth - maxX),
                            std::max(1.f, render->minimapHalfHeight - maxY)
                        };
                    }
                    if (opening.payphone) {
                        render->routeArrowVertex = static_cast<uint32_t>(geometry.vertices.size());
                        geometry.vertices.insert(geometry.vertices.end(), {
                            {{-0.051f, 0.043f, 0}, {}}, {{0, -0.065f, 0}, {}}, {{0.051f, 0.043f, 0}, {}}
                        });
                    }
                    std::optional<RetailStatusHud> statusHud;
                    if (opening.payphone) {
                        statusHud = loadRetailStatusHud(*assets);
                        for (size_t i = 0; i < statusHud->gauges.size(); ++i) {
                            const auto& source = statusHud->gauges[i];
                            auto& gauge = render->statusGauges[i];
                            for (size_t j = 0; j < source.layers.size(); ++j) {
                                const auto& layer = source.layers[j];
                                // The retail gauges are authored for the right edge of a 568px canvas.
                                const auto x = layer.x - (568 - 480);
                                gauge.vertices[j] = appendOverlay(x / 240.f - 1,
                                    (x + int32_t(layer.image.width)) / 240.f - 1, layer.y / 160.f - 1,
                                    (layer.y + int32_t(layer.image.height)) / 160.f - 1);
                            }
                        }
                        for (size_t i = 0; i < statusHud->wantedStars.size(); ++i) {
                            const auto& layer = statusHud->wantedStars[i];
                            const auto x = layer.x - (568 - 480);
                            render->wantedStarVertices[i] = appendOverlay(x / 240.f - 1,
                                (x + int32_t(layer.image.width)) / 240.f - 1, layer.y / 160.f - 1,
                                (layer.y + int32_t(layer.image.height)) / 160.f - 1);
                        }
                        for (size_t i = 0; i < statusHud->cashGlyphs.size(); ++i) {
                            const auto& glyph = statusHud->cashGlyphs[i];
                            render->cashGlyphVertices[i] = appendOverlay(-1, glyph.width / 240.f - 1,
                                                                          -1, glyph.height / 160.f - 1);
                        }
                    }
                    if (opening.payphone) {
                        render->spawnScheduler.emplace(city, opening.navigation, // OG-345: SpawnPoint's Randomizer
                            [] { return static_cast<uint32_t>(retailApplicationRandomizer().rand()); });
                        render->spawnMeshes = appendCitySpawnMeshes(geometry, city,
                            render->spawnScheduler->spawnPool(), *assets, *render->animatorDatabase);
                        render->spawnPoses.resize(render->spawnMeshes.size());
                        // OG-332: each SpawnPoint car metatype as the player's car (CityRender::spawnCars).
                        std::map<uint8_t, const CityActor*> spawnActors;
                        for (size_t slot = 0; slot < render->spawnMeshes.size(); ++slot)
                            spawnActors.emplace(render->spawnScheduler->spawnPool().metatype(slot),
                                                render->spawnMeshes[slot].actor.get());
                        auto& actors = render->opening.actors;
                        const auto player = std::find_if(actors.begin(), actors.end(),
                                                         [](const CityActor& actor) { return actor.name == "Player"; });
                        if (player == actors.end()) throw std::runtime_error("Missing the player for the SpawnPoint cars.");
                        auto cars = loadCitySpawnCars(*assets, city, spawnActors, player->model, *render->animatorDatabase);
                        for (auto& [id, car] : cars) {
                            if (std::any_of(actors.begin(), actors.end(),
                                            [&](const CityActor& actor) { return actor.name == car.actor.name; }))
                                throw std::runtime_error("SpawnPoint car metatype " + car.actor.name +
                                                         " shares its name with an opening actor.");
                            // payphoneOnly: like the mission cars, the car is shown only through its own binding.
                            car.actor.payphoneOnly = true;
                            actors.push_back(std::move(car.actor));
                            render->spawnCars.emplace(id, CityRender::SpawnCar{actors.size() - 1, std::move(car.seated),
                                                                               std::move(car.clips)});
                        }
                    }
                    prepareVehicleEffects(*render, *assets, geometry);
                    prepareCitySky(*render, *assets, geometry);
                    {
                        // OG-237: load step 0 (loadPerformanceProfile, record s_perfConfig 0 on the
                        // Android build, OG-167) and step 12's setFog through CCommonGLDriver.
                        RetailPerformanceProfileState profile;
                        retailLoadPerformanceProfile(*assets, "./PhonePerformanceProfiles.gmap", profile);
                        render->fog = retailWorldLoadGlFog(profile);
                    }
                    render->vehicleLights = std::move(geometry.vehicleLights);
                    if (opening.vehicleActor && opening.actors[*opening.vehicleActor].lights)
                        for (const auto& effect : opening.actors[*opening.vehicleActor].lights->effects) {
                            auto tracks = readCityColorAnimationTracks(effect);
                            if (tracks.size() != 1 || tracks.front().property != 25)
                                throw std::runtime_error("Vehicle light effect requires one diffuse alpha track: " + effect.path);
                            render->vehicleLightTracks.push_back(std::move(tracks.front()));
                        }
                    // OG-138: GS3DStuff::load step 4 compileBatch and the visibility octree.
                    render->staticBatches = std::make_unique<CityStaticBatches>(city, geometry,
                        static_cast<int32_t>(info.imageExtent.width));
                    // OG-237: the batch materials carry loadCityPart's SetMaterialFlag 2/4/16 from
                    // retailBatchCityStream. CityStaticBatches resolves the billboard mesh surfaces
                    // from the decoded materials itself (city_view), so they receive the same
                    // retailLoadCityPartMaterialFlags here (SetMaterialFlag 0x2dc0ed recurses into
                    // the billboard subtrees before BuildRootNodes moves them; FOG.md).
                    {
                        std::vector<bool> batchSurface(geometry.surfaces.size());
                        for (const auto& batch : render->staticBatches->batches()) {
                            batchSurface.at(batch.surface) = true;
                            const auto& material = geometry.surfaces.at(batch.surface).material;
                            if (!material || !retailMaterialFogEnabled(*material))
                                throw std::runtime_error("A static city batch material lacks loadCityPart's flag 16.");
                        }
                        for (size_t i = render->staticBatches->firstSurface(); i < render->staticBatches->endSurface(); ++i) {
                            if (batchSurface[i]) continue;
                            auto& material = geometry.surfaces.at(i).material;
                            if (!material) throw std::runtime_error("Billboard surface without its resolved material state.");
                            retailLoadCityPartMaterialFlags(*material);
                        }
                    }
                    render->districtSurfaceCount = geometry.districtSurfaceCount;
                    {
                        const auto& summary = render->staticBatches->summary();
                        std::cout << "Compiled the static city batch grid: " << summary.streamDraws
                                  << " compile draws from " << summary.registeredNodes << " mesh nodes ("
                                  << summary.filteredNodes << " name-filtered nodes, " << summary.filteredDraws
                                  << " filtered draws), " << summary.batches << " batches (" << summary.opaqueBatches
                                  << " opaque), " << summary.segments << " segments, " << summary.vertices
                                  << " vertices, " << summary.droppedDraws << " dropped; replaced "
                                  << geometry.districtSurfaceCount << " per-node district surfaces. Visibility octree "
                                  << summary.octreeNodes << " nodes, " << summary.billboardRoots << " billboard roots ("
                                  << summary.customBillboards << " CustomBillboardSceneNode); "
                                  << summary.reflectionBatches << " reflection batches, "
                                  << summary.missingSecondCoordinates << " two-stage batches without tex1.\n"
                                  << std::flush;
                    }
                    prepareCityTargets(*render, info.imageFormat, size);
                    prepareCityTextures(*render, *assets, geometry, minimap ? &*minimap : nullptr,
                                        statusHud ? &*statusHud : nullptr, language);
                    prepareCityPipeline(*render, size);
                    if (openingSmokeTest) verifyCityMaterialPixels(*render, info.imageFormat, size);
                    uploadCity(*render, geometry);
                    render->vehicleFirstVertex = geometry.vehicleFirstVertex;
                    const auto firstVehicleVertex = geometry.vertices.begin() + geometry.vehicleFirstVertex;
                    render->vehicleVertices.assign(firstVehicleVertex, firstVehicleVertex + geometry.vehicleVertexCount);
                    render->wheels = std::move(geometry.wheels);
                    render->vehicleMorphs = std::move(geometry.vehicleMorphs);
                    render->vehicleNodes = std::move(geometry.nodes);
                    render->nextVehicleGeometry = std::move(geometry.nextVehicleGeometry);
                    render->nextVehicleFootprint = geometry.nextVehicleFootprint;
                    render->postBasketballVehicleGeometry = std::move(geometry.postBasketballVehicleGeometry);
                    render->vanGeometry = std::move(geometry.vanGeometry);
                    render->vanFootprint = geometry.vanFootprint;
                    render->lincolnGeometry = std::move(geometry.lincolnGeometry);
                    render->raceRivalGeometry = std::move(geometry.raceRivalGeometry);
                    render->raceRivalActor = geometry.raceRivalActor;
                    if (render->raceRivalGeometry) {
                        const auto& rival = *render->raceRivalGeometry;
                        const auto first = geometry.vertices.begin() + rival.vehicleFirstVertex;
                        render->raceRivalVertices.assign(first, first + rival.vehicleVertexCount);
                    }
                    render->lincolnFootprint = geometry.lincolnFootprint;
                    render->pickupGeometry = std::move(geometry.pickupGeometry);
                    render->pickupFootprint = geometry.pickupFootprint;
                    render->postBasketballVehicleFootprint = geometry.postBasketballVehicleFootprint;
                    render->cooperActor = geometry.cooperActor;
                    render->cooperGeometry = std::move(geometry.cooperGeometry);
                    render->cooperFootprint = geometry.cooperFootprint;
                    if (render->cooperGeometry) {
                        const auto& cooper = *render->cooperGeometry;
                        const auto first = geometry.vertices.begin() + cooper.vehicleFirstVertex;
                        render->cooperVertices.assign(first, first + cooper.vehicleVertexCount);
                    }
                    render->checkpointMeshes = std::move(geometry.checkpointMeshes);
                    render->vertices = std::move(geometry.vertices);
                    render->terrain = std::move(geometry.terrain);
                    // OG-320: Vehicle::Load 0x310078 stores the level record's Structs::Vehicle +72 into +240.
                    for (const auto& district : city.districts)
                        for (const auto& record : district.vehicles)
                            render->levelVehicleKind240.emplace(record.name, record.vehicleWords[0]);
                    if (checkpoint) {
                        restoreOpeningCheckpoint(*render, *checkpoint);
                        // SaveGame::LoadAndApply's PlayerTest::Respawn (0x3447ee): Factions::init (0x304ba0).
                        render->factions.init();
                    }
                    cityRender = std::move(render);
                    size_t scenes = 0;
                    size_t triangles = 0;
                    for (const auto& district : city.districts) {
                        for (const auto* scene : {&district.scene}) {
                            if (scene->bytes.empty()) continue;
                            ++scenes;
                            for (const auto& mesh : scene->meshes)
                                for (const auto& buffer : mesh.buffers)
                                    triangles += buffer.indices.size() / 3;
                        }
                    }
                    std::cout << "Loaded " << city.districts.size() << " retail city districts and " << scenes
                              << " BRES scene files. Decoded " << triangles << " district triangles and resolved "
                              << city.geometryLibraries.size() << " geometry libraries.\n" << std::flush;
                    std::cout << "Opened " << city.districts[opening.district].objectsPath << " with "
                              << opening.durationMs << " ms of the retail cinematic visual track and "
                              << opening.actors.size() << " scripted actor placements.\n" << std::flush;
                } catch (const std::runtime_error& error) {
                    if (openingSmokeTest) throw;
                    std::cerr << (continueGame ? "Continue" : "New Game") << " setup failed: "
                              << error.what() << '\n' << std::flush;
                }
                if (cityRender) {
                    loadCityCamera(*cityRender);
                    presentCity(*cityRender, info.imageExtent);
                    cityRender->lastTick = std::chrono::steady_clock::now();
                    std::cout << "Presented " << cityRender->indexCount / 3
                              << " retail opening scene triangles with Vulkan depth testing.\n" << std::flush;
                    touch->clearMenuPointerEvents();
                    if (continueGame) touch->stopMenuPointer();
                    else touch->startMenuPointer();
                    touch->takePress();
                    touch->takeCutsceneSkip();
                    touch->takeVehiclePress();
                    touch->takeRadioStep();
                    // OG-150: the menu runtime stays for the in-game MenuManager texts.
                    cityRender->menu = std::move(menu);
                    cityRender->menu->enterGame();
                    return false;
                }
            }
            nextMenuFrame -= milliseconds;
            if (nextMenuFrame <= 0) {
                drawFull(menu->draw(splash->background));
                nextMenuFrame = splash->frameMs;
            }
            return false;
        }
        if (introFinished) {
            if (!fadeTime) {
                if (!touch->takePress()) return false;
                fadeTime = 0;
                machine._switchState(new StartupFrame([&] {
                    drawFull(blendSplash(*splash, splash->opacities.at(shownFadeFrame)));
                }));
                drawState();
                return false;
            }
            *fadeTime += milliseconds;
            const auto last = splash->opacities.size() - 1;
            const auto frame = std::min(last, size_t(*fadeTime / splash->frameMs));
            if (frame != shownFadeFrame) {
                shownFadeFrame = frame;
                drawState();
            }
            if (frame != last) return false;
            std::cout << "Completed widgetSplash hide timeline and displayed the main-menu background.\n" << std::flush;
            menu = std::make_unique<MenuRuntime>(*assets, splash->exports, application->strings());
            application->bindMenu(&menu->menuManager(), &menu->menuHost()); // OG-319: MenuManager::getInstance
            application->bindSoundManager(&menu->soundManager());          // OG-398: SoundManager::getInstance
            // Application::Init 0x2d571c Preferences::LoadAndApply: the saved bus volumes, on the menu's SoundManager.
            if (const std::unique_ptr<IFileStream> file(assets->openSavedFile(retailPreferencesFilename)); file) {
                const auto saved = readRetailAudioPreferences(*file);
                menu->soundManager().setBusVolumes(saved.effects, saved.music);
            }
            menu->bindPreferences(&application->preferences()); // OG-395: Widgets::Volumes::OnEvent's save tail
            touch->startMenuPointer();
            drawFull(menu->draw(splash->background));
            std::cout << "Presented the GameSWF menu through Vulkan.\n" << std::flush;
            return false;
        }

        if (logoFrame) {
            if (!logoFrame->finished()) return false;
            logoFrame = nullptr;
            nextFrame = movie->next();
            if (!nextFrame) throw std::runtime_error("The intro movie has no video frames.");
            movieTime = nextFrame->timestampMs;
            if (!smokeTest) movie->startAudio();
            machine._switchState(new StartupFrame(showMovieFrame));
        } else {
            const auto audio = movie->audioPositionMs();
            movieTime = audio ? std::max(movieTime, *audio) : movieTime + milliseconds;
        }

        bool redraw = false;
        while (nextFrame && nextFrame->timestampMs <= movieTime) {
            currentFrame = std::move(nextFrame);
            nextFrame = movie->next();
            redraw = true;
        }
        if (redraw) drawState();
        if (nextFrame && !smokeTest) return false;
        if (!smokeTest && movieTime < movie->durationMs()) return false;
        movie->stopAudio();
        std::cout << "Presented " << displayedFrames << " intro video frames.\n";
        showSplash();
        if (smokeTest) return true;
        introFinished = true;
        touch->takePress();
        return false;
    };
    if (smokeTest) {
        if (logo) {
            update(logoDuration);
            menu = std::make_unique<MenuRuntime>(*assets, splash->exports, application->strings());
            application->bindMenu(&menu->menuManager(), &menu->menuHost()); // OG-319: MenuManager::getInstance
            application->bindSoundManager(&menu->soundManager());          // OG-398: SoundManager::getInstance
            // Application::Init 0x2d571c Preferences::LoadAndApply: the saved bus volumes, on the menu's SoundManager.
            if (const std::unique_ptr<IFileStream> file(assets->openSavedFile(retailPreferencesFilename)); file) {
                const auto saved = readRetailAudioPreferences(*file);
                menu->soundManager().setBusVolumes(saved.effects, saved.music);
            }
            menu->bindPreferences(&application->preferences()); // OG-395: Widgets::Volumes::OnEvent's save tail
            menu->advance(1000.0 / 30);
            drawFull(menu->draw(splash->background));
            std::cout << "Presented the GameSWF menu through Vulkan.\n" << std::flush;
            dumpMenuImage(menu->draw(splash->background), "main");
            const auto menuFrames = [&](int frames) {
                for (int i = 0; i < frames; ++i) menu->advance(1000. / 30);
            };
            // A touch: MenuManager's cursor 0 pressed, then released, at the button centre.
            const auto touchMenu = [&](const char* name) {
                const auto centre = menu->centreOf(name);
                if (!centre) throw std::runtime_error(std::string("The menu shows no ") + name + ".");
                menu->pointer(centre->first, centre->second, true);
                menuFrames(2);
                menu->pointer(centre->first, centre->second, false);
                menuFrames(30);
            };
            if (openingSmokeTest && retailSession) {
                // OG-284 switch-on smoke: the opening smoke's load start (New Game: the fresh save directory has no
                // Continue) over the application's RetailWorldSession, then Application::Update frames of 33 ms.
                // The first stop of _Draw (drawState: OG-288's composed Application::_Draw) and of _Update
                // (ApplicationWorld::update: the HUD updatables, EventManager, CHudManager, the session's
                // StateMachine::update, MenuManager::update) are each recorded; after a draw stop the frames run _Update only, so the
                // load's own stop is recorded too (diagnostic only: production never skips a draw). Any stop
                // fails the smoke.
                update(0);
                if (!applicationWorld) throw std::runtime_error("The retail session switch built no RetailWorldSession.");
                auto& session = applicationWorld->session();
                std::string drawStop, updateStop;
                int32_t updates = 0, switchedAt = -1, lastStep = -1;
                bool drawing = true;
                const auto drawsBefore = application->loadingScreen().completedDraws();
                for (; updates < 400; ++updates) {
                    bool switched = false;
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
                        } catch (const std::exception& error) {
                            drawStop = error.what();
                            drawing = false;
                            std::cout << "Retail session draw stop at update " << updates + 1 << ": " << drawStop
                                      << "\n" << std::flush;
                        }
                    }
                }
                std::cout << "Retail session smoke: " << updates << " updates, GSLoading step "
                          << session.loading().step() << ", percent " << session.loading().percent()
                          << ", switched to GS3DStuff at update " << switchedAt << ", GSLoading draws completed "
                          << application->loadingScreen().completedDraws() - drawsBefore << ".\n"
                          << "Retail session draw stop: " << (drawStop.empty() ? std::string("none") : drawStop) << "\n"
                          << "Retail session update stop: " << (updateStop.empty() ? std::string("none") : updateStop)
                          << "\n" << std::flush;
                // OG-385: the quit sequence a WM_QUIT runs (quitApplication: Application::Quit's popState loop and
                // GS3DStuff::tearDown over the loaded session, MenuManager::tearDown, then the world's application
                // owners), after the recorded frames and before any recorded stop fails the smoke.
                const bool inGame = session.gameState() != nullptr;
                quitApplication();
                if (applicationWorld || menu || cityRender)
                    throw std::runtime_error("OG-385: the quit sequence left the world or the menu runtime.");
                std::cout << "Retail session quit: Application::Quit popped the session's states"
                          << (inGame ? " (GS3DStuff on top)" : "")
                          << " and tore the session down, then released the menu runtime and the world.\n"
                          << std::flush;
                if (!drawStop.empty() || !updateStop.empty())
                    throw std::runtime_error("The retail session smoke stopped (see the recorded stops).");
                return;
            }
            if (openingSmokeTest) {
                if (menu->canContinue()) {
                    const auto checkpoint = readWindowsOpeningCheckpoint(
                        *assets, static_cast<int32_t>(loadCityScriptProgram(*assets).size()));
                    if (!checkpoint) throw std::runtime_error("The Continue smoke test checkpoint is missing.");
                    const auto savedAchievements = loadMenuAchievementState(*assets, &*checkpoint);
                    touchMenu("btnMain0");
                    if (!menu->hasPendingRequest()) throw std::runtime_error("Menu navigation did not activate Continue.");
                    update(0);
                    if (!cityRender || cityRender->startup)
                        throw std::runtime_error("Continue did not enter the saved gameplay state.");
                    update(16);
                    if (cityRender->playback.playerCash != checkpoint->cash ||
                        cityRender->playback.playerArmor != checkpoint->armor[0] ||
                        !cityRender->playback.openingMissionsPaid[0] || !cityRender->nextMissionMarker ||
                        !cityRender->achievements || !savedAchievements ||
                        cityRender->achievements->stat(49) != savedAchievements->stat(49))
                        throw std::runtime_error("Continue did not restore the saved player, stats, and next objective.");
                    const auto script = requireWindowsCheckpointHandoff(*checkpoint);
                    const bool postScript36 = script == windowsPostScript36CheckpointScript;
                    const bool postScript33 = postScript36 || script == windowsPostScript33CheckpointScript;
                    const bool postScript32 = postScript33 || script == windowsPostScript32CheckpointScript;
                    const bool postScript20 = postScript32 || script == windowsPostScript20CheckpointScript;
                    const bool postScript19 = postScript20 || script == windowsPostScript19CheckpointScript;
                    const bool postVan = postScript19 || script == windowsPostVanCheckpointScript;
                    const bool postCooperDelivery = postVan || script == windowsPostCooperDeliveryCheckpointScript;
                    const bool postDelivery = postCooperDelivery || script == windowsPostDeliveryCheckpointScript;
                    const bool postBasketball = postDelivery || script == windowsPostBasketballCheckpointScript;
                    const bool postBrawl = postBasketball || script == windowsPostBrawlCheckpointScript;
                    const bool postCooper = postBrawl || script == windowsPostCooperCheckpointScript;
                    const bool postLoco = postCooper || script == windowsPostLocoCheckpointScript;
                    const bool postLc = postLoco || script == windowsPostLcCheckpointScript;
                    if (cityRender->playback.openingMissionsPaid[12] != postScript36 ||
                        cityRender->playback.openingMissionsPaid[11] != postScript33 ||
                        cityRender->playback.openingMissionsPaid[10] != postScript32 ||
                        cityRender->playback.openingMissionsPaid[9] != postScript19 ||
                        cityRender->playback.openingMissionsPaid[8] != postVan ||
                        cityRender->playback.openingMissionsPaid[7] != postCooperDelivery ||
                        cityRender->playback.openingMissionsPaid[6] != postDelivery ||
                        cityRender->playback.openingMissionsPaid[5] != postBasketball ||
                        cityRender->playback.openingMissionsPaid[4] != postBrawl ||
                        cityRender->playback.openingMissionsPaid[3] != postCooper ||
                        cityRender->playback.openingMissionsPaid[2] != postLoco ||
                        cityRender->playback.openingMissionsPaid[1] != postLc ||
                        (postLc && (cityRender->playback.vehicle || !cityRender->weaponShopUnlocked)))
                        throw std::runtime_error("Continue restored the wrong opening mission handoff.");
                    if (postLc && !postLoco) {
                        auto& render = *cityRender;
                        const auto& mission = *render.opening.payphone->postFight.nextCheckpoint;
                        placeSmokePlayer(render, mission.marker.position);
                        update(0);
                        if (render.missionTitleIndex != 2 || !render.nextMissionFadeMs)
                            throw std::runtime_error("Script 25 marker did not start its retail fade.");
                        update(mission.postLcFadeMs);
                        if (!missionTitleActive(render) || cityMissionTitleText(render, 2).empty())
                            throw std::runtime_error("Script 25 did not prepare its retail mission title.");
                        update(1000);
                        update(4000);
                        if (render.activeMissionCinematic != &mission.postLcIntro || !render.postFightCinematic)
                            throw std::runtime_error("Script 25 title did not start its retail cinematic.");
                        bool finished = false;
                        for (int step = 0; step < 24 && !finished; ++step) {
                            finished = render.postFightCinematic->advance(mission.postLcIntro, 1000, true, {});
                            presentCity(render, info.imageExtent);
                        }
                        if (!finished) throw std::runtime_error("Script 25 cinematic smoke frames did not finish.");
                        update(0);
                        if (!render.postLcIntroFinished || render.opening.payphone->postFight.nextCheckpoint->postLcDriveObjective.empty())
                            throw std::runtime_error("Script 25 did not hand off to its first objective.");
                        auto& playback = render.playback;
                        if (!playback.vehicle || playback.vehicle->occupied || !render.hummerRouteScript ||
                            !render.postLcDriveFirstSurface)
                            throw std::runtime_error("Script 25 did not spawn the playable Hummer and route.");
                        playback.drive(render.opening, render.terrain, {}, 0, true);
                        update(0);
                        // OG-174: WaitStolen / WaitCheckpointCar see the player in the car once
                        // PlayerTest::startDriving seats them, at the end of the native entry animation.
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!playback.vehicle->occupied || !render.hummerRouteMarker)
                            throw std::runtime_error("Returning to the Hummer did not activate the script 25 checkpoint.");
                        auto& hummer = *playback.vehicle;
                        hummer.position = mission.postLcDriveCheckpoint->position;
                        const auto ground = render.terrain.groundContact(hummer.position, std::nullopt, 300, 300);
                        if (!ground) throw std::runtime_error("Script 25 checkpoint ground is missing.");
                        hummer.position[2] = ground->height;
                        hummer.groundTriangle = ground->triangle;
                        hummer.airborne = false;
                        update(0);
                        // OG-178: script 25 46-48: WaitCheckpointCar, StopObject(aHummer_00), FadeOut. The
                        // Hummer stops with the player in it; the scene's MoveTo(Marker_C2M2p, Player) is
                        // the exit.
                        if (render.hummerRouteScript || render.hummerRouteMarker || playback.scriptedVehicleExit ||
                            !hummer.occupied || hummer.speed != 0)
                            throw std::runtime_error("Script 25 drive did not stop the Hummer at its checkpoint.");
                        for (int step = 0; step < 600 && !render.hummerArrivalFadeMs; ++step) update(16);
                        if (!render.hummerArrivalFadeMs || render.postFightCinematic)
                            throw std::runtime_error("Script 25 checkpoint did not start the arrival fade.");
                        update(mission.postLcArrivalFadeMs);
                        if (render.activeMissionCinematic != &mission.postLcAmbush || !render.postFightCinematic)
                            throw std::runtime_error("Script 25 fade did not start the Loco cinematic.");
                        for (int step = 0; step < 64 && render.postFightCinematic; ++step) update(1000, true);
                        if (!render.postLcAmbushFinished || render.opening.payphone->postFight.nextCheckpoint->postLcAmbushObjective.empty() ||
                            playback.vehicle || playback.postLcVehicleActive || !render.postLcTailMs ||
                            !citySpyGaugeShown(render) || playback.missionFailure)
                            throw std::runtime_error("Script 25 Loco cinematic did not hand off to its live tailing objective.");
                        const auto beforeTail = cityTailingActorPosition(mission.postLcTail, "Loco_00", render.terrain, 0);
                        update(mission.postLcTail.motions.front().travel.startMs);
                        update(200);
                        const auto duringTail = cityTailingActorPosition(mission.postLcTail, "Loco_00", render.terrain,
                                                                        *render.postLcTailMs);
                        if (!beforeTail || !duringTail || duringTail == beforeTail || !citySpyGaugeShown(render))
                            throw std::runtime_error("Script 25 Loco did not advance along its tailing route.");
                        const auto& tail = mission.postLcTail;
                        *render.postLcTailMs = tail.fades.back().startMs;
                        const auto lastTarget = cityTailingActorPosition(tail, "Loco_00", render.terrain,
                                                                         tail.durationMs - 1.);
                        if (!lastTarget) throw std::runtime_error("Script 25 lost its tailing actor during the fade.");
                        placeSmokePlayer(render, {(*lastTarget)[0] + 500, (*lastTarget)[1], (*lastTarget)[2]});
                        update(tail.fades.back().durationMs - 1.);
                        if (!citySpyGaugeShown(render) || playback.missionFailure ||
                            cityTrackBrightness(tail.fades, *render.postLcTailMs) >= 0.01f)
                            throw std::runtime_error("Script 25 did not render the final tailing fade.");
                        update(1);
                        if (render.postLcTailMs || citySpyGaugeShown(render) || playback.missionFailure ||
                            render.activeMissionCinematic != &mission.postLcConfrontation)
                            throw std::runtime_error("Script 25 did not clear the tailing state and start the confrontation.");
                        for (int step = 0; step < 64 && render.postFightCinematic; ++step) update(1000, true);
                        if (!render.postLcWalkScript || render.opening.payphone->postFight.nextCheckpoint->postLcConfrontationObjective.empty() ||
                            render.postFightCinematic || playback.missionFailure)
                            throw std::runtime_error("Script 25 confrontation did not hand off to its next objective.");
                        const auto& checkpoints = mission.postLcWalkCheckpoints;
                        placeSmokePlayer(render, checkpoints[1]->position);
                        update(0);
                        if (!render.postLcWalkMarker || render.postLcWalkMarker->index != 0)
                            throw std::runtime_error("Script 25 accepted the walking checkpoints out of order.");
                        placeSmokePlayer(render, checkpoints[0]->position);
                        update(0);
                        if (!render.postLcWalkMarker || render.postLcWalkMarker->index != 1)
                            throw std::runtime_error("Script 25 did not activate its second walking checkpoint.");
                        placeSmokePlayer(render, checkpoints[1]->position);
                        update(0);
                        if (render.postLcWalkScript || render.postLcWalkMarker || playback.missionFailure ||
                            render.activeMissionCinematic != &mission.postLcPhone || !render.postFightCinematic)
                            throw std::runtime_error("Script 25 did not start the phone scene after its second checkpoint.");
                        const auto phonePosition = playback.player->position;
                        for (int step = 0; step < 64 && render.postFightCinematic; ++step) update(1000, true);
                        update(0);
                        if (!render.postLcWalkMarker || render.postLcWalkMarker->index != 2 ||
                            render.postFightCinematic || playback.missionFailure || playback.player->position != phonePosition)
                            throw std::runtime_error("Script 25 phone scene did not restore control and activate C2M204.");
                        placeSmokePlayer(render, checkpoints[2]->position);
                        update(0);
                        if (render.postLcWalkMarker || render.postLcWalkScript || !render.postFightCinematic ||
                            render.activeMissionCinematic != &mission.postLcFightIntro)
                            throw std::runtime_error("Script 25 did not start the fight introduction at C2M204.");
                        for (int step = 0; step < 64 && render.postFightCinematic; ++step) update(1000, true);
                        const auto fightStart = std::find_if(mission.postLcFightIntro.placements.rbegin(),
                            mission.postLcFightIntro.placements.rend(), [](const auto& cue) {
                                return cue.actor == "Player" && cue.visible;
                            });
                        update(0);
                        if (!render.postLcFightScript || playback.locoOpponents.size() != 2 ||
                            render.opening.payphone->postFight.nextCheckpoint->postLcFightObjective.empty() ||
                            render.postFightCinematic || playback.missionFailure ||
                            fightStart == mission.postLcFightIntro.placements.rend() ||
                            playback.player->position[0] != fightStart->position[0] ||
                            playback.player->position[1] != fightStart->position[1])
                            throw std::runtime_error("Script 25 did not restore the player at the fight objective.");
                        auto& firstLoco = playback.locoOpponents.at("Loco_00");
                        auto& secondLoco = playback.locoOpponents.at("Loco_01");
                        firstLoco.pose.position = secondLoco.pose.position = playback.player->position;
                        const auto startingVitals = playback.playerHealth + playback.playerArmor;
                        for (int step = 0; step < 30 && playback.playerHealth + playback.playerArmor == startingVitals;
                             ++step) update(50);
                        if (!firstLoco.punchMs || !secondLoco.punchMs ||
                            playback.playerHealth + playback.playerArmor >= startingVitals || !render.postLcFightScript)
                            throw std::runtime_error("Script 25 live opponents did not attack within range.");
                        firstLoco.pose.position[0] += 4000;
                        update(0);
                        if ((!firstLoco.disabled && !firstLoco.disablePending) || secondLoco.disabled ||
                            secondLoco.disablePending || !render.postLcFightScript)
                            throw std::runtime_error("Script 25 did not resolve the first escape gate independently.");
                        const auto cashBeforeReward = playback.playerCash;
                        secondLoco.pose.position[0] -= 4000;
                        update(0);
                        if ((!secondLoco.disabled && !secondLoco.disablePending) || render.postLcFightScript)
                            throw std::runtime_error("Script 25 did not resolve the last escape gate.");
                        update(0);
                        if (!playback.openingMissionsPaid[2] || playback.playerCash != cashBeforeReward + 200 ||
                            !render.missionRewardCash[2].descriptor ||
                            !render.reward.active || render.missionRewardIndex != 2 || !render.nextMissionMarker ||
                            (render.achievements && render.achievements->stat(49) != 3))
                            throw std::runtime_error("Script 25 did not award the retail reward once or activate script 26.");
                    }
                    if (postLc && !postCooper) {
                        auto& render = *cityRender;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        placeSmokePlayer(render, route.marker.position);
                        update(0);
                        if (render.missionTitleIndex != 3 || !render.nextMissionFadeMs)
                            throw std::runtime_error("Script 26 did not start at the retail LC checkpoint.");
                        update(route.locoNextFadeMs);
                        if (!missionTitleActive(render) || cityMissionTitleText(render, 3).empty())
                            throw std::runtime_error("Script 26 did not present its authored title.");
                        update(4000);
                        if (render.activeMissionCinematic != &route.locoNextIntro || !render.postFightCinematic)
                            throw std::runtime_error("Script 26 did not enter its opening cinematic.");
                        for (int step = 0; step < 64 && render.postFightCinematic; ++step) update(1000, true);
                        if (!render.locoGuardScript || render.opening.payphone->postFight.nextCheckpoint->locoNextObjective.empty() ||
                            !render.playback.vehicle || !render.playback.postLcVehicleActive)
                            throw std::runtime_error("Script 26 did not hand off its authored Hummer and objective.");
                        auto& playback = render.playback;
                        auto& guard = playback.locoOpponents.at(route.locoGuardPlacement->actor);
                        if (guard.health != 100 || guard.attacking)
                            throw std::runtime_error("Script 26 guard did not start in its authored state.");
                        placeSmokePlayer(render, guard.pose.position);
                        playback.punchLocoOpponent(render.opening, render.terrain, 0, true, true);
                        for (int step = 0; step < 20 && !guard.attacking; ++step) update(50);
                        if (!guard.attacking || guard.health >= 100 || !render.locoGuardScript)
                            throw std::runtime_error("Script 26 guard did not take melee damage or react.");
                        // Keep a fixed combat fixture while checking the kill and wait gates.
                        for (int hit = 0; hit < 16 && guard.health > 0; ++hit) {
                            playback.punchLocoOpponent(render.opening, render.terrain, 0, true, false);
                            for (int step = 0; step < 20; ++step)
                                playback.punchLocoOpponent(render.opening, render.terrain, 50, false, false);
                        }
                        if (guard.health != 0) throw std::runtime_error("The script 26 guard survived lethal damage.");
                        update(0);
                        if (!render.locoGuardScript) throw std::runtime_error("Guard gate skipped its retail delay.");
                        update(500);
                        if (!render.locoGuardScript) throw std::runtime_error("Guard gate ended before its wait expired.");
                        update(1);
                        if (render.locoGuardScript || guard.defeatMs < 501)
                            throw std::runtime_error("Script 26 did not release the guard gate after the retail wait.");
                        update(0);
                        const auto& cooperScene = route.locoCooperIntro;
                        if (render.activeMissionCinematic != &cooperScene || !render.postFightCinematic ||
                            !render.cooperGeometry || !render.cooperActor || render.cooperVertices.empty())
                            throw std::runtime_error("Script 26 did not start the Cooper cinematic after the guard.");
                        for (int step = 0; step < 64 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.locoCooperScript || !render.locoCooper ||
                            render.opening.payphone->postFight.nextCheckpoint->locoCooperObjective.empty() || (!guard.disablePending && !guard.disabled) ||
                            !playback.vehicle)
                            throw std::runtime_error("Script 26 did not hand off the Cooper objective.");
                        const auto chaseStart = render.locoCooper->position;
                        const int cashBeforeEscape = playback.playerCash;
                        // OG-346: WaitEscape (101) compares its authored minimum with the 3D length from the
                        // player, whom PlayerTest::Update's floor (OG-324) has put on the ground before
                        // ScriptManager::update, to the Cooper. The probe places the player (placeSmokePlayer) east
                        // of the Cooper at the x offset whose ground position lies 1 cm inside, then 1 cm outside,
                        // that distance.
                        const auto escapeCm = static_cast<float>(
                            decodeCityWaitEscape({101, route.cooperEscapeCommands.front().second}).distanceCm);
                        const auto placeAtEscapeLength = [&](float length) {
                            std::array<float, 3> at{chaseStart[0] + length, chaseStart[1], chaseStart[2]};
                            for (int pass = 0; pass < 8; ++pass) {
                                const auto placed = placeSmokePlayer(render, at, 1500);
                                const float dz = placed[2] - chaseStart[2];
                                const float placedLength = std::sqrt((placed[0] - chaseStart[0]) * (placed[0] - chaseStart[0]) +
                                                                     (placed[1] - chaseStart[1]) * (placed[1] - chaseStart[1]) +
                                                                     dz * dz);
                                if (std::abs(placedLength - length) < 0.25f) return placedLength;
                                if (std::abs(dz) >= length) break;
                                at = {chaseStart[0] + std::sqrt(length * length - dz * dz), chaseStart[1], placed[2]};
                            }
                            throw std::runtime_error("Script 26 escape probe found no ground at " + std::to_string(length) +
                                                     " cm from the Cooper.");
                        };
                        if (!(placeAtEscapeLength(escapeCm - 1) < escapeCm))
                            throw std::runtime_error("Script 26 escape probe is not inside the escape distance.");
                        update(0);
                        if (!render.locoCooperScript || playback.playerCash != cashBeforeEscape ||
                            !render.locoCooper->occupied)
                            throw std::runtime_error("Script 26 did not wait for the live Cooper escape distance.");
                        if (!(placeAtEscapeLength(escapeCm + 1) >= escapeCm))
                            throw std::runtime_error("Script 26 escape probe is not outside the escape distance.");
                        update(0);
                        update(0);
                        if (render.locoCooperScript || !playback.openingMissionsPaid[3] ||
                            playback.playerCash != cashBeforeEscape + 300 ||
                            !render.missionRewardCash[3].descriptor ||
                            !render.reward.active || render.missionRewardIndex != 3 || !render.nextMissionMarker ||
                            (render.achievements && render.achievements->stat(49) != 4))
                            throw std::runtime_error("Script 26 did not pay the retail escape reward once.");
                    }
                    if (postLc && !postBrawl) {
                        auto& render = *cityRender;
                        auto& playback = render.playback;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        placeSmokePlayer(render, route.marker.position);
                        update(0);
                        if (render.missionTitleIndex != 4 || !render.nextMissionFadeMs)
                            throw std::runtime_error("Script 27 did not start at the LC checkpoint.");
                        update(route.cooperNextFadeMs);
                        if (!missionTitleActive(render) || cityMissionTitleText(render, 4).empty())
                            throw std::runtime_error("Script 27 did not present its retail title.");
                        update(4000);
                        if (render.activeMissionCinematic != &route.cooperNextIntro || !render.postFightCinematic)
                            throw std::runtime_error("Script 27 did not enter its opening cinematic.");
                        for (int step = 0; step < 64 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (!render.hummerRouteScript || render.hummerRouteMarker || !playback.vehicle ||
                            render.opening.payphone->postFight.nextCheckpoint->cooperNextDriveObjective.empty() || !render.cooperNextDriveFirstSurface)
                            throw std::runtime_error("Script 27 did not wait for entry into the protected Hummer.");
                        placeSmokePlayer(render, playback.vehicle->position);
                        playback.drive(render.opening, render.terrain, {}, 0, true);
                        update(0);
                        // OG-174: WaitStolen / WaitCheckpointCar see the player in the car once
                        // PlayerTest::startDriving seats them, at the end of the native entry animation.
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!render.hummerRouteMarker)
                            throw std::runtime_error("Script 27 did not activate its drive checkpoint upon Hummer entry.");
                        auto& hummer = *playback.vehicle;
                        hummer.position = route.cooperNextDriveCheckpoint->position;
                        const auto ground = render.terrain.groundContact(hummer.position, std::nullopt, 300, 300);
                        if (!ground) throw std::runtime_error("Script 27 checkpoint ground is missing.");
                        hummer.position[2] = ground->height;
                        hummer.groundTriangle = ground->triangle;
                        hummer.airborne = false;
                        update(0);
                        // OG-178: script 27 21-23: WaitCheckpointCar, StopObject(aHummer_00), FadeOut; the
                        // scene's MoveTo(Marker_C2M5P00, Player) is the exit.
                        if (render.hummerRouteScript || render.hummerRouteMarker || playback.scriptedVehicleExit ||
                            !hummer.occupied || hummer.speed != 0)
                            throw std::runtime_error("Script 27 did not release the drive checkpoint and stop the Hummer.");
                        for (int step = 0; step < 600 && !render.hummerArrivalFadeMs; ++step) update(16);
                        if (!render.hummerArrivalFadeMs || render.postFightCinematic || playback.scriptedVehicleExit)
                            throw std::runtime_error("Script 27 did not start fading at the checkpoint.");
                        update(route.cooperNextArrivalFadeMs);
                        if (render.activeMissionCinematic != &route.cooperNextArrival || !render.postFightCinematic)
                            throw std::runtime_error("Script 27 did not play the C2M501 arrival cinematic.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.taggedFightScript ||
                            render.opening.payphone->postFight.nextCheckpoint->cooperNextFightObjective.empty() || playback.missionFailure)
                            throw std::runtime_error("Script 27 did not reach the next objective after C2M501.");
                        update(0);
                        if (playback.locoOpponents.size() != 3)
                            throw std::runtime_error("Script 27 did not spawn all three kill targets.");
                        for (const auto& [name, opponent] : playback.locoOpponents) {
                            if (!opponent.taggedForKill || opponent.health <= 0 || opponent.disabled)
                                throw std::runtime_error("Script 27 did not tag an active fight target.");
                        }
                        playback.locoOpponents.at("Loco_00").health = 0;
                        playback.locoOpponents.at("Loco_01").health = 0;
                        auto& lastOpponent = playback.locoOpponents.at("Loco_02");
                        update(1000);
                        if (!render.taggedFightScript || !lastOpponent.taggedForKill ||
                            lastOpponent.disablePending || lastOpponent.disabled)
                            throw std::runtime_error("Script 27 released the fight while a target was alive.");
                        placeSmokePlayer(render, lastOpponent.pose.position);
                        lastOpponent.health = 1;
                        playback.punchLocoOpponent(render.opening, render.terrain, 0, true, true);
                        for (int step = 0; step < 20 && lastOpponent.health > 0; ++step)
                            playback.punchLocoOpponent(render.opening, render.terrain, 50, false, false);
                        if (lastOpponent.health != 0) throw std::runtime_error("Script 27 last target survived lethal damage.");
                        update(0);
                        if (!render.taggedFightScript || lastOpponent.taggedForKill)
                            throw std::runtime_error("Script 27 did not clear tags before its retail wait.");
                        for (int step = 0; step < 3; ++step) update(1000);
                        if (!render.taggedFightScript) throw std::runtime_error("Script 27 fight wait ended too early.");
                        update(1);
                        if (render.taggedFightScript) throw std::runtime_error("Script 27 fight did not finish its retail wait.");
                        const auto cashBeforeClosing = playback.playerCash;
                        update(0);
                        if (render.activeMissionCinematic != &route.cooperNextClosing || !render.postFightCinematic ||
                            playback.playerCash != cashBeforeClosing)
                            throw std::runtime_error("Script 27 did not start its closing cinematic after the fight.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.postFightCinematic || !playback.openingMissionsPaid[4] ||
                            playback.playerCash != cashBeforeClosing + 400 ||
                            !render.missionRewardCash[4].descriptor ||
                            !render.reward.active || render.missionRewardIndex != 4 || !render.nextMissionMarker ||
                            (render.achievements && render.achievements->stat(49) != 5))
                            throw std::runtime_error("Script 27 did not award its retail payout once and hand off to script 28.");
                    }
                    if (postLc && !postBasketball) {
                        auto& render = *cityRender;
                        auto& playback = render.playback;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        placeSmokePlayer(render, route.marker.position);
                        update(0);
                        if (render.missionTitleIndex != 5 || !render.nextMissionFadeMs)
                            throw std::runtime_error("Script 28 did not start at the retail LC checkpoint.");
                        update(route.brawlNextFadeMs);
                        if (!missionTitleActive(render) || cityMissionTitleText(render, 5).empty())
                            throw std::runtime_error("Script 28 did not present its retail title.");
                        update(4000);
                        if (render.activeMissionCinematic != &route.brawlNextIntro || !render.postFightCinematic)
                            throw std::runtime_error("Script 28 did not play its opening scene.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.postFightCinematic || !render.basketballRouteScript || !render.basketballMarker ||
                            render.opening.payphone->postFight.nextCheckpoint->brawlNextObjective.empty() || !render.basketballFirstSurface)
                            throw std::runtime_error("Script 28 did not activate its basketball checkpoint.");
                        // OG-316: script 28 21 WaitCheckpoint(CheckpointDrive_bball): level record metatype 23,
                        // radius 450. For metatype 23 WaitCheckpoint (0x33a9f2 -> 0x33c08c) requires PlayerTest
                        // +0xf0 & 0x400 and a vehicle; on foot inside the radius it raises message 0x3023
                        // (ScriptManager::message -> Mission::message) and keeps waiting with the checkpoint
                        // shown. Only a player who drives in releases it.
                        placeSmokePlayer(render, route.basketballCheckpoint->position);
                        update(0);
                        if (!render.basketballRouteScript || !render.basketballMarker || render.pendingHummerCinematic ||
                            render.scriptMissionText.hud.textId != 0x3023)
                            throw std::runtime_error("Script 28 admitted the player on foot to its drive checkpoint.");
                        // Script 27 70 Release(aHummer_00) and script 28 enables no vehicle: the original player
                        // takes a world car. OG-320: GS3DStuff::checkForDespawn keeps the released Hummer while it
                        // is PlayerTest +316 (the player drove it in script 27), so a chain through script 27 still
                        // has it. A Continue (PlayerTest::Respawn clears +316, the level reload leaves aHummer_00
                        // disabled) has only SpawnPoint cars. OG-332: the player then enters a parked SpawnPoint car
                        // (group 11: no driver), which becomes the CityPlayback car (cityPlaybackCarEntry).
                        const bool spawnCarEntry = !playback.vehicle;
                        if (spawnCarEntry) {
                            // The basketball checkpoint street has only traffic (SpawnPoint type 3) points. Place
                            // the player facing the nearest parked (type 11) vehicle SpawnPoints and wait for one to spawn:
                            // SpawnPoint::canSpawn admits a type-11 point 1500..3200 cm past the camera's
                            // 1500/3000 cm spawn centres, so the player faces it from about 48 m.
                            const auto& scheduler = *render.spawnScheduler;
                            std::vector<std::pair<float, size_t>> parkedPoints;
                            for (size_t index = 0; index < scheduler.pointCount(); ++index) {
                                const auto& point = scheduler.point(index);
                                if (point.objectType != 11) continue;  // SpawnPose groupType 11
                                const float dx = point.position[0] - playback.player->position[0];
                                const float dy = point.position[1] - playback.player->position[1];
                                parkedPoints.emplace_back(dx * dx + dy * dy, index);
                            }
                            if (parkedPoints.empty())
                                throw std::runtime_error("Script 28 drive checkpoint: the level has no parked vehicle SpawnPoint (OG-332).");
                            std::sort(parkedPoints.begin(), parkedPoints.end());
                            const auto findParked = [&]() -> std::optional<size_t> {
                                for (size_t slot = 0; slot < render.spawnPoses.size(); ++slot) {
                                    const auto& pose = render.spawnPoses[slot];
                                    if (pose && pose->objectType == 3 && pose->groupType == 11) return slot;
                                }
                                return std::nullopt;
                            };
                            std::optional<size_t> parked;
                            constexpr float radiansPerDegree = 0.0174532925f;
                            for (size_t candidate = 0; candidate < std::min<size_t>(parkedPoints.size(), 4) && !parked; ++candidate) {
                                const auto& point = scheduler.point(parkedPoints[candidate].second);
                                for (int heading = 0; heading < 8 && !parked; ++heading) {
                                    const float yaw = heading * 45.f;
                                    // Player front (sin yaw, -cos yaw).
                                    std::array<float, 3> stand{
                                        point.position[0] - std::sin(yaw * radiansPerDegree) * 4800.f,
                                        point.position[1] + std::cos(yaw * radiansPerDegree) * 4800.f, point.position[2]};
                                    // A heading with no ground under the stand is skipped (placeSmokePlayer throws).
                                    if (!render.terrain.groundContact(stand, std::nullopt, 300, 300)) continue;
                                    // OG-357: placed on foot (no playback car yet) by placeSmokePlayer, so its Init seeds
                                    // the PhysicInfo on the stand's triangle and PlayerTest::Update's floor (OG-324) runs
                                    // from there through the spawn wait. SetPosition keeps the yaw; the facing is the
                                    // harness's own.
                                    placeSmokePlayer(render, stand);
                                    playback.player->yaw = yaw;
                                    for (int step = 0; step < 300 && !(parked = findParked()); ++step) update(16);
                                }
                            }
                            if (!parked) {
                                std::map<std::pair<int, int>, int> live;
                                for (const auto& pose : render.spawnPoses)
                                    if (pose) ++live[{pose->objectType, pose->groupType}];
                                std::string seen;
                                for (const auto& [key, count] : live)
                                    seen += " " + std::to_string(key.first) + "/" + std::to_string(key.second) + "x" + std::to_string(count);
                                throw std::runtime_error("Script 28 drive checkpoint: no parked SpawnPoint car spawned to enter (OG-332). Live object/group:" +
                                    (seen.empty() ? std::string(" none") : seen) + (render.payphoneGameplayMs ? " (gameplay)" : " (no gameplay)"));
                            }
                            // OG-357: on foot at the parked car's pose for the enter press, as the other car
                            // entries (script 27 Hummer, etc.) place the player.
                            placeSmokePlayer(render, render.spawnPoses[*parked]->motion.position);
                        } else {
                            // OG-357: the kept Hummer (OG-320). The on-foot 0x3023 check above has the player out of
                            // it; placeSmokePlayer's SetPosition resets the walking pose, so it must not run seated.
                            if (playback.vehicle->occupied)
                                throw std::runtime_error("Script 28 drive checkpoint: the player is still seated in the kept car.");
                            placeSmokePlayer(render, playback.vehicle->position);
                        }
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        if (!playback.vehicle || (spawnCarEntry && !render.spawnPlaybackCar))
                            throw std::runtime_error("Script 28 enter press did not take the world car (OG-332).");
                        auto& car = *playback.vehicle;
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!car.occupied) throw std::runtime_error("Could not enter a car for the basketball checkpoint.");
                        car.position = route.basketballCheckpoint->position;
                        const auto bballGround = render.terrain.groundContact(car.position, std::nullopt, 300, 300);
                        if (!bballGround) throw std::runtime_error("Script 28 checkpoint ground is missing.");
                        car.position[2] = bballGround->height;
                        car.groundTriangle = bballGround->triangle;
                        car.airborne = false;
                        update(0);
                        // 21 WaitCheckpoint, 22 StopObject(Player): PlayerTest::Stop stops the seated player's car.
                        if (render.basketballMarker || render.basketballRouteScript || !car.occupied || car.speed != 0 ||
                            render.pendingHummerCinematic != &route.basketballArrival)
                            throw std::runtime_error("Script 28 did not release the basketball marker.");
                        update(0);
                        if (render.activeMissionCinematic != &route.basketballArrival || !render.postFightCinematic)
                            throw std::runtime_error("Script 28 did not start the basketball cutscene.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.taggedFightScript ||
                            render.opening.payphone->postFight.nextCheckpoint->basketballFightObjective.empty() || playback.locoOpponents.size() != 3)
                            throw std::runtime_error("Script 28 did not spawn the basketball fight opponents.");
                        update(0);
                        update(1000);
                        if (render.basketballTutorialVisible)
                            throw std::runtime_error("Script 28 showed the basketball tutorial before the first wait expired.");
                        update(1);
                        if (!render.basketballTutorialVisible || !render.basketballTutorial.descriptor ||
                            playback.locoOpponents.at("LocoGuard_00").taggedForKill)
                            throw std::runtime_error("Script 28 did not show its tutorial before tagging the guards.");
                        // OG-331: the shown caption is the one Tutorial state on the Script VM's MenuManager stack.
                        if (cityScriptMenuDepth(render) != 1)
                            throw std::runtime_error("Script 28 ShowTutorial did not leave one Tutorial menu state.");
                        // OG-331: 57 Wait(2000) (0x33ad06) ends only once its countdown is negative (`blt`), as the
                        // first Wait(1000) above: 46 and the three 85 TagForKill run on the tick past 2000 ms.
                        update(1000);
                        update(1000);
                        if (playback.locoOpponents.at("LocoGuard_00").taggedForKill)
                            throw std::runtime_error("Script 28 tagged the guards before its 2000 ms wait expired.");
                        update(1);
                        auto& lastGuard = playback.locoOpponents.at("LocoGuard_02");
                        for (auto& [name, guard] : playback.locoOpponents) {
                            if (!guard.taggedForKill || guard.disabled || guard.health <= 0)
                                throw std::runtime_error("Script 28 did not tag each authored guard.");
                            if (&guard != &lastGuard) guard.health = 0;
                        }
                        update(16);
                        if (!render.taggedFightScript || !lastGuard.taggedForKill)
                            throw std::runtime_error("Script 28 cleared the fight before the last guard fell.");
                        // OG-331: the player is still seated (22 StopObject(Player) only stops the car and the arrival
                        // scene has no MoveTo(Player)). They leave the car by input (the exit press) to fight on foot.
                        if (!car.occupied) throw std::runtime_error("Script 28 arrival took the player out of the car.");
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && (car.occupied || car.doorAction ||
                             (render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag)); ++step) update(16);
                        if (car.occupied || car.doorAction)
                            throw std::runtime_error("Script 28 player could not leave the car for the guard fight.");
                        if (!render.taggedFightScript || !lastGuard.taggedForKill)
                            throw std::runtime_error("Script 28 cleared the fight while the player left the car.");
                        placeSmokePlayer(render, lastGuard.pose.position);
                        lastGuard.health = 1;
                        playback.punchLocoOpponent(render.opening, render.terrain, 0, true, true);
                        for (int step = 0; step < 20 && lastGuard.health > 0; ++step)
                            playback.punchLocoOpponent(render.opening, render.terrain, 50, false, false);
                        if (lastGuard.health != 0) throw std::runtime_error("Script 28 last guard survived lethal damage.");
                        update(0);
                        if (render.taggedFightScript || lastGuard.taggedForKill ||
                            render.pendingHummerCinematic != &route.basketballClosing)
                            throw std::runtime_error("Script 28 did not clear the tags and queue its closing scene.");
                        const auto cashBeforeClosing = playback.playerCash;
                        update(0);
                        if (render.activeMissionCinematic != &route.basketballClosing ||
                            !render.basketballTutorialVisible || playback.playerCash != cashBeforeClosing ||
                            route.basketballClosing.cameras.size() != 2 ||
                            route.basketballClosing.dialogue.size() != 3 || route.basketballUnlockedScript != 29)
                            throw std::runtime_error("Script 28 did not start the authored basketball closing scene.");
                        for (int step = 0; step < 120 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.postFightCinematic || render.basketballTutorialVisible ||
                            !playback.openingMissionsPaid[5] || playback.playerCash != cashBeforeClosing + 500 ||
                            !render.nextMissionScript || !render.nextMissionMarker ||
                            !render.missionRewardCash[5].descriptor ||
                            render.missionRewardIndex != 5 || (render.achievements && render.achievements->stat(49) != 6))
                            throw std::runtime_error("Script 28 did not clear the tutorial and award its retail payout once.");
                        if (cityScriptMenuDepth(render) != 0)
                            throw std::runtime_error("Script 28 HideTutorial left a Tutorial menu state.");
                    }
                    if (postBasketball && !postDelivery) {
                        auto& render = *cityRender;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        placeSmokePlayer(render, route.marker.position);
                        update(0);
                        if (render.missionTitleIndex != 6 || !render.nextMissionFadeMs)
                            throw std::runtime_error("Script 29 did not start at the retail LC checkpoint.");
                        update(route.postBasketballFadeMs);
                        if (!missionTitleActive(render) || cityMissionTitleText(render, 6).empty())
                            throw std::runtime_error("Script 29 did not present its retail title.");
                        update(4000);
                        if (render.activeMissionCinematic != &route.postBasketballIntro ||
                            !render.postFightCinematic || route.postBasketballIntro.dialogue.empty() ||
                            !route.postBasketballDestination)
                            throw std::runtime_error("Script 29 did not start the authored opening scene.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.postFightCinematic || !render.postBasketballRouteScript ||
                            !render.postBasketballMarker || render.opening.payphone->postFight.nextCheckpoint->postBasketballObjective.empty() ||
                            !render.postBasketballFirstSurface || render.checkpointMeshes[15].empty())
                            throw std::runtime_error("Script 29 did not activate its first objective.");
                        auto& playback = render.playback;
                        placeSmokePlayer(render, route.postBasketballDestination->position);
                        update(0);
                        if (render.postBasketballRouteScript || render.postBasketballMarker ||
                            !render.postBasketballVehicleScript || !playback.vehicle ||
                            playback.locoOpponents.size() != 4 ||
                            render.opening.actors.at(*render.opening.vehicleActor).name != route.postBasketballVehicle)
                            throw std::runtime_error("Script 29 did not stage its car and guards.");
                        // OG-261: WaitStolen (89) sees the player in the car once PlayerTest::startDriving
                        // seats them, at the end of the native entry animation (OG-174), as at script 31.
                        placeSmokePlayer(render, playback.vehicle->position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (render.postBasketballVehicleScript || !playback.nextMissionVehicleAcquired ||
                            render.activeMissionCinematic != &route.postBasketballAmbush || !render.postFightCinematic ||
                            route.postBasketballAmbush.cameras.size() != 4 || route.postBasketballAmbush.motions.size() != 3)
                            throw std::runtime_error("Script 29 did not start the authored ambush from its required vehicle.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.postBasketballEscapeScript ||
                            render.opening.payphone->postFight.nextCheckpoint->postBasketballAmbushObjective.empty() || !playback.vehicle->occupied ||
                            playback.locoOpponents.size() != 5 ||
                            !std::all_of(playback.locoOpponents.begin(), playback.locoOpponents.end(),
                                         [](const auto& entry) { return entry.second.taggedForKill; }))
                            throw std::runtime_error("Script 29 ambush did not restore the car and tag its enemies.");
                        // OG-261/OG-297: the escape program took its first step in the ambush scene's last frame, which
                        // only loaded Wait(300)'s counter (Wait 0x33ad06; SCRIPT_VM.md, Wait 57).
                        update(400);
                        if (!render.postBasketballEscapeScript || render.pendingHummerCinematic)
                            throw std::runtime_error("Script 29 escape advanced before leaving the enemies.");
                        auto& car = *playback.vehicle;
                        const auto ground = render.terrain.groundContact(route.marker.position);
                        if (!ground) throw std::runtime_error("Missing escape test ground.");
                        car.position = route.marker.position;
                        car.position[2] = ground->height;
                        car.groundTriangle = ground->triangle;
                        update(0);
                        if (render.postBasketballEscapeScript ||
                            render.pendingHummerCinematic != &route.postBasketballBriefing || !car.occupied)
                            throw std::runtime_error("Script 29 did not queue its escape briefing.");
                        update(route.postBasketballBriefingFadeMs);
                        for (int step = 0; step < 240 && !render.postFightCinematic; ++step) update(16);
                        // OG-301: script 29 93-101 (briefing): cinematic start, FadeOut, StopObject(Player), FadeIn,
                        // Dialog x2, cinematic end. StopObject (99, 0x33a284) is PlayerTest::Stop 0x301a3c through
                        // vt+0x70: it stops the player and the car (+0xc0) and exits nothing. No ActorGetOut (39) and
                        // no Player MoveTo: the briefing plays with the player seated in the stopped car.
                        if (render.activeMissionCinematic != &route.postBasketballBriefing ||
                            !render.postFightCinematic || !playback.vehicle || !car.occupied ||
                            !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag) || car.speed != 0 ||
                            playback.scriptedVehicleExit || route.postBasketballBriefing.dialogue.size() != 2)
                            throw std::runtime_error("Script 29 did not stop the seated player and start its briefing.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        // 102-103: MissionObjective, WaitCheckpointCar(CheckpointDrive_C2M7fixo00, aPimpCarF_00),
                        // entered with the player still in the car.
                        if (!render.repairDriveScript || !render.repairDriveMarker || !car.occupied ||
                            !render.repairDriveFirstSurface || render.opening.payphone->postFight.nextCheckpoint->repairDriveObjective.empty())
                            throw std::runtime_error("Script 29 did not activate the repair drive with the player seated.");
                        const auto& repair = *route.repairDriveCheckpoint;
                        const auto repairGround = render.terrain.groundContact(repair.position);
                        if (!repairGround) throw std::runtime_error("Missing repair drive test ground.");
                        // OG-301: WaitCheckpointCar (105, 0x33a8fe) reads PlayerTest +0xf0 0x400; nothing in script 29
                        // takes the player out, so the player leaves the car by input (the exit press) to check the
                        // on-foot state, as at script 30 and 31 (OG-174/OG-261).
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && (car.occupied || car.doorAction ||
                             (render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag)); ++step) update(16);
                        update(0);
                        if (!render.repairDriveScript || render.repairDriveMarker || playback.nextMissionVehicleAcquired)
                            throw std::runtime_error("Script 29 did not hide the repair checkpoint and highlight the car on foot.");
                        placeSmokePlayer(render, repair.position);
                        update(0);
                        if (!render.repairDriveScript || render.repairDriveMarker)
                            throw std::runtime_error("Script 29 admitted the player to the repair checkpoint on foot.");
                        placeSmokePlayer(render, car.position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!car.occupied || !render.repairDriveMarker || !playback.nextMissionVehicleAcquired)
                            throw std::runtime_error("Could not reenter the car for the repair checkpoint.");
                        car.position = repair.position;
                        car.position[2] = repairGround->height;
                        car.groundTriangle = repairGround->triangle;
                        update(0);
                        // 103-105: WaitCheckpointCar, cinematic start, StopObject(Player): the car stops with the
                        // player in it.
                        if (render.repairDriveScript || render.repairDriveMarker || !car.occupied || car.speed != 0 ||
                            render.pendingHummerCinematic != &route.repairArrival)
                            throw std::runtime_error("Script 29 did not accept and stop the required car at the repair checkpoint.");
                        for (int step = 0; step < 240 && !render.postFightCinematic; ++step) update(16);
                        if (render.activeMissionCinematic != &route.repairArrival || !car.occupied ||
                            route.repairArrival.cameras.size() != 2 || route.repairArrival.dialogue.size() != 1)
                            throw std::runtime_error("Script 29 did not start the repair arrival cinematic with the player seated.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        // OG-301: 104-117: the arrival scene (no ActorGetOut, no Player MoveTo), CamDefault (13), FadeIn,
                        // ShowTutorial: the tutorial shows with the player still in the car.
                        if (!render.repairTutorialVisible || !render.repairTutorial.descriptor || !car.occupied ||
                            !render.repairShopMarker || !render.repairShopFirstSurface || render.checkpointMeshes[17].empty())
                            throw std::runtime_error("Script 29 did not show the retail repair tutorial.");
                        const auto& shop = *route.repairShopEntrance;
                        const auto shopGround = render.terrain.groundContact(shop.position);
                        if (!shopGround) throw std::runtime_error("Missing repair shop ground.");
                        car.position = shop.position;
                        car.position[2] = shopGround->height;
                        car.groundTriangle = shopGround->triangle;
                        car.health = car.maxHealth / 2;
                        car.frontDeformation = 0.5f;
                        const auto cashBeforeRepair = playback.playerCash;
                        update(0);
                        if (render.repairShop != CityRender::RepairShop::confirm ||
                            !render.repairPaymentPrompt.descriptor || render.repairShopMarker || render.repairQuote <= 0 ||
                            playback.playerCash != cashBeforeRepair)
                            throw std::runtime_error("Script 29 did not quote the damaged car repair.");
                        touch->message(window, WM_KEYDOWN, VK_RETURN, 0);
                        update(0);
                        touch->message(window, WM_KEYUP, VK_RETURN, 0);
                        if (render.repairShop != CityRender::RepairShop::repairing ||
                            playback.playerCash != cashBeforeRepair - render.repairQuote || car.health == car.maxHealth)
                            throw std::runtime_error("Script 29 did not charge exactly once before repair.");
                        update(250);
                        update(1);
                        update(1250);
                        if (render.repairShop != CityRender::RepairShop::inactive || car.health != car.maxHealth ||
                            car.frontDeformation != 0 || playback.playerCash != cashBeforeRepair - render.repairQuote ||
                            render.achievements->stat(13) != 1 || render.achievements->stat(19) != render.repairQuote)
                            throw std::runtime_error("Script 29 did not complete the paid repair and record its stats.");
                        update(0);
                        if (!render.deliveryScript || !render.deliveryMarker || render.opening.payphone->postFight.nextCheckpoint->deliveryObjective.empty() ||
                            !render.deliveryFirstSurface || render.checkpointMeshes[18].empty())
                            throw std::runtime_error("Script 29 did not activate the authored delivery checkpoint.");
                        const auto& destination = *route.deliveryCheckpoint;
                        const auto deliveryGround = render.terrain.groundContact(destination.position);
                        if (!deliveryGround) throw std::runtime_error("Missing delivery test ground.");
                        car.position = destination.position;
                        car.position[2] = deliveryGround->height;
                        car.groundTriangle = deliveryGround->triangle;
                        const auto cashBeforeDelivery = playback.playerCash;
                        update(0);
                        if (render.deliveryScript || render.deliveryMarker || !render.postFightCinematic ||
                            render.activeMissionCinematic != &route.deliveryClosing ||
                            route.deliveryClosing.dialogue.size() != 3 || route.deliveryClosing.cameras.size() != 3)
                            throw std::runtime_error("Script 29 did not start the delivery closing scene.");
                        for (int step = 0; step < 120 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || playback.vehicle || !playback.openingMissionsPaid[6] ||
                            playback.playerCash != cashBeforeDelivery + route.postBasketballTitle->cashReward ||
                            render.missionRewardIndex != 6 || !render.missionRewardCash[6].descriptor ||
                            render.achievements->stat(49) != 7 ||
                            route.deliveryUnlockedScripts != std::vector<uint32_t>{30, 21})
                            throw std::runtime_error("Script 29 did not pay the delivery reward and finish.");
                        // OG-301: script 29 131 MoveTo(Marker_C2M7_P, Player) (PlayerTest::teleportTo) leaves the player
                        // at the closing scene's Player placement, and 164 UnlockScript(30) starts script 30 with
                        // 0 WaitCheckpoint(CheckpointMission_ET). Its reach test (0x33a944..0x33a9e6) is
                        // sqrt(dx*dx + dy*dy + dz*dz) < float(LevelObject +0x54 radius), with no other gate on foot,
                        // so script 30 starts at once when that placement lies inside the El Toro checkpoint, and
                        // waits with its checkpoint shown otherwise.
                        const auto closingPlayer = std::find_if(route.deliveryClosing.placements.rbegin(),
                            route.deliveryClosing.placements.rend(),
                            [](const auto& cue) { return cue.actor == "Player" && cue.playerTeleport; });
                        if (closingPlayer == route.deliveryClosing.placements.rend() ||
                            playback.player->position[0] != closingPlayer->position[0] ||
                            playback.player->position[1] != closingPlayer->position[1])
                            throw std::runtime_error("Script 29 did not leave the player at its closing MoveTo(Marker_C2M7_P, Player).");
                        const auto& elToroGate = *route.elToroCheckpoint;
                        const bool atElToro = std::hypot(playback.player->position[0] - elToroGate.position[0],
                                                         playback.player->position[1] - elToroGate.position[1],
                                                         playback.player->position[2] - elToroGate.position[2]) <
                            elToroGate.radius;
                        if (atElToro ? (render.missionTitleIndex != 7 || !render.nextMissionFadeMs ||
                                        render.nextMissionMarker || render.nextMissionScript)
                                     : (!render.nextMissionMarker || !render.nextMissionScript || render.nextMissionFadeMs))
                            throw std::runtime_error("Script 29 did not hand off to script 30's El Toro checkpoint.");
                    }
                    if (postDelivery && !postCooperDelivery) {
                        auto& render = *cityRender;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        if (!render.elToroFirstSurface || render.checkpointMeshes[19].empty())
                            throw std::runtime_error("Missing retail El Toro checkpoint geometry.");
                        placeSmokePlayer(render, route.marker.position);
                        update(0);
                        if (!render.nextMissionMarker || render.nextMissionFadeMs)
                            throw std::runtime_error("Script 30 incorrectly started at the old LC checkpoint.");
                        placeSmokePlayer(render, route.elToroCheckpoint->position);
                        update(0);
                        if (render.missionTitleIndex != 7 || !render.nextMissionFadeMs || render.nextMissionMarker)
                            throw std::runtime_error("Script 30 did not start at the retail El Toro checkpoint.");
                        update(route.elToroFadeMs);
                        if (!missionTitleActive(render) || cityMissionTitleText(render, 7).empty())
                            throw std::runtime_error("Script 30 did not present its retail title.");
                        update(4000);
                        if (render.activeMissionCinematic != &route.elToroIntro ||
                            !render.postFightCinematic || route.elToroIntro.dialogue.size() != 2 ||
                            !route.elToroDestination || route.elToroObjective.empty())
                            throw std::runtime_error("Script 30 did not start the authored opening scene.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.postFightCinematic || !render.elToroDestinationScript ||
                            !render.elToroDestinationMarker || render.opening.payphone->postFight.nextCheckpoint->elToroObjective.empty() ||
                            !render.elToroDestinationFirstSurface || render.checkpointMeshes[20].empty())
                            throw std::runtime_error("Script 30 did not activate the authored destination.");
                        auto& playback = render.playback;
                        placeSmokePlayer(render, route.elToroDestination->position);
                        update(0);
                        if (render.elToroDestinationMarker || render.elToroDestinationScript ||
                            render.pendingHummerCinematic != &route.elToroArrival)
                            throw std::runtime_error("Script 30 did not release its destination marker.");
                        update(0);
                        if (render.activeMissionCinematic != &route.elToroArrival || !render.postFightCinematic ||
                            route.elToroArrival.motions.size() != 5 || route.elToroArrival.dialogue.size() != 6)
                            throw std::runtime_error("Script 30 did not start the authored arrival scene.");
                        for (int step = 0; step < 160 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.taggedFightScript ||
                            render.opening.payphone->postFight.nextCheckpoint->elToroFightObjective.empty() || playback.locoOpponents.size() != 2)
                            throw std::runtime_error("Script 30 did not stage the two authored opponents.");
                        // OG-261/OG-297: the fight program took its first step in the arrival scene's last frame, which
                        // only loaded Wait(1200)'s counter (Wait 0x33ad06; SCRIPT_VM.md, Wait 57).
                        update(1000);
                        update(201);
                        auto& first = playback.locoOpponents.at("Loco_00");
                        auto& last = playback.locoOpponents.at("Loco_01");
                        if (!first.taggedForKill || !last.taggedForKill)
                            throw std::runtime_error("Script 30 did not tag both opponents.");
                        first.health = 0;
                        update(16);
                        if (!render.taggedFightScript || !last.taggedForKill)
                            throw std::runtime_error("Script 30 cleared the fight before both opponents fell.");
                        last.health = 0;
                        // OG-261: the frame that sees the second kill runs WaitTagged (91) and Wait(1000)'s
                        // first call, which only loads the counter; the wait ends below zero (Wait 0x33ad06).
                        update(16);
                        update(1000);
                        if (!render.taggedFightScript)
                            throw std::runtime_error("Script 30 skipped its 1000 ms post-fight wait.");
                        update(1);
                        if (render.taggedFightScript || last.taggedForKill ||
                            render.pendingHummerCinematic != &route.elToroInterlude)
                            throw std::runtime_error("Script 30 did not queue the interlude after its authored wait.");
                        update(0);
                        if (render.activeMissionCinematic != &route.elToroInterlude || !render.postFightCinematic ||
                            route.elToroInterlude.cameras.size() != 2 || route.elToroInterlude.dialogue.size() != 3)
                            throw std::runtime_error("Script 30 did not start Latisha's interlude.");
                        for (int step = 0; step < 120 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.postFightCinematic || !render.taggedFightScript || playback.locoOpponents.size() != 3 ||
                            !std::all_of(playback.locoOpponents.begin(), playback.locoOpponents.end(),
                                         [](const auto& entry) { return entry.second.taggedForKill && entry.second.health > 0; }))
                            throw std::runtime_error("Script 30 did not restage and tag the second group.");
                        auto& lastSecond = playback.locoOpponents.at("Loco_02");
                        playback.locoOpponents.at("Loco_00").health = 0;
                        playback.locoOpponents.at("Loco_01").health = 0;
                        update(16);
                        if (!render.taggedFightScript || !lastSecond.taggedForKill)
                            throw std::runtime_error("Script 30 cleared the second fight before all three fell.");
                        lastSecond.health = 0;
                        // OG-261: as after the first fight, the kill frame loads Wait(1000)'s counter.
                        update(16);
                        update(1000);
                        if (!render.taggedFightScript)
                            throw std::runtime_error("Script 30 skipped its second 1000 ms post-fight wait.");
                        update(1);
                        if (render.taggedFightScript || lastSecond.taggedForKill ||
                            render.pendingHummerCinematic != &route.elToroDeparture)
                            throw std::runtime_error("Script 30 did not queue the Cooper departure after the second fight.");
                        update(0);
                        if (render.activeMissionCinematic != &route.elToroDeparture || !render.postFightCinematic ||
                            route.elToroDeparture.motions.size() != 4 || route.elToroDeparture.dialogue.size() != 1)
                            throw std::runtime_error("Script 30 did not start the authored Cooper departure.");
                        for (int step = 0; step < 120 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        // OG-261: the departure's seat (script 30 153 MoveTo(aCooper_00, Player)) reaches PlayerTest
                        // +372 = 5; the next PlayerTest update (case 5: enterCar, flag 0x400) seats the player, and
                        // WaitCheckpointCar (157) then enables its checkpoint, as at the script 31 handshake.
                        for (int step = 0; step < 4 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(0);
                        if (render.postFightCinematic || !playback.vehicle || !playback.vehicle->occupied ||
                            render.opening.vehicleActor != render.cooperActor || !render.elToroDriveScript ||
                            !render.elToroDriveMarker || render.opening.payphone->postFight.nextCheckpoint->elToroDriveObjective.empty() ||
                            !render.elToroDriveFirstSurface || render.checkpointMeshes[21].empty())
                            throw std::runtime_error("Script 30 did not stage the occupied Cooper and its drive objective.");
                        auto& car = *playback.vehicle;
                        const auto& gate = *route.elToroDriveCheckpoint;
                        const auto ground = render.terrain.groundContact(gate.position);
                        if (!ground) throw std::runtime_error("Missing retail Cooper drive test ground.");
                        // OG-261: WaitCheckpointCar (157) reads PlayerTest +0xf0 0x400, so the player leaves the
                        // Cooper by input (the exit press) to check the on-foot state, as at script 31 (OG-174).
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && (car.occupied || car.doorAction ||
                             (render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag)); ++step) update(16);
                        update(0);
                        if (!render.elToroDriveScript || render.elToroDriveMarker || playback.nextMissionVehicleAcquired)
                            throw std::runtime_error("Script 30 did not hide its checkpoint and highlight the Cooper on foot.");
                        placeSmokePlayer(render, gate.position);
                        update(0);
                        if (!render.elToroDriveScript)
                            throw std::runtime_error("Script 30 accepted the Cooper destination on foot.");
                        placeSmokePlayer(render, car.position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!car.occupied || !render.elToroDriveMarker || !playback.nextMissionVehicleAcquired)
                            throw std::runtime_error("Could not reenter the Cooper for its destination.");
                        car.position = gate.position;
                        car.position[2] = ground->height;
                        car.groundTriangle = ground->triangle;
                        update(0);
                        // OG-178: script 30 157-158: WaitCheckpointCar, StopObject(Player). The Cooper stops
                        // with the player in it; the finale (158-189) has no Player MoveTo.
                        if (render.elToroDriveMarker || render.elToroDriveScript || playback.scriptedVehicleExit ||
                            !car.occupied || car.speed != 0)
                            throw std::runtime_error("Script 30 did not accept and stop the Cooper at its destination.");
                        const auto cashBeforeFinale = playback.playerCash;
                        for (int step = 0; step < 320 && !render.postFightCinematic; ++step) update(16);
                        if (render.activeMissionCinematic != &route.elToroClosing || !render.postFightCinematic ||
                            !playback.vehicle || !playback.vehicle->occupied || route.elToroClosing.dialogue.size() != 6)
                            throw std::runtime_error("Script 30 did not start the Cooper delivery finale with the player seated.");
                        for (int step = 0; step < 180 && render.postFightCinematic; ++step) update(250, true);
                        // 188 Release(aCooper_00) leaves the car in the world; the seated player keeps it.
                        if (render.postFightCinematic || !playback.vehicle || !playback.vehicle->occupied ||
                            !playback.postLcVehicleActive || !playback.openingMissionsPaid[7] ||
                            playback.playerCash != cashBeforeFinale + route.elToroTitle->cashReward ||
                            render.missionRewardIndex != 7 || !render.missionRewardCash[7].descriptor ||
                            render.achievements->stat(49) != 8 || !render.nextMissionScript || !render.nextMissionMarker)
                            throw std::runtime_error("Script 30 did not pay and unlock its successor.");
                    }
                    if (postCooperDelivery && !postVan) {
                        auto& render = *cityRender;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        placeSmokePlayer(render, route.elToroCheckpoint->position);
                        update(0);
                        if (render.missionTitleIndex != 8 || !render.nextMissionFadeMs)
                            throw std::runtime_error("Script 31 did not start at El Toro after Continue.");
                        update(route.vanEntranceFadeMs);
                        if (!missionTitleActive(render) || cityMissionTitleText(render, 8).empty())
                            throw std::runtime_error("Script 31 did not present its retail title.");
                        update(4000);
                        if (render.activeMissionCinematic != &route.vanMissionIntro || !render.postFightCinematic ||
                            route.vanMissionIntro.dialogue.size() != 2 || route.vanMissionObjective.empty())
                            throw std::runtime_error("Script 31 did not start its authored opening.");
                        for (int step = 0; step < 120 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        auto& playback = render.playback;
                        if (render.postFightCinematic || !render.vanAcquisitionScript || !playback.vehicle ||
                            playback.vehicle->occupied || playback.nextMissionVehicleAcquired ||
                            render.opening.payphone->postFight.nextCheckpoint->vanMissionObjective.empty() ||
                            render.opening.actors.at(*render.opening.vehicleActor).name != "aVan_00")
                            throw std::runtime_error("Script 31 did not stage and track the required van.");
                        placeSmokePlayer(render, playback.vehicle->position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        // OG-174: WaitStolen completes once PlayerTest::startDriving seats the player,
                        // at the end of the native entry animation.
                        if (!playback.vehicle->occupied || playback.nextMissionVehicleAcquired || !render.vanAcquisitionScript)
                            throw std::runtime_error("Script 31 accepted its van before the player was seated.");
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!playback.vehicle->occupied || !playback.nextMissionVehicleAcquired || !render.vanAcquisitionScript)
                            throw std::runtime_error("Script 31 did not accept entry to its van.");
                        for (int step = 0; step < 7; ++step) update(1000);
                        if (!render.vanAcquisitionScript || playback.scriptedVehicleExit || render.pendingHummerCinematic)
                            throw std::runtime_error("Script 31 skipped the authored van wait.");
                        playback.vehicle->speed = 300;
                        update(1);
                        // OG-174: StopObject(aVan_00) (opcode 99) stops the van and does not exit it.
                        if (render.vanAcquisitionScript || playback.scriptedVehicleExit || playback.vehicle->speed != 0 ||
                            render.pendingHummerCinematic != &route.vanBriefing)
                            throw std::runtime_error("Script 31 did not stop its van and queue the briefing.");
                        for (int step = 0; step < 320 && !render.postFightCinematic; ++step) update(16);
                        if (render.activeMissionCinematic != &route.vanBriefing || !render.postFightCinematic ||
                            !playback.vehicle->occupied || route.vanBriefing.dialogue.size() != 1)
                            throw std::runtime_error("Script 31 did not start the briefing in the stopped van.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (!render.vanDriveScript || !render.vanDriveMarker || render.opening.payphone->postFight.nextCheckpoint->vanDriveObjective.empty() ||
                            !render.vanDriveFirstSurface || render.checkpointMeshes[22].empty())
                            throw std::runtime_error("Script 31 did not activate its drive objective.");
                        // OG-174: the player drives on from the briefing seated, so WaitCheckpointCar
                        // shows the checkpoint and leaves the van untracked until the van reaches it.
                        if (!playback.vehicle->occupied || !playback.nextMissionVehicleAcquired)
                            throw std::runtime_error("Script 31 left its van before the drive checkpoint.");
                        const auto& gate = *route.vanDriveCheckpoint;
                        const auto ground = render.terrain.groundContact(gate.position);
                        if (!ground) throw std::runtime_error("Missing retail van drive test ground.");
                        auto& van = *playback.vehicle;
                        van.position = gate.position;
                        van.position[2] = ground->height;
                        van.groundTriangle = ground->triangle;
                        placeSmokePlayer(render, van.position);
                        update(0);
                        // OG-178: WaitCheckpointCar, then StopObject(aVan_00): the van stops, the player stays
                        // seated, and the scene's MoveTo(Marker_C2M9P01, Player) teleports them out.
                        if (render.vanDriveMarker || render.vanDriveScript || playback.scriptedVehicleExit ||
                            !van.occupied || van.speed != 0 || render.pendingHummerCinematic != &route.vanArrival)
                            throw std::runtime_error("Script 31 did not accept the required van at its destination.");
                        for (int step = 0; step < 360 && !render.postFightCinematic; ++step) update(16);
                        if (render.activeMissionCinematic != &route.vanArrival || !render.postFightCinematic ||
                            !van.occupied || route.vanArrival.cameras.size() != 5 || route.vanArrival.motions.size() != 1)
                            throw std::runtime_error("Script 31 did not start the authored van arrival with the player seated.");
                        for (int step = 0; step < 160 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.postFightCinematic || !render.vanReentryScript || van.occupied ||
                            (render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag))
                            throw std::runtime_error("Script 31 did not teleport the player out and wait for reentry to the van.");
                        placeSmokePlayer(render, van.position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        update(100);
                        if (!render.vanReentryScript || render.postFightCinematic || !van.occupied)
                            throw std::runtime_error("Script 31 skipped the delay after reentry.");
                        update(1);
                        if (render.vanReentryScript || !render.postFightCinematic ||
                            render.activeMissionCinematic != &route.vanReentryBriefing ||
                            route.vanReentryBriefing.dialogue.size() != 1 || !route.vanSecondDriveCheckpoint)
                            throw std::runtime_error("Script 31 did not play the retail reentry briefing.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.vanDriveLeg != 1 || !render.vanDriveScript || !render.vanDriveMarker ||
                            !render.vanSecondDriveFirstSurface || render.checkpointMeshes[23].empty())
                            throw std::runtime_error("Script 31 did not activate the second van checkpoint.");
                        const auto& secondGate = *route.vanSecondDriveCheckpoint;
                        const auto secondGround = render.terrain.groundContact(secondGate.position);
                        if (!secondGround) throw std::runtime_error("Missing second van test ground.");
                        van.position = secondGate.position;
                        van.position[2] = secondGround->height;
                        van.groundTriangle = secondGround->triangle;
                        update(0);
                        if (render.pendingHummerCinematic != &route.vanSecondArrival ||
                            render.vanDriveMarker || playback.scriptedVehicleExit || !van.occupied || van.speed != 0)
                            throw std::runtime_error("Script 31 did not accept its second van checkpoint.");
                        for (int step = 0; step < 360 && !render.postFightCinematic; ++step) update(16);
                        // The scene's MoveTo(Marker_C2M9P02, Player) is at its time 0: the first scene frame
                        // teleports the player out.
                        if (render.activeMissionCinematic != &route.vanSecondArrival || !render.postFightCinematic ||
                            van.occupied || route.vanSecondArrival.cameras.size() != 2 ||
                            route.vanSecondArrival.motions.size() != 2 || route.vanProtectObjective.empty())
                            throw std::runtime_error("Script 31 did not start Juan's second van scene.");
                        for (int step = 0; step < 160 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.postFightCinematic || !render.vanProtectionScript || van.occupied ||
                            render.opening.payphone->postFight.nextCheckpoint->vanProtectObjective.empty() || playback.locoOpponents.size() != 4)
                            throw std::runtime_error("Script 31 did not start the protection encounter.");
                        auto& first = playback.locoOpponents.at("Loco_00");
                        auto& second = playback.locoOpponents.at("Loco_01");
                        auto& juan = playback.locoOpponents.at("Juan_00");
                        const auto approachStart = first.pose.position;
                        for (int step = 0; step < 8; ++step) update(1000);
                        if (first.rangedTarget || first.taggedForKill || first.pose.position == approachStart)
                            throw std::runtime_error("Script 31 skipped the attackers' retail approach.");
                        update(1);
                        if (first.rangedTarget != "Juan_00" || second.rangedTarget != "Juan_00" ||
                            !first.taggedForKill || !second.taggedForKill)
                            throw std::runtime_error("Script 31 did not direct and tag both attackers.");
                        const auto healthBeforeShot = juan.health;
                        update(16);
                        if (juan.health >= healthBeforeShot || playback.missionFailure)
                            throw std::runtime_error("Script 31 attackers did not damage Juan.");
                        first.health = 0;
                        update(16);
                        if (!render.vanProtectionScript || !second.taggedForKill)
                            throw std::runtime_error("Script 31 released its protection gate too early.");
                        second.health = 0;
                        update(16);
                        update(1000);
                        // Wait(1000) after the tagged kills: the first call only loads the counter, and the
                        // wait ends once the counter drops below zero (SCRIPT_VM.md, Wait 57).
                        update(1);
                        if (render.vanProtectionScript || second.taggedForKill ||
                            render.pendingHummerCinematic != &route.vanHandshake)
                            throw std::runtime_error("Script 31 did not queue the handshake after the protection fight.");
                        update(0);
                        if (render.activeMissionCinematic != &route.vanHandshake || !render.postFightCinematic ||
                            route.vanHandshake.cameras.size() != 2 || route.vanHandshake.motions.size() != 3)
                            throw std::runtime_error("Script 31 did not start the authored handshake.");
                        for (int step = 0; step < 160 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        // OG-174: the handshake seat reaches PlayerTest +372 = 5; the next PlayerTest update
                        // (case 5: enterCar, flag 0x400) seats the player, and then WaitStolen ends.
                        for (int step = 0; step < 4 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(0);
                        if (!render.vanHandshakeScript || !van.occupied || !first.disabled || !second.disabled)
                            throw std::runtime_error("Script 31 did not board the van and hide the defeated attackers.");
                        update(100);
                        if (render.postFightCinematic)
                            throw std::runtime_error("Script 31 skipped the post-handshake wait.");
                        update(1);
                        if (render.vanHandshakeScript || !render.postFightCinematic ||
                            render.activeMissionCinematic != &route.vanHandshakeBriefing || !route.vanThirdDriveCheckpoint)
                            throw std::runtime_error("Script 31 did not start the next van briefing.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.vanDriveLeg != 2 || !render.vanDriveScript || !render.vanDriveMarker ||
                            !render.vanThirdDriveFirstSurface || render.checkpointMeshes[24].empty())
                            throw std::runtime_error("Script 31 did not activate the third van checkpoint.");
                        const auto& thirdGate = *route.vanThirdDriveCheckpoint;
                        const auto thirdGround = render.terrain.groundContact(thirdGate.position);
                        if (!thirdGround) throw std::runtime_error("Missing third van test ground.");
                        van.position = thirdGate.position;
                        van.position[2] = thirdGround->height;
                        van.groundTriangle = thirdGround->triangle;
                        update(0);
                        if (render.pendingHummerCinematic != &route.vanThirdArrival ||
                            render.vanDriveMarker || playback.scriptedVehicleExit || !van.occupied || van.speed != 0)
                            throw std::runtime_error("Script 31 did not accept the third van checkpoint.");
                        for (int step = 0; step < 360 && !render.postFightCinematic; ++step) update(16);
                        // MoveTo(Marker_C2M9P03, Player) at the scene's time 0.
                        if (render.activeMissionCinematic != &route.vanThirdArrival || !render.postFightCinematic || van.occupied)
                            throw std::runtime_error("Script 31 did not start the third van scene.");
                        for (int step = 0; step < 96 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (!render.vanPoliceWaitScript || van.occupied ||
                            render.opening.payphone->postFight.nextCheckpoint->vanPoliceWaitObjective.empty())
                            throw std::runtime_error("Script 31 did not activate its police wait.");
                        for (int step = 0; step < 6; ++step) update(1000);
                        if (!render.vanPoliceWaitScript || render.pendingHummerCinematic)
                            throw std::runtime_error("Script 31 skipped the retail police delay.");
                        update(1);
                        if (render.pendingHummerCinematic != &route.vanPoliceReveal)
                            throw std::runtime_error("Script 31 did not queue the police reveal.");
                        update(0);
                        if (render.activeMissionCinematic != &route.vanPoliceReveal || !render.postFightCinematic ||
                            route.vanPoliceReveal.dialogue.size() != 2 || route.vanPoliceWantedLevel != 2 ||
                            route.vanPoliceObjective.empty())
                            throw std::runtime_error("Script 31 did not start the authored police reveal.");
                        for (int step = 0; step < 120 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (!render.vanPoliceEscapeScript || render.vanEnteredForEscape || render.wanted.level() != 2 ||
                            render.achievements->stat(26) != 2 || !render.wantedStars[1].descriptor)
                            throw std::runtime_error("Script 31 did not apply its wanted level and van objective.");
                        placeSmokePlayer(render, van.position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!van.occupied || !render.vanEnteredForEscape || !render.vanPoliceEscapeScript)
                            throw std::runtime_error("Script 31 did not wait for zero stars after van entry.");
                        const auto& pool = render.spawnScheduler->spawnPool();
                        size_t officer = 0;
                        while (officer < pool.capacity() && (pool.metatype(officer) != 48 || render.spawnPoses[officer]))
                            ++officer;
                        if (officer == pool.capacity()) throw std::runtime_error("Pursuit fixture has no officer slot.");
                        const CityCameraPose nearby{van.position, van.position};
                        const CityBounds emptyQuery{{100000, 100000, 0}, {100000, 100000, 0}};
                        render.spawnPoses[officer] = CityRender::SpawnPose{
                            CityPlayerPose{van.position, 0}, {}, 5, 5};
                        for (int tick = 0; tick < 70; ++tick)
                            updateCitySpawns(render, nearby, emptyQuery, *playback.player, &van, 250);
                        if (!render.wanted.beingPursued() || render.wanted.level() != 2)
                            throw std::runtime_error("Police contact did not hold the wanted level.");
                        render.spawnPoses[officer].reset();
                        const CityCameraPose away{{100000, 100000, 0}, {100000, 100001, 0}};
                        for (int tick = 0; tick < 130; ++tick)
                            updateCitySpawns(render, away, emptyQuery, *playback.player, &van, 250);
                        update(0);
                        if (render.wanted.level() != 0 || render.wanted.beingPursued() ||
                            !render.vanPoliceEscapeScript || !render.vanEscapeCleared ||
                            render.opening.payphone->postFight.nextCheckpoint->vanEscapeClearedObjective.empty())
                            throw std::runtime_error("Script 31 did not enter its post-pursuit wait.");
                        update(1000);
                        update(1000);
                        if (!render.vanPoliceEscapeScript || render.pendingHummerCinematic)
                            throw std::runtime_error("Script 31 skipped its two-second post-pursuit wait.");
                        update(1);
                        // OG-178: script 31 191-194: cinematic start, StopObject(Player), Dialog, cinematic
                        // end. The van stops and the player stays in it.
                        if (render.pendingHummerCinematic != &route.vanEscapeDebrief || playback.scriptedVehicleExit ||
                            !van.occupied || van.speed != 0)
                            throw std::runtime_error("Script 31 did not queue the debrief with the van stopped.");
                        for (int step = 0; step < 360 && !render.postFightCinematic; ++step) update(16);
                        if (!render.postFightCinematic || render.activeMissionCinematic != &route.vanEscapeDebrief ||
                            !render.postFightCinematic->activeDialogue() || !van.occupied ||
                            !render.missionCaptionBases.count(&route.vanEscapeDebrief))
                            throw std::runtime_error("Script 31 did not present the post-pursuit dialogue in the van.");
                        update(16, true);
                        update(0);
                        // Seated, WaitCheckpointCar (196) shows the fourth checkpoint and tracks the van.
                        if (!render.vanDriveScript || !render.vanDriveMarker || !playback.nextMissionVehicleAcquired ||
                            render.vanDriveLeg != 3 || !van.occupied)
                            throw std::runtime_error("Script 31 did not show the fourth checkpoint to the seated player.");
                        // The player leaves the van by input (the exit press) to check the on-foot state.
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && (van.occupied || van.doorAction ||
                             (render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag)); ++step) update(16);
                        update(0);
                        // OG-174: on foot, WaitCheckpointCar hides the checkpoint and highlights the van.
                        if (!render.vanDriveScript || render.vanDriveMarker || playback.nextMissionVehicleAcquired || render.vanDriveLeg != 3 ||
                            !route.vanFourthDriveCheckpoint || route.vanFourthDriveCheckpoint->name != "CheckpointDrive_C2M903" ||
                            render.opening.payphone->postFight.nextCheckpoint->vanFourthDriveObjective.empty() || render.checkpointMeshes[25].empty())
                            throw std::runtime_error("Script 31 did not display the fourth van objective and checkpoint.");
                        const auto& fourth = *route.vanFourthDriveCheckpoint;
                        placeSmokePlayer(render, fourth.position);
                        update(0);
                        if (!render.vanDriveScript) throw std::runtime_error("The fourth checkpoint accepted the player on foot.");
                        placeSmokePlayer(render, van.position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!van.occupied || !render.vanDriveMarker || !playback.nextMissionVehicleAcquired)
                            throw std::runtime_error("Could not reenter the van for the fourth checkpoint.");
                        van.position = fourth.position;
                        update(0);
                        if (render.vanDriveScript || render.vanDriveMarker || playback.scriptedVehicleExit ||
                            !van.occupied || van.speed != 0 || render.pendingHummerCinematic != &route.vanFourthArrival)
                            throw std::runtime_error("The fourth checkpoint did not queue the arrival with the van stopped.");
                        for (int step = 0; step < 360 && !render.postFightCinematic; ++step) update(16);
                        const auto& arrival = route.vanFourthArrival;
                        // MoveTo(Marker_C2M9P04, Player) at the scene's time 0.
                        if (!render.postFightCinematic || render.activeMissionCinematic != &arrival || van.occupied ||
                            route.vanFourthArrivalFadeMs != 250 || arrival.dialogue.size() != 5 ||
                            arrival.motions.size() != 6 || arrival.cameras.size() != 5 ||
                            arrival.audio.size() != 2 || !render.missionCaptionBases.count(&arrival))
                            throw std::runtime_error("The fourth van arrival did not present its authored scene.");
                        for (int step = 0; step < 180 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        const auto staged = cityStagedVehiclePose(arrival, "aVan_00", render.terrain, arrival.durationMs);
                        if (render.postFightCinematic || !render.vanReentryScript || van.occupied ||
                            render.opening.payphone->postFight.nextCheckpoint->vanFinalEntryObjective.empty() ||
                            !staged || van.position != staged->position || playback.nextMissionVehicleAcquired)
                            throw std::runtime_error("The fourth arrival did not stage the final van reentry.");
                        placeSmokePlayer(render, van.position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        const auto beforeCash = playback.playerCash;
                        const auto beforeMissions = render.achievements->stat(49);
                        for (int step = 0; step < 360 && van.doorAction; ++step) update(16);
                        if (van.doorAction) throw std::runtime_error("The final van door animation did not finish.");
                        for (int step = 0; step < 4 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        // OG-174: the final WaitStolen completes once the entry animation seats the player.
                        if (render.vanReentryScript || !van.occupied ||
                            render.pendingHummerCinematic != &route.vanClosing)
                            throw std::runtime_error("Final van reentry did not queue the closing and clear protection.");
                        update(0);
                        update(249);
                        if (render.postFightCinematic || !render.pendingHummerCinematic)
                            throw std::runtime_error("The van closing skipped its entrance fade.");
                        update(1);
                        if (!render.postFightCinematic || render.activeMissionCinematic != &route.vanClosing ||
                            !playback.vehicle || !playback.vehicle->occupied ||
                            !render.missionCaptionBases.count(&route.vanClosing))
                            throw std::runtime_error("The van closing did not start with the player seated.");
                        update(250);
                        if (!render.postFightCinematic->activeDialogue())
                            throw std::runtime_error("The van closing did not show its retail dialogue.");
                        for (int step = 0; step < 24 && render.postFightCinematic; ++step) update(100, true);
                        update(0);
                        if (render.postFightCinematic || playback.vehicle || !playback.openingMissionsPaid[8] ||
                            playback.playerCash != beforeCash + route.vanMissionTitle->cashReward ||
                            render.achievements->stat(49) != beforeMissions + 1 || render.missionRewardIndex != 8 ||
                            !render.missionRewardCash[8].descriptor ||
                            !render.nextMissionScript || !render.nextMissionMarker ||
                            route.vanUnlockedScript != windowsPostVanCheckpointScript)
                            throw std::runtime_error("Van closing did not pay out, remove the van, and unlock Script 19.");
                        update(0);
                        if (playback.playerCash != beforeCash + route.vanMissionTitle->cashReward)
                            throw std::runtime_error("The van closing repeated its payout.");
                        std::cout << "Verified the van closing, payout, and Script 19 unlock.\n" << std::flush;
                    }
                    if (postVan && !postScript19) {
                        auto& render = *cityRender;
                        auto& playback = render.playback;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        placeSmokePlayer(render, route.elToroCheckpoint->position);
                        update(0);
                        if (render.missionTitleIndex != 9 || !render.nextMissionFadeMs ||
                            route.script19EntranceFadeMs != 200 || route.script19Title->id != 2)
                            throw std::runtime_error("Script 19 did not start at the El Toro checkpoint.");
                        update(route.script19EntranceFadeMs);
                        if (!missionTitleActive(render) || cityMissionTitleText(render, 9).empty())
                            throw std::runtime_error("Script 19 did not prepare the retail title.");
                        update(4000);
                        if (render.activeMissionCinematic != &route.script19Intro || !render.postFightCinematic ||
                            !playback.vehicle || route.script19Intro.dialogue.size() != 3 ||
                            route.script19Intro.cameras.size() != 2 || route.script19Intro.audio.size() != 3)
                            throw std::runtime_error("Script 19 did not stage the retail opening.");
                        for (int step = 0; step < 100 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (!render.missionCarDriveScript || render.missionCarDriveMarker ||
                            render.missionCarDriveObjectiveActive || render.opening.payphone->postFight.nextCheckpoint->script19VehicleObjective.empty() ||
                            render.opening.actors.at(*render.opening.vehicleActor).name != route.postBasketballVehicle)
                            throw std::runtime_error("Script 19 did not activate the vehicle acquisition objective.");
                        auto& car = *playback.vehicle;
                        placeSmokePlayer(render, car.position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        // OG-174: WaitStolen / WaitCheckpointCar see the player in the car once
                        // PlayerTest::startDriving seats them, at the end of the native entry animation.
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!car.occupied || !render.missionCarDriveMarker || !render.missionCarDriveObjectiveActive ||
                            render.opening.payphone->postFight.nextCheckpoint->script19DriveObjective.empty() || render.checkpointMeshes[26].empty())
                            throw std::runtime_error("Script 19 did not activate the first drive checkpoint.");
                        const auto& drive = *route.script19DriveCheckpoint;
                        if (drive.name != "Checkpoint_C2M1001")
                            throw std::runtime_error("Script 19 selected the wrong drive checkpoint.");
                        const auto ground = render.terrain.groundContact(drive.position, std::nullopt, 300, 300);
                        if (!ground) throw std::runtime_error("Missing Script 19 first checkpoint ground.");
                        car.position = drive.position;
                        car.position[2] = ground->height;
                        car.groundTriangle = ground->triangle;
                        update(0);
                        if (render.missionCarDriveScript || render.missionCarDriveMarker ||
                            render.pendingHummerCinematic != &route.script19Arrival)
                            throw std::runtime_error("The Script 19 checkpoint did not queue the arrival.");
                        update(300);
                        update(199);
                        if (!car.occupied || playback.scriptedVehicleExit || render.postFightCinematic)
                            throw std::runtime_error("The Script 19 arrival skipped its 300 ms fade and 200 ms wait.");
                        update(1);
                        // OG-178: script 19 30-33: FadeOut 300, Wait 200, StopObject(Player), cinematic start.
                        // No Player MoveTo in the scene: the player stays seated.
                        const auto& arrival = route.script19Arrival;
                        if (!car.occupied || car.speed != 0 || playback.scriptedVehicleExit ||
                            render.activeMissionCinematic != &arrival)
                            throw std::runtime_error("The Script 19 arrival did not stop the car and start with the player seated.");
                        if (!render.postFightCinematic || render.activeMissionCinematic != &arrival || !car.occupied ||
                            arrival.cameras.size() != 3 || arrival.motions.size() != 2 ||
                            arrival.dialogue.size() != 1 || !render.missionCaptionBases.count(&arrival))
                            throw std::runtime_error("Script 19 did not stage the authored arrival cinematic.");
                        for (int step = 0; step < 100 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.script19FightObjectiveActive ||
                            render.opening.payphone->postFight.nextCheckpoint->script19FightObjective.empty() || !playback.locoOpponents.count("Loco_00") ||
                            !playback.locoOpponents.count("Loco_01"))
                            throw std::runtime_error("Script 19 did not return from the arrival to its two opponents.");
                        // The arrival leaves the player seated (no Player MoveTo in script 19 33-53).
                        if (!car.occupied) throw std::runtime_error("Script 19 arrival took the player out of the car.");
                        update(0);
                        auto& first = playback.locoOpponents.at("Loco_00");
                        auto& second = playback.locoOpponents.at("Loco_01");
                        if (!render.taggedFightScript || !first.taggedForKill || second.taggedForKill)
                            throw std::runtime_error("Script 19 did not tag its first opponent before the delay.");
                        update(400);
                        if (second.taggedForKill) throw std::runtime_error("Script 19 skipped its target delay.");
                        update(1);
                        if (!second.taggedForKill) throw std::runtime_error("Script 19 did not tag its second opponent.");
                        first.health = 0;
                        update(0);
                        if (!render.taggedFightScript || !second.taggedForKill)
                            throw std::runtime_error("Script 19 cleared the fight with an opponent alive.");
                        second.health = 0;
                        update(0);
                        update(800);
                        if (!render.taggedFightScript || second.taggedForKill || render.pendingHummerCinematic)
                            throw std::runtime_error("Script 19 skipped its post-fight wait.");
                        update(1);
                        if (render.pendingHummerCinematic != &route.script19Interlude ||
                            render.script19FightObjectiveActive)
                            throw std::runtime_error("Script 19 did not queue the first combat interlude.");
                        update(249);
                        if (render.postFightCinematic) throw std::runtime_error("Script 19 skipped the interlude fade.");
                        update(1);
                        if (!render.postFightCinematic || render.activeMissionCinematic != &route.script19Interlude ||
                            route.script19Interlude.dialogue.size() != 1 ||
                            route.script19Interlude.deferredDisables.size() != 2 ||
                            !render.missionCaptionBases.count(&route.script19Interlude))
                            throw std::runtime_error("Script 19 did not present the retail interlude.");
                        for (int step = 0; step < 30 && render.postFightCinematic; ++step) update(100, true);
                        if (render.postFightCinematic || !render.taggedFightScript || !render.script19FightFadeMs ||
                            playback.locoOpponents.size() != 3 || playback.locoOpponents.count("Loco_00") ||
                            playback.locoOpponents.count("Loco_01"))
                            throw std::runtime_error("Script 19 interlude did not stage the second fight.");
                        const auto allTagged = [&] {
                            return std::all_of(playback.locoOpponents.begin(), playback.locoOpponents.end(),
                                [](const auto& entry) { return entry.second.taggedForKill; });
                        };
                        update(199);
                        if (allTagged() || !render.script19FightFadeMs)
                            throw std::runtime_error("Script 19 skipped the second fight reveal.");
                        update(1);
                        if (!allTagged()) throw std::runtime_error("Script 19 did not tag its second group.");
                        playback.locoOpponents.at("Loco_02").health = 0;
                        playback.locoOpponents.at("Loco_03").health = 0;
                        update(0);
                        if (!render.taggedFightScript || !playback.locoOpponents.at("Loco_04").taggedForKill)
                            throw std::runtime_error("Script 19 cleared the second fight with an opponent alive.");
                        playback.locoOpponents.at("Loco_04").health = 0;
                        update(0);
                        update(1000);
                        if (!render.taggedFightScript || render.pendingHummerCinematic)
                            throw std::runtime_error("Script 19 skipped the second fight cleanup wait.");
                        update(1);
                        if (render.pendingHummerCinematic != &route.script19SecondDebrief || render.script19FightObjectiveActive)
                            throw std::runtime_error("Script 19 did not queue the second fight debrief.");
                        update(0);
                        if (!render.postFightCinematic || render.activeMissionCinematic != &route.script19SecondDebrief ||
                            !render.postFightCinematic->activeDialogue() ||
                            !render.missionCaptionBases.count(&route.script19SecondDebrief))
                            throw std::runtime_error("Script 19 did not present the second fight dialogue.");
                        update(16, true);
                        if (render.postFightCinematic || !render.taggedFightScript ||
                            playback.locoOpponents.size() != 4 || playback.locoOpponents.count("Loco_04"))
                            throw std::runtime_error("Script 19 second debrief did not stage four fresh guards.");
                        update(0);
                        if (!allTagged()) throw std::runtime_error("Script 19 did not mark all four guards.");
                        for (auto& [name, guard] : playback.locoOpponents)
                            if (name != "LocoGuard_03") guard.health = 0;
                        update(0);
                        if (!render.taggedFightScript || render.script19ReturnMarker)
                            throw std::runtime_error("Script 19 opened its return checkpoint with a guard alive.");
                        playback.locoOpponents.at("LocoGuard_03").health = 0;
                        update(0);
                        update(1000);
                        if (render.script19ReturnMarker) throw std::runtime_error("Script 19 skipped its guard cleanup wait.");
                        update(1);
                        if (!render.script19ReturnMarker || render.script19FightObjectiveActive ||
                            render.opening.payphone->postFight.nextCheckpoint->script19ReturnObjective.empty() || render.checkpointMeshes[27].empty())
                            throw std::runtime_error("Script 19 did not activate its return checkpoint.");
                        const auto& returnGate = *route.script19ReturnCheckpoint;
                        if (returnGate.name != "Checkpoint_C2M101")
                            throw std::runtime_error("Script 19 loaded the wrong return checkpoint.");
                        // The player is still seated (no exit in script 19 33-104). They leave the car by
                        // input (the exit press) and walk to the return checkpoint.
                        if (!car.occupied) throw std::runtime_error("Script 19 fights took the player out of the car.");
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        for (int step = 0; step < 400 && (car.occupied || car.doorAction ||
                             (render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag)); ++step) update(16);
                        if (car.occupied || car.doorAction)
                            throw std::runtime_error("Script 19 player could not leave the car for the return checkpoint.");
                        placeSmokePlayer(render, returnGate.position);
                        update(0);
                        if (render.taggedFightScript || render.script19ReturnMarker ||
                            render.pendingHummerCinematic != &route.script19Closing)
                            throw std::runtime_error("Script 19 did not queue the closing from its return checkpoint.");
                        const auto beforeCash = playback.playerCash;
                        const auto beforeMissions = render.achievements->stat(49);
                        update(500);
                        update(249);
                        if (render.postFightCinematic || !playback.vehicle)
                            throw std::runtime_error("Script 19 skipped the 500 ms fade and 250 ms closing wait.");
                        update(1);
                        if (!render.postFightCinematic || render.activeMissionCinematic != &route.script19Closing ||
                            playback.vehicle || route.script19Closing.dialogue.size() != 2 ||
                            route.script19Closing.cameras.size() != 2 || route.script19Closing.motions.size() != 1 ||
                            route.script19Closing.audio.size() != 2 || !render.missionCaptionBases.count(&route.script19Closing))
                            throw std::runtime_error("Script 19 did not start its retail closing after removing the car.");
                        for (int step = 0; step < 80 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !playback.openingMissionsPaid[9] ||
                            playback.playerCash != beforeCash + route.script19Title->cashReward ||
                            render.achievements->stat(49) != beforeMissions + 1 || render.missionRewardIndex != 9 ||
                            !render.missionRewardCash[9].descriptor ||
                            !render.nextMissionScript || !render.nextMissionMarker ||
                            route.script19UnlockedScript != windowsPostScript19CheckpointScript)
                            throw std::runtime_error("Script 19 did not award its payout and unlock Script 20.");
                        update(0);
                        if (playback.playerCash != beforeCash + route.script19Title->cashReward)
                            throw std::runtime_error("Script 19 repeated its payout.");
                        std::cout << "Verified the Script 19 closing, payout, and Script 20 unlock.\n" << std::flush;
                    }
                    if (postScript19 && !postScript20) {
                        auto& render = *cityRender;
                        auto& playback = render.playback;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        placeSmokePlayer(render, route.elToroCheckpoint->position);
                        update(0);
                        if (render.missionTitleIndex != 10 || !render.nextMissionFadeMs ||
                            route.script20EntranceFadeMs != 250 || route.script20Title->id != 3)
                            throw std::runtime_error("Script 20 did not start at El Toro's checkpoint.");
                        update(route.script20EntranceFadeMs);
                        if (!missionTitleActive(render) || cityMissionTitleText(render, 10).empty())
                            throw std::runtime_error("Script 20 did not present the retail title.");
                        update(4000);
                        if (!render.postFightCinematic || render.activeMissionCinematic != &route.script20Intro ||
                            !playback.vehicle || route.script20Intro.dialogue.size() != 2 ||
                            route.script20Intro.cameras.size() != 2 || route.script20Intro.audio.size() != 3)
                            throw std::runtime_error("Script 20 did not stage the retail opening.");
                        for (int step = 0; step < 100 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (render.postFightCinematic || !render.missionCarDriveScript || render.missionCarDriveMarker ||
                            render.opening.payphone->postFight.nextCheckpoint->script20DriveObjective.empty())
                            throw std::runtime_error("Script 20 did not activate its vehicle objective.");
                        auto& car = *playback.vehicle;
                        placeSmokePlayer(render, car.position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        // OG-174: WaitStolen / WaitCheckpointCar see the player in the car once
                        // PlayerTest::startDriving seats them, at the end of the native entry animation.
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!car.occupied || !render.missionCarDriveMarker || render.checkpointMeshes[28].empty())
                            throw std::runtime_error("Script 20 did not activate its first checkpoint after entry.");
                        const auto& target = *route.script20DriveCheckpoint;
                        if (target.name != "Checkpoint_C2M1101")
                            throw std::runtime_error("Script 20 loaded the wrong checkpoint.");
                        car.position = target.position;
                        update(0);
                        const auto& arrival = route.script20Arrival;
                        if (render.missionCarDriveScript || render.missionCarDriveMarker ||
                            render.pendingHummerCinematic != &arrival)
                            throw std::runtime_error("Script 20 did not queue the authored arrival.");
                        update(499);
                        if (!car.occupied || render.postFightCinematic)
                            throw std::runtime_error("Script 20 skipped its 500 ms arrival fade.");
                        update(1);
                        if (car.occupied || !render.postFightCinematic ||
                            render.activeMissionCinematic != &arrival || arrival.cameras.size() != 8 ||
                            arrival.motions.size() != 4 || arrival.dialogue.size() != 2 ||
                            !render.missionCaptionBases.count(&arrival))
                            throw std::runtime_error("Script 20 did not stage the authored arrival.");
                        for (int step = 0; step < 120 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || render.activeMissionCinematic || !render.taggedFightScript ||
                            render.opening.payphone->postFight.nextCheckpoint->script20FightObjective.empty() || playback.locoOpponents.size() != 7)
                            throw std::runtime_error("Script 20 did not start the shootout after arrival.");
                        // OG-297: the fight program took its first steps in the arrival scene's last frame.
                        using Side = CityFightOpponent::Side;
                        unsigned tagged = 0;
                        for (auto& [name, opponent] : playback.locoOpponents) {
                            if (!opponent.taggedForKill) {
                                if (opponent.side != Side::friendly)
                                    throw std::runtime_error("Script 20 did not preserve its friendly actors.");
                                // OG-264: a speculative evaluate (wouldFail), not a copy's update(): copies
                                // share the CHudManager binding.
                                const auto cause = playback.missionConditions.wouldFail(false, playback.player->position,
                                    [&](std::string_view actor) -> std::optional<RetailMissionTargetState> {
                                        const auto& target = playback.locoOpponents.at(std::string(actor));
                                        return RetailMissionTargetState{target.pose.position, actor == name};
                                    });
                                if (cause != -1)
                                    throw std::runtime_error("Script 20 did not protect a friendly actor.");
                                continue;
                            }
                            if (opponent.side != Side::hostile)
                                throw std::runtime_error("Script 20 tagged a friendly actor.");
                            ++tagged;
                            if (name != "Loco_03") opponent.health = 0;
                        }
                        update(0);
                        if (tagged != 4 || !render.taggedFightScript)
                            throw std::runtime_error("Script 20 did not wait for all four opponents.");
                        playback.locoOpponents.at("Loco_03").health = 0;
                        update(0);
                        update(1000);
                        if (!render.taggedFightScript)
                            throw std::runtime_error("Script 20 skipped its 1000 ms post-fight wait.");
                        const auto& interlude = route.script20Interlude;
                        update(1);
                        if (render.taggedFightScript || playback.missionFailure ||
                            render.pendingHummerCinematic != &interlude)
                            throw std::runtime_error("Script 20 did not queue its second encounter cinematic.");
                        const auto juanHealth = playback.locoOpponents.at("Juan_00").health;
                        update(0);
                        if (!render.postFightCinematic || render.activeMissionCinematic != &interlude ||
                            !render.missionCaptionBases.count(&interlude) || interlude.cameras.size() != 4 ||
                            interlude.motions.size() != 7 || interlude.dialogue.size() != 1)
                            throw std::runtime_error("Script 20 did not bind the retail second encounter cinematic.");
                        for (int step = 0; step < 120 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.taggedFightScript ||
                            playback.locoOpponents.at("Juan_00").health != juanHealth)
                            throw std::runtime_error("Script 20 did not resume combat with the surviving allies.");
                        update(0);
                        for (auto& [name, opponent] : playback.locoOpponents) {
                            if (opponent.side != Side::hostile) continue;
                            if (!opponent.taggedForKill || opponent.health <= 0)
                                throw std::runtime_error("Script 20 did not restore and tag the second wave.");
                            opponent.health = 0;
                        }
                        update(500);
                        if (!render.taggedFightScript)
                            throw std::runtime_error("Script 20 skipped its second fight's 500 ms wait.");
                        update(1);
                        if (render.taggedFightScript || render.pendingHummerCinematic != &route.script20Retreat ||
                            playback.missionConditions.wouldFail(false, playback.player->position,
                                [](std::string_view) -> std::optional<RetailMissionTargetState> {
                                    return RetailMissionTargetState{{}, true};
                                }))
                            throw std::runtime_error("Script 20 did not clear ally protection after its second fight.");
                        const auto& retreat = route.script20Retreat;
                        update(0);
                        if (!render.postFightCinematic || render.activeMissionCinematic != &retreat ||
                            !render.missionCaptionBases.count(&retreat) || retreat.cameras.size() != 8 ||
                            retreat.motions.size() != 10 || retreat.dialogue.size() != 2 || retreat.audio.size() != 2 ||
                            retreat.actorAnimations.at("ElToro_00").back().loop.name != "move_dead_idle")
                            throw std::runtime_error("Script 20 did not bind the retail retreat cinematic.");
                        for (int step = 0; step < 150 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.script20RetreatScript ||
                            render.opening.payphone->postFight.nextCheckpoint->script20RetreatObjective.empty() || playback.locoOpponents.size() != 4)
                            throw std::runtime_error("Script 20 did not start the retail escape objective.");
                        auto& firstPursuer = playback.locoOpponents.at("Loco_00");
                        // OG-261/OG-297: the retreat program took its first step in the retreat scene's last frame, which
                        // only loaded Wait(1000)'s counter (Wait 0x33ad06; SCRIPT_VM.md, Wait 57).
                        placeSmokePlayer(render, firstPursuer.pose.position);
                        update(1000);
                        if (firstPursuer.rangedTarget) throw std::runtime_error("Script 20 attack began before the retail wait.");
                        update(1);
                        if (!render.script20RetreatScript || firstPursuer.rangedTarget != "Player" ||
                            firstPursuer.disablePending)
                            throw std::runtime_error("Script 20 did not wait for escape from the first pursuer.");
                        placeSmokePlayer(render, {playback.player->position[0] + 30000, playback.player->position[1],
                                                  playback.player->position[2]}, 1500);
                        update(0);
                        const auto allDisabling = std::all_of(playback.locoOpponents.begin(), playback.locoOpponents.end(),
                            [](const auto& entry) { return entry.second.disabled || entry.second.disablePending; });
                        if (render.script20RetreatScript || !allDisabling)
                            throw std::runtime_error("Script 20 did not release the escape objective after outranging all pursuers.");
                        const auto cashBeforeClosing = playback.playerCash;
                        if (render.pendingHummerCinematic != &route.script20Closing || render.script32Unlocked)
                            throw std::runtime_error("Script 20 skipped its closing dialogue.");
                        update(0);
                        if (!render.postFightCinematic || render.activeMissionCinematic != &route.script20Closing ||
                            !render.missionCaptionBases.count(&route.script20Closing) || route.script20Closing.dialogue.size() != 1)
                            throw std::runtime_error("Script 20 did not stage the authored closing dialogue.");
                        for (int step = 0; step < 32 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.script32Unlocked || !render.nextMissionMarker ||
                            playback.playerCash != cashBeforeClosing)
                            throw std::runtime_error("Script 20 did not unlock Script 32 after dialogue.");
                        std::cout << "Verified Script 20's opening, both shootouts, escape, and closing.\n" << std::flush;
                    }
                    if (postScript19 && !postScript32) {
                        const auto& render = *cityRender;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        if (!render.script32Unlocked || render.opening.payphone->postFight.nextCheckpoint->script32Objective.empty() ||
                            render.checkpointMeshes[29].empty() || route.script32Checkpoint->name != "CheckpointWalk_C3M0_01")
                            throw std::runtime_error("Script 32 did not expose its retail objective and marker.");
                    }
                    if (postScript20 && !postScript32) {
                        auto& render = *cityRender;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        auto& playback = render.playback;
                        const auto chapters = render.achievements->stat(24);
                        const auto missions = render.achievements->stat(49);
                        const auto missionCash = render.achievements->stat(8);
                        const auto cash = playback.playerCash;
                        const auto rewardIndex = render.missionRewardIndex;
                        // OG-236: this save was written by script 20's Script::finalize 0x339c81 (its last
                        // command is UnlockScript(32)) while mission 3 of its MissionStart still ran.
                        // SaveGame::SampleAndSave 0x344821 stores no Mission word, and LoadAndApply 0x34425d
                        // runs resetGame(true, -1) 0x33ed95, whose missionIdle 0x33d2e1 runs Mission::idle.
                        if (render.mission.fields().currentMissionId != -1 || render.mission.getState() != 0)
                            throw std::runtime_error("Continue did not leave the Mission idle as LoadAndApply does.");
                        placeSmokePlayer(render, route.script32Checkpoint->position);
                        update(0);
                        if (render.nextMissionMarker || render.pendingHummerCinematic != &route.script32Intro ||
                            route.script32EntranceFadeMs != 500)
                            throw std::runtime_error("Script 32 did not trigger at the retail marker.");
                        update(499);
                        if (render.postFightCinematic)
                            throw std::runtime_error("Script 32 skipped its entrance fade.");
                        update(1);
                        const auto& scene = route.script32Intro;
                        if (!render.postFightCinematic || render.activeMissionCinematic != &scene ||
                            scene.dialogue.size() != 8 || scene.cameras.size() != 7 ||
                            scene.motions.size() != 2 || scene.audio.size() != 3 ||
                            !render.missionCaptionBases.count(&scene))
                            throw std::runtime_error("Script 32 did not stage its retail cinematic.");
                        for (int step = 0; step < 180 && render.postFightCinematic; ++step) update(250, true);
                        // Child script 9's MissionOver: ScriptManager::missionOver 0x33e889 -> Mission::end
                        // 0x336961 returns at once for currentMissionId < 0 (0x336976..0x33697c): no
                        // addCash, no recordMissionCash (stats 8 / 9), no recordMissionEnded (stat 49).
                        // Script 32's chapter end (command 55) and UnlockScript(33) (command 56) still run.
                        if (render.postFightCinematic || render.achievements->stat(24) != chapters + 1 ||
                            render.achievements->stat(49) != missions || render.achievements->stat(8) != missionCash ||
                            playback.playerCash != cash || render.reward.active ||
                            render.missionRewardIndex != rewardIndex || render.mission.getState() != 0 ||
                            !playback.openingMissionsPaid[10] || !render.nextMissionMarker)
                            throw std::runtime_error("Script 32 did not end the chapter and unlock Script 33 with the idle "
                                                     "Mission of the post-Script-20 save.");
                        std::cout << "Verified Script 32's cinematic, idle-Mission MissionOver (no payout), chapter end, "
                                     "and Script 33 unlock.\n" << std::flush;
                    }
                    if (postScript20) {
                        const auto& render = *cityRender;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        if (!render.nextMissionMarker || render.checkpointMeshes[30].empty() ||
                            route.script33Checkpoint->name != "CheckpointMission_C3M1")
                            throw std::runtime_error("Script 33 did not expose its retail checkpoint.");
                    }
                    if (postScript32 && !postScript33) {
                        auto& render = *cityRender;
                        auto& playback = render.playback;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        placeSmokePlayer(render, route.script33Checkpoint->position);
                        update(0);
                        if (render.nextMissionMarker || render.pendingHummerCinematic != &route.script33Intro)
                            throw std::runtime_error("Script 33 did not start at its retail mission marker.");
                        update(499);
                        if (missionTitleActive(render)) throw std::runtime_error("Script 33 skipped its entrance fade.");
                        update(1);
                        if (render.missionTitleIndex != 11 || !missionTitleActive(render) ||
                            route.script33Title->id != 17 || cityMissionTitleText(render, 11).empty())
                            throw std::runtime_error("Script 33 did not prepare its retail title.");
                        update(4000);
                        const auto& scene = route.script33Intro;
                        if (!render.postFightCinematic || render.activeMissionCinematic != &scene ||
                            scene.dialogue.size() != 9 || scene.cameras.size() != 11 ||
                            scene.motions.size() != 2 || scene.audio.size() != 3 || !playback.vehicle)
                            throw std::runtime_error("Script 33 did not stage its retail opening.");
                        for (int step = 0; step < 180 && render.postFightCinematic; ++step) update(250, true);
                        update(0);
                        if (!render.missionCarDriveScript || render.missionCarDriveMarker ||
                            render.missionCarDriveObjectiveActive || render.opening.payphone->postFight.nextCheckpoint->script33EntryObjective.empty())
                            throw std::runtime_error("Script 33 did not activate the Lincoln objective.");
                        auto& car = *playback.vehicle;
                        placeSmokePlayer(render, car.position);
                        touch->message(window, WM_KEYDOWN, 'E', 0);
                        update(0);
                        touch->message(window, WM_KEYUP, 'E', 0);
                        // OG-174: WaitStolen / WaitCheckpointCar see the player in the car once
                        // PlayerTest::startDriving seats them, at the end of the native entry animation.
                        for (int step = 0; step < 400 && !(render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag); ++step) update(16);
                        if (!car.occupied || !render.missionCarDriveMarker || !render.missionCarDriveObjectiveActive ||
                            render.checkpointMeshes[31].empty() || render.opening.payphone->postFight.nextCheckpoint->script33DriveObjective.empty() ||
                            route.script33DriveCheckpoint->name != "CheckpointDrive_C3M01_START")
                            throw std::runtime_error("Script 33 did not activate its first drive checkpoint.");
                        for (int step = 0; step < 360 && car.doorAction; ++step) update(16);
                        if (car.doorAction) throw std::runtime_error("Script 33 Lincoln entry did not finish.");
                        car.position = route.script33DriveCheckpoint->position;
                        update(0);
                        if (render.missionCarDriveScript || render.missionCarDriveMarker ||
                            render.pendingHummerCinematic != &route.script33RaceIntro)
                            throw std::runtime_error("Script 33 did not queue the race introduction.");
                        update(499);
                        if (!car.occupied || render.postFightCinematic)
                            throw std::runtime_error("Script 33 skipped its 500 ms race-introduction fade.");
                        update(1);
                        const auto& race = route.script33RaceIntro;
                        if (!render.postFightCinematic || render.activeMissionCinematic != &race || !car.occupied)
                            throw std::runtime_error("Script 33 did not start the race cutscene after its fade.");
                        if (race.cameras.size() != 3 || race.fades.size() != 4 || !race.followCameraMs ||
                            route.script33Rival != "aPimpCar_00" || route.script33RivalSpeedKmh != 100 ||
                            route.script33RaceCourse.size() < 2 || route.script33RivalPath.size() < 2)
                            throw std::runtime_error("Script 33 did not stage its race introduction and course.");
                        for (int step = 0; step < 60 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !playback.script33Race || !car.occupied)
                            throw std::runtime_error("Script 33 did not leave the race introduction with the player seated.");
                        if (render.checkpointMeshes[32].empty() || render.raceRivalVertices.empty())
                            throw std::runtime_error("Script 33 did not bind the rival and the retail race marker.");
                        auto& activeRace = *playback.script33Race;
                        const auto rivalBefore = activeRace.rival.position;
                        update(250);
                        if (activeRace.rival.position == rivalBefore || activeRace.finished)
                            throw std::runtime_error("Script 33's rival did not follow the race route.");
                        auto loss = activeRace;
                        for (int step = 0; step < 1000 && !loss.finished; ++step)
                            loss.update(route, render.terrain, &car, 1000);
                        if (!loss.finished || loss.rank == 1 || loss.rivalWaypoint != route.script33RivalPath.size())
                            throw std::runtime_error("Script 33 awarded a win after the rival finished first.");
                        const auto cashBeforeWin = playback.playerCash;
                        for (const auto& waypoint : route.script33RaceCourse) {
                            car.position = waypoint;
                            update(0);
                        }
                        update(0);
                        if (!activeRace.finished || activeRace.rank != 1 || playback.missionFailure ||
                            render.pendingHummerCinematic != &route.script33Closing || playback.playerCash != cashBeforeWin)
                            throw std::runtime_error("Script 33 did not queue the closing after a first-place finish.");
                        // OG-178: StopObject(Player) stops the Lincoln; the closing's MoveTo(Marker_Pedro_C3M1_03,
                        // Player) after its FadeOut teleports the player out.
                        if (playback.scriptedVehicleExit || !car.occupied || car.speed != 0)
                            throw std::runtime_error("Script 33 did not stop the Lincoln with the player seated.");
                        const auto missionsBeforeClosing = render.achievements->stat(49);
                        for (int step = 0; step < 360 && !render.postFightCinematic; ++step) update(16);
                        const auto& closing = route.script33Closing;
                        if (!render.postFightCinematic || render.activeMissionCinematic != &closing ||
                            closing.dialogue.size() != 1 || closing.cameras.size() != 1 ||
                            !render.missionCaptionBases.count(&closing))
                            throw std::runtime_error("Script 33 did not stage the retail closing dialogue.");
                        // 33:105 Wait 400 and 106 FadeOut 500 precede the MoveTo (108): the player is seated
                        // until the scene reaches it, and on foot from that frame.
                        const auto closingTeleport = std::find_if(closing.placements.begin(), closing.placements.end(),
                            [](const auto& cue) { return cue.playerTeleport; });
                        if (closingTeleport == closing.placements.end() || closingTeleport->timeMs == 0 || !car.occupied)
                            throw std::runtime_error("Script 33 closing did not start seated before its MoveTo(Player).");
                        for (int step = 0; step < 400 && render.postFightCinematic &&
                             render.postFightCinematic->elapsedMs() < closingTeleport->timeMs; ++step)
                            update(16);
                        if (car.occupied || (render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag))
                            throw std::runtime_error("Script 33 closing did not teleport the player out at its MoveTo(Player).");
                        for (int step = 0; step < 120 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || playback.script33Race || !playback.openingMissionsPaid[11] ||
                            (render.scriptPlayerCar.flags240 & RetailPlayer::inVehicleFlag) ||
                            render.missionRewardIndex != 11 || playback.playerCash != cashBeforeWin + route.script33Title->cashReward ||
                            render.achievements->stat(49) != missionsBeforeClosing + 1)
                            throw std::runtime_error("Script 33 did not pay the retail race reward.");
                        update(0);
                        if (playback.playerCash != cashBeforeWin + route.script33Title->cashReward ||
                            render.achievements->stat(49) != missionsBeforeClosing + 1)
                            throw std::runtime_error("Script 33 repeated its MissionOver.");
                        std::cout << "Verified Script 33's race outcomes, closing, payout, and parallel unlocks.\n" << std::flush;
                    }
                    if (postScript32) {
                        const auto& render = *cityRender;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        if (!render.nextMissionMarker || !render.script33UnlockedFirstSurfaces[0] ||
                            !render.script33UnlockedFirstSurfaces[1] ||
                            route.script33UnlockedCheckpoints[0]->name != "CheckpointMission_C3M2" ||
                            route.script33UnlockedCheckpoints[1]->name != "CheckpointRaceStart_C3M9")
                            throw std::runtime_error("Script 33 did not expose both unlocked mission markers.");
                    }
                    if (postScript33 && !postScript36) {
                        auto& render = *cityRender;
                        auto& playback = render.playback;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        placeSmokePlayer(render, route.script33UnlockedCheckpoints[1]->position);
                        update(0);
                        if (!render.nextMissionMarker || render.pendingHummerCinematic)
                            throw std::runtime_error("The parallel race marker triggered Script 36.");
                        placeSmokePlayer(render, route.script33UnlockedCheckpoints[0]->position);
                        update(0);
                        if (render.nextMissionMarker || render.pendingHummerCinematic != &route.script36Intro)
                            throw std::runtime_error("Script 36 did not trigger at CheckpointMission_C3M2.");
                        update(499);
                        if (missionTitleActive(render)) throw std::runtime_error("Script 36 skipped its entrance fade.");
                        update(1);
                        if (render.missionTitleIndex != 12 || !missionTitleActive(render) ||
                            route.script36Title->id != 20 || cityMissionTitleText(render, 12).empty())
                            throw std::runtime_error("Script 36 did not present its retail title.");
                        update(4000);
                        const auto& intro = route.script36Intro;
                        if (!render.postFightCinematic || render.activeMissionCinematic != &intro ||
                            intro.dialogue.size() != 7 || intro.cameras.size() != 6 || intro.motions.size() != 2 ||
                            !render.missionCaptionBases.count(&intro))
                            throw std::runtime_error("Script 36 did not stage its retail opening.");
                        for (int step = 0; step < 180 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.script36Travel || !render.nextMissionMarker ||
                            render.opening.payphone->postFight.nextCheckpoint->script36TravelObjective.empty() || render.checkpointMeshes[35].empty() ||
                            route.script36TravelCheckpoint->name != "Checkpoint_C3M2_01")
                            throw std::runtime_error("Script 36 did not show its first travel objective.");
                        placeSmokePlayer(render, route.script36TravelCheckpoint->position);
                        update(0);
                        if (render.script36Travel || render.nextMissionMarker ||
                            render.pendingHummerCinematic != &route.script36Arrival)
                            throw std::runtime_error("Script 36 did not queue its arrival scene at the travel checkpoint.");
                        update(route.script36ArrivalFadeMs);
                        const auto& arrival = route.script36Arrival;
                        if (!render.postFightCinematic || render.activeMissionCinematic != &arrival ||
                            arrival.dialogue.size() != 4 || arrival.cameras.size() != 7 || arrival.motions.size() != 5 ||
                            !render.missionCaptionBases.count(&arrival))
                            throw std::runtime_error("Script 36 did not stage its retail arrival.");
                        for (int step = 0; step < 180 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.taggedFightScript ||
                            render.opening.payphone->postFight.nextCheckpoint->script36FightObjective.empty() || playback.locoOpponents.size() != 3)
                            throw std::runtime_error("Script 36 did not stage the first fight.");
                        auto& juan = playback.locoOpponents.at("Juan_00");
                        auto& first = playback.locoOpponents.at("Loco_01");
                        auto& second = playback.locoOpponents.at("Loco_02");
                        // OG-297: the fight program took its first steps in the arrival scene's last frame.
                        if (playback.missionConditions.wouldFail(false, playback.player->position,
                                [](std::string_view actor) -> std::optional<RetailMissionTargetState> {
                                    return RetailMissionTargetState{{}, actor == "Juan_00"};
                                }) != -1)
                            throw std::runtime_error("Script 36 did not register Juan's protection.");
                        update(1000);
                        update(1000);
                        if (first.taggedForKill || first.scriptedMelee || juan.scriptedMelee)
                            throw std::runtime_error("Script 36 activated the fight before the retail delay.");
                        update(1);
                        if (!first.taggedForKill || !second.taggedForKill || !first.scriptedMelee ||
                            !second.scriptedMelee || !juan.scriptedMelee || juan.taggedForKill)
                            throw std::runtime_error("Script 36 did not activate its unarmed teams and kill targets.");
                        auto isolatedFight = playback;
                        auto& testJuan = isolatedFight.locoOpponents.at("Juan_00");
                        isolatedFight.locoOpponents.at("Loco_01").pose.position = testJuan.pose.position;
                        isolatedFight.player->position[0] += 20000;
                        const auto juanHealth = testJuan.health;
                        for (int step = 0; step < 40 && testJuan.health == juanHealth; ++step)
                            isolatedFight.updateLocoFight(render.opening, render.terrain, 50);
                        if (testJuan.health == juanHealth)
                            throw std::runtime_error("Script 36's enemies could not strike Juan.");
                        first.health = 0;
                        update(0);
                        if (!render.taggedFightScript || !second.taggedForKill)
                            throw std::runtime_error("Script 36 did not wait for both attackers.");
                        second.health = 0;
                        // OG-261: the frame that sees the kill runs WaitTagged (91) and Wait(1000)'s first
                        // call, which only loads the counter (Wait 0x33ad06; SCRIPT_VM.md, Wait 57).
                        update(0);
                        update(1000);
                        if (!render.taggedFightScript)
                            throw std::runtime_error("Script 36 skipped its 1000 ms post-fight wait.");
                        update(1);
                        if (render.taggedFightScript || playback.missionFailure || juan.scriptedMelee)
                            throw std::runtime_error("Script 36 did not release the fight wait.");
                        if (render.pendingHummerCinematic != &route.script36Debrief)
                            throw std::runtime_error("Script 36 did not queue Juan's debrief.");
                        const auto playerStart = playback.player->position;
                        const auto juanStart = juan.pose.position;
                        update(0);
                        if (!render.postFightCinematic || !render.script36Debrief ||
                            render.activeMissionCinematic != &*render.script36Debrief ||
                            render.script36Debrief->dialogue.size() != 4 ||
                            render.script36Debrief->motions.size() != 4 ||
                            render.script36Debrief->motions[0].travel.from != playerStart ||
                            render.script36Debrief->motions[0].travel.to != juanStart)
                            throw std::runtime_error("Script 36 did not stage the debrief from the live poses.");
                        for (int step = 0; step < 120 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !render.script36PickupScript || !playback.vehicle ||
                            render.opening.payphone->postFight.nextCheckpoint->script36PickupObjective.empty() ||
                            render.opening.actors.at(*render.opening.vehicleActor).name != "aPickup_00")
                            throw std::runtime_error("Script 36 did not activate the retail pickup objective.");
                        // OG-261: script 36 178-184: Wait(1000), MoveTo Juan, objective, Wait(3000),
                        // WaitKilled(aPickup_00), StopObject(Player), Wait(1000). Each Wait's first call only
                        // loads its counter and it ends once the counter drops below zero (Wait 0x33ad06;
                        // SCRIPT_VM.md, Wait 57). The program took its first step in the debrief's last frame (OG-297).
                        update(1000);
                        update(1);
                        update(3000);
                        update(1);
                        update(1000);
                        update(1000);
                        update(1000);
                        update(1000);
                        if (!render.script36PickupScript || playback.vehicle->health <= 0)
                            throw std::runtime_error("Script 36 skipped the pickup destruction wait.");
                        // OG-306: WaitKilled's showHighlight(aPickup_00, 0) / displayOnMinimap(true, true): +44 is
                        // s_highlightsIcons[0] of ./Highlights.array, +20 held, +4 bit 0x20 and the MiniMap entry.
                        const auto& highlightTables = render.levelObjectHighlights->tables;
                        const auto pickupMarked = [&] {
                            const auto& marks = render.missionCarMarks;
                            return render.missionCarMarksVehicle == "aPickup_00" && marks.highlight &&
                                (marks.flags & 0x20u) && marks.tracked && !highlightTables.icons.empty() &&
                                marks.icon == highlightTables.icons[0];
                        };
                        if (!highlightTables.loaded || !pickupMarked())
                            throw std::runtime_error("Script 36's WaitKilled did not mark the pickup.");
                        const auto remainingJuanHealth = juan.health;
                        playback.vehicle->health = 0;
                        // OG-294: WaitKilled (87) 0x33a526 on a vehicle also needs Vehicle +901. The dead
                        // pickup's Vehicle::Update timer explodes it after 5000 ms (deathTimer > 4999); the
                        // explosion timeline (anim_car_explode clip 0 car_explode 0..1299) then runs
                        // postExplosion 0x30a2ad in the first frame more than 1299 ms later, after the
                        // script's turn in that frame. Then StopObject(Player) and Wait(1000).
                        const auto pickupStage = [&] { return cityMissionCarExplosion(render); };
                        update(0);
                        for (int second = 0; second < 4; ++second) update(1000);
                        if (!render.script36PickupScript || playback.vehicle->exploded || !pickupStage() ||
                            pickupStage()->stage.state().exploding)
                            throw std::runtime_error("Script 36's dead pickup exploded before Vehicle::Update's 5000 ms.");
                        update(1000);
                        if (!render.script36PickupScript || !playback.vehicle->exploded ||
                            !pickupStage()->stage.state().exploding || pickupStage()->stage.state().explosionFinished)
                            throw std::runtime_error("Script 36's pickup did not start its explosion at 5000 ms.");
                        update(1000);
                        update(299);
                        if (!render.script36PickupScript || pickupStage()->stage.state().explosionFinished)
                            throw std::runtime_error("Script 36's pickup finished its explosion before the timeline end.");
                        update(1);
                        if (!render.script36PickupScript || !pickupStage()->stage.state().explosionFinished ||
                            pickupStage()->stage.state().exploding || !pickupStage()->wheelsHidden)
                            throw std::runtime_error("Script 36's pickup explosion did not run postExplosion.");
                        update(0);
                        update(1000);
                        if (!render.script36PickupScript || render.postFightCinematic)
                            throw std::runtime_error("Script 36 skipped the wait after destroying the pickup.");
                        update(1);
                        if (render.script36PickupScript || render.pendingHummerCinematic != &route.script36Reinforcements)
                            throw std::runtime_error("Script 36 did not queue the reinforcements.");
                        // OG-306: WaitKilled's release, showHighlight(-1) / displayOnMinimap(false, true); +44 stays.
                        if (render.missionCarMarks.highlight || (render.missionCarMarks.flags & 0x20u) ||
                            render.missionCarMarks.tracked || render.missionCarMarks.icon != highlightTables.icons[0])
                            throw std::runtime_error("Script 36's WaitKilled release did not unmark the pickup.");
                        update(0);
                        const auto& scene = route.script36Reinforcements;
                        if (!render.postFightCinematic || render.activeMissionCinematic != &scene ||
                            scene.dialogue.size() != 2 || scene.cameras.size() != 2 || scene.motions.size() != 1)
                            throw std::runtime_error("Script 36 did not stage the retail reinforcement scene.");
                        for (int step = 0; step < 100 && render.postFightCinematic; ++step) update(250, true);
                        if (!render.taggedFightScript || !render.script36SecondFight ||
                            render.opening.payphone->postFight.nextCheckpoint->script36SecondFightObjective.empty() || juan.health != remainingJuanHealth ||
                            playback.locoOpponents.size() != 4)
                            throw std::runtime_error("Script 36 did not preserve Juan while staging the second fight.");
                        update(0);
                        update(1000);
                        update(1000);
                        auto& leader = playback.locoOpponents.at("YakuzaA_00");
                        if (leader.taggedForKill)
                            throw std::runtime_error("Script 36 activated reinforcements before the retail delay.");
                        update(1);
                        if (!leader.taggedForKill || leader.scriptedMelee || !first.scriptedMelee || !second.scriptedMelee)
                            throw std::runtime_error("Script 36 did not equip and tag the second wave.");
                        auto secondFight = playback;
                        auto& targetJuan = secondFight.locoOpponents.at("Juan_00");
                        secondFight.locoOpponents.at("YakuzaA_00").pose.position = targetJuan.pose.position;
                        secondFight.player->position[0] += 20000;
                        secondFight.updateLocoFight(render.opening, render.terrain, 0);
                        if (targetJuan.health >= remainingJuanHealth)
                            throw std::runtime_error("Script 36's shotgun attacker did not damage Juan.");
                        first.health = second.health = 0;
                        update(0);
                        if (!render.taggedFightScript || !leader.taggedForKill)
                            throw std::runtime_error("Script 36 did not wait for the surviving leader.");
                        const auto cashBeforeClosing = playback.playerCash;
                        const auto missionsBeforeClosing = render.achievements->stat(49);
                        leader.health = 0;
                        // OG-294: script 36 219-220, the wait for the tagged kills (91) then Wait(1000): the
                        // kill frame loads the Wait's counter, which ends 1000 ms + 1 ms later (Wait 0x33ad06),
                        // as the first fight's closing (OG-261).
                        update(0);
                        update(1000);
                        if (!render.taggedFightScript)
                            throw std::runtime_error("Script 36 skipped the second post-fight wait.");
                        update(1);
                        if (render.taggedFightScript || playback.missionFailure ||
                            render.pendingHummerCinematic != &route.script36Closing ||
                            playback.playerCash != cashBeforeClosing)
                            throw std::runtime_error("Script 36 did not queue its closing after the fight.");
                        update(499);
                        if (render.postFightCinematic)
                            throw std::runtime_error("Script 36 skipped the closing fade.");
                        update(1);
                        const auto& closing = route.script36Closing;
                        if (!render.postFightCinematic || render.activeMissionCinematic != &closing ||
                            closing.dialogue.size() != 1 || closing.cameras.size() != 1 || closing.motions.size() != 2)
                            throw std::runtime_error("Script 36 did not stage the authored closing.");
                        for (int step = 0; step < 100 && render.postFightCinematic; ++step) update(250, true);
                        if (render.postFightCinematic || !playback.openingMissionsPaid[12] ||
                            playback.playerCash != cashBeforeClosing + route.script36Title->cashReward ||
                            !render.nextMissionMarker || !render.missionRewardCash[12].descriptor ||
                            render.achievements->stat(49) != missionsBeforeClosing + 1 ||
                            !playback.locoOpponents.empty() || playback.vehicle)
                            throw std::runtime_error("Script 36 did not pay and release the next mission markers.");
                        const auto finalPlayer = std::find_if(closing.placements.rbegin(), closing.placements.rend(),
                            [](const auto& cue) { return cue.visible && cue.actor == "Player"; });
                        if (finalPlayer == closing.placements.rend() ||
                            playback.player->position[0] != finalPlayer->position[0] ||
                            playback.player->position[1] != finalPlayer->position[1])
                            throw std::runtime_error("Script 36 retained a walk after the script repositioned the player.");
                        std::cout << "Verified Script 36's pickup handoff, both fights, and closing payout.\n" << std::flush;
                    }
                    if (postScript33) {
                        const auto& render = *cityRender;
                        const auto& route = *render.opening.payphone->postFight.nextCheckpoint;
                        if (!render.nextMissionMarker || !render.script37FirstSurface ||
                            !render.script33UnlockedFirstSurfaces[1] ||
                            route.script37Checkpoint->name != "CheckpointMission_C3M3")
                            throw std::runtime_error("Script 36 did not expose the Script 37 and 43 markers.");
                    }
                    std::cout << "Activated Continue from the main menu and restored the saved objective through Vulkan.\n"
                              << std::flush;
                    return;
                }
                // OG-150 / OG-398: the original main menu through RenderFX touches (MenuManager::setup's input
                // behaviour 4 hit-tests the root movie; the MenuFX states' "dummy" context gives the keys no
                // focus), with the menu advancing so the button animations and the deferred RenderFX click events
                // run. Menus::MainMenu::Notify's button 2 pushes
                // OptionVolumes; Widgets::IGMenu's btnMenu2 switches to OptionLanguage; each widget change saves
                // Gangstar2.preferences (the smoke's fresh save directory) through the application's Preferences.
                const auto menuBeforeNavigation = menu->draw(splash->background);
                touchMenu("btnMain2");
                if (menu->draw(splash->background).bgra == menuBeforeNavigation.bgra || !menu->centreOf("btnMute") ||
                    !menu->centreOf("btnMenu2"))
                    throw std::runtime_error("Menu navigation did not present OptionVolumes.");
                const auto effectsBefore = menu->soundManager().effectsVolume();
                const auto volumeBefore = menu->draw(splash->background);
                touchMenu("btnMute"); // Widgets::Volumes::OnEvent type 6: setSfxVolume(0), then the save tail
                if (menu->soundManager().effectsVolume() != 0.f || effectsBefore == 0.f ||
                    menu->draw(splash->background).bgra == volumeBefore.bgra)
                    throw std::runtime_error("Menu navigation did not mute the effects volume.");
                if (!std::unique_ptr<IFileStream>(assets->openSavedFile(retailPreferencesFilename)))
                    throw std::runtime_error("The volume change did not save Gangstar2.preferences.");
                menu->soundManager().setSfxVolume(effectsBefore);
                touchMenu("btnMenu2");
                if (!menu->centreOf("btnOk")) throw std::runtime_error("Menu navigation did not present OptionLanguage.");
                const auto packBefore = application->strings().currentPack();
                const auto languageBefore = menu->draw(splash->background);
                touchMenu("btnRight");
                touchMenu("btnOk"); // Widgets::Language::OnEvent: loadPack / switchPack, updateLocalization, the save
                if (application->strings().currentPack() == packBefore ||
                    menu->draw(splash->background).bgra == languageBefore.bgra)
                    throw std::runtime_error("Menu navigation did not switch the language.");
                touchMenu("btnLeft");
                touchMenu("btnOk");
                if (application->strings().currentPack() != packBefore)
                    throw std::runtime_error("Menu navigation did not switch the language back.");
                menu->navigate({0, false, true}); // ProcessKeyEvent type 1: the btnBack touch
                menuFrames(30);
                if (!menu->centreOf("btnMain1")) throw std::runtime_error("The back key did not return to MainMenu.");
                touchMenu("btnMain1");
                if (!menu->takeNewGameRequest())
                    throw std::runtime_error("Menu navigation did not activate New Game.");
                // StringManager's colour tags for "\0" and "\1" reach the raster captions.
                const auto marked = rasterCaption({0, 0, {}, retailStringSheetText("White \\0yellow\\1")}, true);
                const auto yellow = [](uint32_t pixel) {
                    return (pixel >> 24) && ((pixel >> 16) & 255) > (pixel & 255) + 30;
                };
                const auto white = [](uint32_t pixel) {
                    return (pixel >> 24) && (pixel & 0xffffff) == 0xffffff;
                };
                if (std::none_of(marked.bgra.begin(), marked.bgra.end(), yellow) ||
                    std::none_of(marked.bgra.begin(), marked.bgra.end(), white))
                    throw std::runtime_error("Retail caption failed to preserve its inline colors.");
                update(0);
                if (!cityRender || !cityRender->startup)
                    throw std::runtime_error("Opening smoke test did not enter New Game.");
                bool barsPresented = false;
                for (unsigned frame = 0; frame < 160 && cityRender->startup; ++frame) {
                    update(250);
                    if (cityRender->startup && cityRender->startup->showsBars() &&
                        cityRender->cinematicBars.descriptor && cityRender->startup->brightness() > 0 &&
                        cityRender->startup->canSkip() && cityRender->cinematicSkip.descriptor) {
                        barsPresented = true;
                        RECT client{};
                        if (!GetClientRect(window, &client))
                            throw std::runtime_error("Could not locate the Skip control for the opening smoke test.");
                        const auto position = MAKELPARAM((480 - skipArtworkWidth / 2) * client.right / 480,
                                                         (skipHeight / 2) * client.bottom / 320);
                        SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, position);
                        SendMessageW(window, WM_LBUTTONUP, 0, position);
                        update(0);
                        break;
                    }
                }
                checkOpeningStaticFrame(*cityRender);
                if (cityRender->startup || !barsPresented)
                    throw std::runtime_error("Opening smoke test did not present the bars and reach the script handoff via Skip.");
                std::cout << "Presented the opening cinematic bars and reached the script handoff via Skip.\n" << std::flush;
                std::cout << "Opening cinematic frame timing: " << cityFrameTimingSummary(*cityRender) << ".\n";
                // OG-147: the title card is Mission states 1-3 (Mission::start(id, -1): 500 ms fade
                // to black, 3000 ms intro, 1000 ms fade back in).
                update(500);
                if (cityRender->mission.getState() != 2 || !cityRender->missionDraw.introFrame ||
                    cityMissionTitleText(*cityRender, 0).empty())
                    throw std::runtime_error("Opening smoke test did not present the mission title.");
                std::cout << "Presented the retail mission title through Vulkan.\n" << std::flush;
                unsigned introFrames = 0;
                int titleGlyphs = 0;   // OG-146: message172's slot-11 title through MenuManager
                for (; introFrames < 16 && missionTitleActive(*cityRender); ++introFrames) {
                    update(250);
                    if (cityRender->menu && cityRender->menu->textVisible(11))
                        titleGlyphs = std::max(titleGlyphs, cityRender->menu->textGlyphs(11));
                }
                if (cityRender->mission.getState() != 3 || introFrames != 12)
                    throw std::runtime_error("Opening smoke test did not reach the mission reveal.");
                if (titleGlyphs <= 0)
                    throw std::runtime_error("Opening smoke test did not lay out the slot-11 mission title.");
                std::cout << "Laid out the slot-11 mission title through MenuManager::setText: " << titleGlyphs
                          << " glyphs.\n" << std::flush;
                update(500);
                const auto fadeMs = cityRender->scriptMissionText.unknown8;
                if (cityRender->mission.getState() != 3 || fadeMs <= 0 || fadeMs > 500 ||
                    !cityRender->missionDraw.rectangleAlpha ||
                    cityOpeningBrightness(cityRender->opening, cityRender->playback.elapsedMs) <= 0)
                    throw std::runtime_error("Opening smoke test did not present the mission reveal.");
                std::cout << "Presented the retail mission reveal through Vulkan.\n" << std::flush;
                for (unsigned frame = 0; frame < 40 && !cityRender->playback.activeDialogue; ++frame)
                    update(250);
                const auto firstLine = cityRender->playback.activeDialogue;
                if (firstLine != 0 || cityRender->playback.player ||
                    !cityRender->portraits.at(cityRender->opening.dialogue.front().portrait).descriptor)
                    throw std::runtime_error("Opening smoke test did not present the first dialogue portrait.");
                std::cout << "Presented the first retail dialogue portrait through Vulkan.\n" << std::flush;
                if (!cityRender->menu || !cityRender->menu->textVisible(2) || cityRender->menu->textGlyphs(2) <= 0 ||
                    !cityRender->menu->dialogArrowVisible())
                    throw std::runtime_error("Opening smoke test did not lay out the first dialogue line in slot 2.");
                std::cout << "Laid out the first dialogue line through MenuManager::setText slot 2: "
                          << cityRender->menu->textGlyphs(2) << " glyphs, with the dialogArrow widget.\n" << std::flush;

                // Render a fixture in place without advancing the mission or sending movement input.
                auto& render = *cityRender;
                const auto& opening = render.opening;
                if (!opening.checkpoint || !opening.vehicleActor)
                    throw std::runtime_error("Opening smoke test did not load the vehicle objective.");
                auto& playback = render.playback;
                const auto& car = opening.actors.at(*opening.vehicleActor);
                stepCityMission(render, 1000, false); // Mission state 3 -> 4: the fade-in ends
                if (render.mission.getState() != 4)
                    throw std::runtime_error("Opening smoke test did not enter Mission state 4.");
                playback.activeDialogue.reset();
                playback.elapsedMs = opening.durationMs;
                playback.vehicle = CityVehiclePose{car.position, car.rotationDegrees[2]};
                updateCityVehicleSuspension(car, *playback.vehicle, render.wheels, render.terrain, 16);
                if (playback.vehicle->suspension.size() != 4)
                    throw std::runtime_error("Opening smoke test did not update all four wheel suspensions.");
                const auto cameraYaw = car.rotationDegrees[2];
                playback.player = CityPlayerPose{car.position, cameraYaw};
                // OG-148: the fixture places the player in place of a script; the opening
                // timeline's CamDefault has passed, so FollowCamera::init places the camera.
                placeCityFollowCamera(render);
                const auto activation = opening.checkpoint->nextTutorial.startMs;
                if (presentCity(render, info.imageExtent))
                    throw std::runtime_error("Vehicle objective was drawn before activation.");
                playback.timeAfterCheckpointMs = activation;
                if (!presentCity(render, info.imageExtent))
                    throw std::runtime_error("Vulkan did not draw the active vehicle objective.");
                playback.enteredVehicle = true;
                if (presentCity(render, info.imageExtent))
                    throw std::runtime_error("Vehicle objective was drawn after entry.");
                std::cout << "Presented the active vehicle objective through Vulkan and checked both hidden states.\n"
                          << std::flush;

                size_t lightDraws = 0;
                presentCity(render, info.imageExtent, &lightDraws);
                if (lightDraws != 0) throw std::runtime_error("Vehicle lights were drawn in the reset state.");
                for (const float speed : {100.f, -100.f}) {
                    playback.vehicle->speed = speed;
                    playback.vehicle->updateLights(true);
                    playback.vehicle->speed = 0;
                    playback.vehicle->updateLights(true, 100);
                    presentCity(render, info.imageExtent, &lightDraws);
                    if (lightDraws != 2) throw std::runtime_error("Vulkan did not draw the selected light pair.");
                }
                playback.vehicle->speed = 0;
                std::cout << "Submitted the retail forward-braking and reverse light pairs through Vulkan.\n" << std::flush;
                playback.vehicle->frontDeformation = 0.6f;
                playback.vehicle->rearDeformation = 0.4f;
                playback.vehicle->exploded = true;
                const auto& explosion = render.vehicleEffects.back();
                for (unsigned frame = 0; frame < 20 && explosion.particles.empty(); ++frame)
                    updateVehicleEffects(render, 16);
                if (!render.materialPipelines[static_cast<size_t>(explosion.surface.materialMode)][0] ||
                    explosion.particles.empty())
                    throw std::runtime_error("Could not render the retail additive explosion fixture.");
                // OG-238: s_explosion carries Explosion::loadExplosion's flag 16; the smoke and fire pool scenes do not.
                if (!retailMaterialFogEnabled(explosion.scene.materials.begin()->second.state) ||
                    std::any_of(render.vehicleEffects.begin(), render.vehicleEffects.end() - 1, [](const CityVehicleEffect& effect) {
                        return !effect.scene.materials.empty() && retailMaterialFogEnabled(effect.scene.materials.begin()->second.state);
                    }))
                    throw std::runtime_error("The vehicle effect fog flags differ from Explosion::loadExplosion / findOrCreatePool.");
                presentCity(render, info.imageExtent, &lightDraws);
                if (lightDraws != 0) throw std::runtime_error("Vehicle lights were drawn on the wreck.");
                std::cout << "Presented the retail explosion with additive blending.\n" << std::flush;
                // OG-160: the first explosion frame has only newborn (size 0) particles; present the
                // burst again 12 frames later, once applyPSize has grown them, for frame review.
                for (unsigned frame = 0; frame < 12; ++frame) updateVehicleEffects(render, 16);
                if (explosion.particles.empty()) throw std::runtime_error("The retail explosion burst ended early.");
                presentCity(render, info.imageExtent, &lightDraws);
                std::cout << "Presented the retail explosion burst with " << explosion.particles.size()
                          << " grown particles.\n" << std::flush;
                auto& payphone = render.payphoneCinematic.emplace();
                const auto& route = *opening.payphone;
                // OG-176: script 17 leaves the car through the payphone cinematic's MoveTo(Marker_C2M0_CAR_P,
                // Player) after the 500 ms FadeOut (PlayerTest::teleportTo), not through StopObject (99).
                {
                    const auto teleports = std::count_if(route.cinematicPlacements.begin(), route.cinematicPlacements.end(),
                        [](const CityCinematicPlacement& cue) { return cue.playerTeleport; });
                    const auto first = std::find_if(route.cinematicPlacements.begin(), route.cinematicPlacements.end(),
                        [](const CityCinematicPlacement& cue) { return cue.playerTeleport; });
                    if (teleports != 2 || first->timeMs != 500 || first->actor != "Player")
                        throw std::runtime_error("The payphone cinematic lost its retail MoveTo(Player) exit.");
                }
                payphone.advance(route, route.cinematicDialogue.front().startMs, false, {});
                if (payphone.activeDialogue() != 0 ||
                    !render.portraits.at(route.cinematicDialogue.front().portrait).descriptor ||
                    !selectCityCaptions(render).dialogue)
                    throw std::runtime_error("Payphone smoke frame did not load its first dialogue.");
                presentCity(render, info.imageExtent);
                render.payphoneCinematic.reset();
                std::cout << "Submitted the retail payphone camera and portrait through Vulkan.\n" << std::flush;
                render.payphoneGameplayMs = route.cinematicDurationMs;
                if (render.opening.payphone->gameplayObjective.empty())
                    throw std::runtime_error("Payphone gameplay handoff did not load the fight objective.");
                render.payphoneLockScript.emplace(CityScriptProgram{{{108, route.lockCommandPayload}}});
                presentCity(render, info.imageExtent);
                render.payphoneLockScript.reset();
                render.activeMissionCinematic = &route.postFight;
                auto& postFight = render.postFightCinematic.emplace();
                postFight.advance(route.postFight, route.postFight.dialogue.front().startMs, false, {});
                if (postFight.activeDialogue() != 0 ||
                    !selectCityCaptions(render).dialogue)
                    throw std::runtime_error("Post-fight smoke frame did not load its opening dialogue.");
                presentCity(render, info.imageExtent);
                render.postFightCinematic.reset();
                render.activeMissionCinematic = nullptr;
                std::cout << "Submitted the post-fight camera, actors, and dialogue through Vulkan.\n" << std::flush;
                if (!render.menu || render.missionRewardFrames.size() != 6 ||
                    !render.missionRewardCash[0].descriptor)
                    throw std::runtime_error("Mission reward smoke frame did not prepare the retail presentation.");
                {
                    // OG-147: the opening mission's MissionOver (Mission::end, state 5): message172
                    // shows the completion text in slot 9 and CHudManager::reward the cash. The
                    // fixture restores the mission, HUD and player state afterwards.
                    const auto saved = snapshotCityMission(render);
                    completeOpeningMission(render, 0, *opening.missionTitle);
                    const auto* record = render.mission.mission(static_cast<int32_t>(opening.missionTitle->id));
                    if (render.mission.getState() != 5 || !render.reward.active || render.missionRewardIndex != 0 ||
                        !record || render.scriptMissionText.hud.textId != record->completionTextId)
                        throw std::runtime_error("Mission::end did not start the completion message and reward.");
                    updateCityHud(render, 100);
                    presentCity(render, info.imageExtent);
                    for (int step = 0; step < 8; ++step) updateCityHud(render, 250);
                    presentCity(render, info.imageExtent);
                    if (render.menuTexts.id(9) != record->completionTextId || !render.rewardCash.visible ||
                        render.rewardCash.amount != opening.missionTitle->cashReward)
                        throw std::runtime_error("Mission completion did not publish its text and reward cash.");
                    if (!render.menu->textVisible(9) || render.menu->textGlyphs(9) <= 0)
                        throw std::runtime_error("Mission completion text did not reach MenuManager's slot 9.");
                    for (int step = 0; step < 12; ++step) updateCityHud(render, 250);
                    presentCity(render, info.imageExtent);
                    if (render.reward.active || render.menuTexts.id(9) == record->completionTextId)
                        throw std::runtime_error("Mission completion message or reward did not close.");
                    restoreCityMission(render, saved);
                }
                std::cout << "Submitted the opening mission completion message and reward through Vulkan.\n" << std::flush;
                if (!route.postFight.nextCheckpoint || !render.nextMissionFirstSurface ||
                    render.checkpointMeshes[3].empty())
                    throw std::runtime_error("Post-fight smoke frame could not resolve the next mission checkpoint.");
                render.nextMissionMarker = render.payphoneGameplayMs;
                presentCity(render, info.imageExtent);
                render.nextMissionMarker.reset();
                if (cityMissionTitleText(render, 1).empty())
                    throw std::runtime_error("Next mission smoke frame did not load the retail title.");
                {
                    // OG-147: the LC mission's MissionStart, 750 ms in (250 ms into Mission state 2).
                    const auto saved = snapshotCityMission(render);
                    render.missionTitleIndex = 1;
                    beginMissionTitle(render);
                    stepCityMission(render, 750, false);
                    presentCity(render, info.imageExtent);
                    if (render.mission.getState() != 2 || !render.missionDraw.introFrame)
                        throw std::runtime_error("Next mission smoke frame did not draw Mission's intro animation.");
                    render.missionTitleIndex = 0;
                    restoreCityMission(render, saved);
                }
                const auto& nextScene = route.postFight.nextCheckpoint->cinematic;
                render.activeMissionCinematic = &nextScene;
                auto& nextPlayback = render.postFightCinematic.emplace();
                nextPlayback.advance(nextScene, nextScene.dialogue.front().startMs, false, {});
                if (nextPlayback.activeDialogue() != 0 ||
                    !selectCityCaptions(render).dialogue)
                    throw std::runtime_error("Next mission opening dialogue was not prepared.");
                presentCity(render, info.imageExtent);
                render.postFightCinematic.reset();
                render.activeMissionCinematic = nullptr;
                std::cout << "Submitted the LC mission opening cinematic through Vulkan.\n" << std::flush;
                if (render.opening.payphone->postFight.nextCheckpoint->vehicleObjective.empty())
                    throw std::runtime_error("LC mission vehicle objective was not prepared.");
                activateNextMissionVehicle(render);
                const auto& hummer = render.opening.actors.at(*render.opening.vehicleActor);
                if (hummer.name != "aHummer_00" || render.wheels.size() != 4 ||
                    !render.opening.vehicleCharacterClips || !render.opening.vehicleSeated)
                    throw std::runtime_error("LC mission did not activate the Hummer driving data.");
                playback.vehicle = CityVehiclePose{hummer.position, hummer.rotationDegrees[2]};
                presentCity(render, info.imageExtent);
                if (!render.hummerRouteFirstSurface || render.checkpointMeshes[4].empty())
                    throw std::runtime_error("LC mission pier smoke frame is missing its animated marker.");
                render.hummerRouteMarker = render.payphoneGameplayMs;
                playback.nextMissionVehicleAcquired = true;
                presentCity(render, info.imageExtent);
                render.hummerRouteMarker.reset();
                std::cout << "Submitted the retail Hummer pier marker through Vulkan.\n" << std::flush;
                const auto& pier = route.postFight.nextCheckpoint->pierCinematic;
                render.activeMissionCinematic = &pier;
                auto& pierPlayback = render.postFightCinematic.emplace();
                pierPlayback.advance(pier, pier.dialogue.front().startMs, false, {});
                if (pierPlayback.activeDialogue() != 0 ||
                    !selectCityCaptions(render).dialogue)
                    throw std::runtime_error("Pier cinematic smoke frame did not load its opening dialogue.");
                presentCity(render, info.imageExtent);
                std::cout << "Submitted the retail pier cinematic through Vulkan.\n" << std::flush;
                pierPlayback.advance(pier, 0, true, {});
                const auto& run = pier.motions.front().travel;
                pierPlayback.advance(pier, run.startMs - pierPlayback.elapsedMs() + run.durationMs / 2., false, {});
                presentCity(render, info.imageExtent);
                std::cout << "Submitted Matadore's running pose through Vulkan.\n" << std::flush;
                render.postFightCinematic.reset();
                render.activeMissionCinematic = nullptr;
                if (render.opening.payphone->postFight.nextCheckpoint->weaponShopObjective.empty() || !render.weaponShopDriveFirstSurface ||
                    render.checkpointMeshes[5].empty())
                    throw std::runtime_error("Weapon shop drive smoke frame is missing its objective or marker.");
                render.weaponShopDrive = true;
                render.hummerRouteMarker = render.payphoneGameplayMs;
                presentCity(render, info.imageExtent);
                std::cout << "Submitted the retail weapon shop drive marker through Vulkan.\n" << std::flush;
                render.hummerRouteMarker.reset();
                const auto& shop = route.postFight.nextCheckpoint->weaponShopCinematic;
                render.activeMissionCinematic = &shop;
                auto& shopPlayback = render.postFightCinematic.emplace();
                shopPlayback.advance(shop, shop.dialogue.front().startMs, false, {});
                if (shopPlayback.activeDialogue() != 0 ||
                    !selectCityCaptions(render).dialogue)
                    throw std::runtime_error("Weapon shop cinematic smoke frame did not prepare its dialogue.");
                presentCity(render, info.imageExtent);
                std::cout << "Submitted the retail weapon shop cinematic through Vulkan.\n" << std::flush;
                render.postFightCinematic.reset();
                render.activeMissionCinematic = nullptr;
                if (!render.weaponShopApproachFirstSurface || render.checkpointMeshes[6].empty())
                    throw std::runtime_error("Weapon shop smoke frame did not prepare the approach arrow.");
                render.weaponShopApproach = true;
                render.nextMissionMarker = render.payphoneGameplayMs;
                presentCity(render, info.imageExtent);
                std::cout << "Submitted the retail weapon shop approach arrow through Vulkan.\n" << std::flush;
                if (!render.weaponShopEntranceFirstSurface || !render.weaponShopTutorial.descriptor)
                    throw std::runtime_error("Weapon shop entrance smoke frame did not prepare the marker and tutorial.");
                render.weaponShopUnlocked = true;
                render.weaponShopTutorialVisible = true;
                presentCity(render, info.imageExtent);
                std::cout << "Submitted the retail weapon shop entrance and tutorial through Vulkan.\n" << std::flush;
                if (!render.weaponShopInventory[0].descriptor || !render.weaponShopConfirmation[0].descriptor ||
                    !render.weaponShopInventory[1].descriptor || !render.weaponShopConfirmation[1].descriptor ||
                    !render.weaponShopInsufficientCash.descriptor)
                    throw std::runtime_error("Weapon shop smoke frame did not prepare all shop panels.");
                render.weaponShopTutorialVisible = false;
                render.weaponShopOpen = true;
                if (!render.cashGlyphs[0].descriptor)
                    throw std::runtime_error("Cash HUD smoke frame did not prepare retail glyphs.");
                render.playback.playerCash = 12345;
                presentCity(render, info.imageExtent);
                render.weaponShopConfirmPurchase = true;
                presentCity(render, info.imageExtent);
                render.weaponShopSelection = 1;
                presentCity(render, info.imageExtent);
                render.weaponShopConfirmPurchase = false;
                presentCity(render, info.imageExtent);
                render.weaponShopSelection = 0;
                render.weaponShopPurchaseDenied = true;
                render.playback.playerCash = 50;
                presentCity(render, info.imageExtent);
                if (render.displayedCash != 50)
                    throw std::runtime_error("Cash HUD smoke frame did not pick up a changed balance.");
                render.weaponShopPurchaseDenied = false;
                render.weaponShopOpen = false;
                std::cout << "Submitted the weapon shop inventory through Vulkan.\n" << std::flush;
                if (!render.statusGauges[armorGauge].fillWidth || !render.statusGauges[lifeGauge].fillWidth)
                    throw std::runtime_error("Status gauge smoke frame did not prepare the retail fills.");
                if (render.playback.vehicle) render.playback.vehicle->occupied = false;
                render.playback.playerArmor = 100;
                render.playback.playerHealth = 120;
                presentCity(render, info.imageExtent);
                render.healthBlink.update(render.playback.playerHealth, 500);
                presentCity(render, info.imageExtent);
                render.playback.playerArmor = 0;
                render.playback.playerHealth = CityPlayback::playerMaxHealth;
                std::cout << "Submitted the retail armor and blinking health gauges through Vulkan.\n" << std::flush;
                if (!render.hudSprite || render.hudMessageFrames.size() != 6)
                    throw std::runtime_error("HUD message smoke frame did not prepare the retail Message frames.");
                {
                    // OG-123: open, hold and close message172 through the Message port.
                    const auto saved = render.hudMessage;
                    const auto savedTexts = render.menuTexts;
                    std::vector<RetailHudText> texts;
                    // OG-150: the published setText calls reach MenuManager as updateCityHud's do.
                    const auto publish = [&] {
                        for (const auto& text : texts) render.menuTexts.set(text);
                    };
                    render.hudMessage.setMessage(0x3021, 100, 9);
                    for (int update = 0; update < 6; ++update) render.hudMessage.update(*render.hudSprite, 33, false, texts);
                    publish();
                    presentCity(render, info.imageExtent);
                    while (!render.hudMessage.timedDisplay) render.hudMessage.update(*render.hudSprite, 33, false, texts);
                    publish();
                    presentCity(render, info.imageExtent);
                    if (render.menuTexts.id(9) != 0x3021 || !render.menu || !render.menu->textVisible(9) ||
                        render.menu->textGlyphs(9) <= 0)
                        throw std::runtime_error("HUD message smoke frame did not lay out its slot-9 text through MenuManager.");
                    std::cout << "Laid out the slot-9 HUD message through MenuManager::setText: "
                              << render.menu->textGlyphs(9) << " glyphs.\n" << std::flush;
                    for (int update = 0; update < 6; ++update) render.hudMessage.update(*render.hudSprite, 33, false, texts);
                    publish();
                    presentCity(render, info.imageExtent);
                    // OG-146: after the clear, slot 9 holds no message text. It is hidden, or it
                    // shows the active route objective caption (syncCityMenuTexts).
                    const auto& slot9 = render.menuSlots[1];
                    if (!slot9 || (slot9->byId ? slot9->id != -1 || render.menu->textVisible(9)
                                               : !slot9->text || !render.menu->textVisible(9)))
                        throw std::runtime_error("HUD message smoke frame did not hide its slot-9 text.");
                    std::cout << "Cleared the slot-9 HUD message"
                              << (slot9->byId ? "." : "; slot 9 shows the route objective caption.") << '\n'
                              << std::flush;
                    render.menuTexts = savedTexts;
                    const auto published = std::find_if(texts.begin(), texts.end(),
                                                        [](const auto& text) { return text.id == 0x3021; });
                    if (published == texts.end() || render.hudMessage.animationId != 14 ||
                        std::none_of(published, texts.end(), [](const auto& text) { return text.id == -1; }))
                        throw std::runtime_error("HUD message smoke frame did not publish its slot-9 text.");
                    render.hudMessage = saved;
                }
                std::cout << "Submitted the retail Message box open, hold and close frames through Vulkan.\n" << std::flush;
                if (!render.returnToLcFirstSurface || render.checkpointMeshes[8].empty() ||
                    render.opening.payphone->postFight.nextCheckpoint->returnToHummerObjective.empty() || render.opening.payphone->postFight.nextCheckpoint->returnToLcObjective.empty())
                    throw std::runtime_error("LC return smoke frame did not prepare the objectives and destination.");
                activateReturnToLc(render);
                presentCity(render, info.imageExtent);
                render.hummerRouteMarker = render.payphoneGameplayMs;
                presentCity(render, info.imageExtent);
                render.hummerRouteScript.reset();
                render.hummerRouteMarker.reset();
                const auto& closing = route.postFight.nextCheckpoint->lcClosingCinematic;
                render.returnToLcFadeMs = route.postFight.nextCheckpoint->returnToLcFadeMs / 2.;
                presentCity(render, info.imageExtent);
                render.returnToLcFadeMs.reset();
                render.activeMissionCinematic = &closing;
                auto& lcPlayback = render.postFightCinematic.emplace();
                lcPlayback.advance(closing, closing.dialogue.front().startMs, false, {});
                if (!lcPlayback.activeDialogue() || !render.missionCaptionBases.count(&closing))
                    throw std::runtime_error("LC closing smoke frame did not prepare the first dialogue.");
                presentCity(render, info.imageExtent);
                // OG-147: the LC mission runs (its MissionStart and title card) before its closing
                // scene's MissionOver; the fixture skipped them, so they run here.
                render.missionTitleIndex = 1;
                beginMissionTitle(render);
                stepCityMission(render, 4600, false);
                if (render.mission.getState() != 4)
                    throw std::runtime_error("LC closing smoke test did not run the LC mission to state 4.");
                const auto beforeCash = render.playback.playerCash;
                const auto beforeMissions = render.achievements ? render.achievements->stat(49) : 0;
                bool closingFinished = false;
                for (int step = 0; step < 20 && !closingFinished; ++step)
                    closingFinished = lcPlayback.advance(closing, 1000, true, {});
                if (!closingFinished) throw std::runtime_error("LC closing smoke test did not finish its dialogue.");
                update(0);
                if (render.postFightCinematic || !render.playback.openingMissionsPaid[1] ||
                    render.playback.playerCash != beforeCash + 100 || render.missionRewardIndex != 1 ||
                    !render.missionRewardCash[1].descriptor ||
                    !render.achievements || render.achievements->stat(49) != beforeMissions + 1 ||
                    render.playback.vehicle || !render.nextMissionMarker)
                    throw std::runtime_error("LC closing did not apply the reward, statistics, and Hummer cleanup.");
                update(1000);
                if (render.playback.vehicle)
                    throw std::runtime_error("The Hummer respawned after LC mission completion.");
                std::cout << "Submitted the retail return-to-LC checkpoint, fade, and closing scene through Vulkan.\n"
                          << std::flush;
                for (int frame = 0; frame < 10; ++frame)
                    presentCity(render, info.imageExtent, nullptr, 250);
                const auto ambient = std::find_if(render.spawnPoses.begin(), render.spawnPoses.end(),
                                                  [](const auto& pose) { return pose && pose->objectType == 5; });
                if (ambient == render.spawnPoses.end())
                    throw std::runtime_error("The retail spawn scheduler did not add a pedestrian at the gameplay handoff.");
                const auto& mesh = render.spawnMeshes.at(ambient - render.spawnPoses.begin());
                if (!mesh.surfaceCount || mesh.skins.empty())
                    throw std::runtime_error("The ambient pedestrian has no skinned geometry.");
                const auto first = render.vertices.begin() + mesh.firstVertex;
                const std::vector<CityVertex> beforePose(first, first + mesh.source.size());
                presentCity(render, info.imageExtent, nullptr, 250);
                if (std::equal(beforePose.begin(), beforePose.end(), first,
                        [](const CityVertex& a, const CityVertex& b) { return a.position == b.position; }))
                    throw std::runtime_error("The spawned pedestrian did not submit its next animated pose.");
                const CityCameraPose away{{100000, 100000, 0}, {100000, 100001, 0}};
                const CityBounds awayQuery{away.eye, away.target};
                updateCitySpawns(render, away, awayQuery, *render.playback.player, nullptr, 16);
                if (std::any_of(render.spawnPoses.begin(), render.spawnPoses.end(),
                                [](const auto& pose) { return pose.has_value(); }))
                    throw std::runtime_error("The ambient spawn pool did not release distant entities.");
                std::cout << "Submitted an animated ambient pedestrian through Vulkan.\n" << std::flush;
                render.payphoneGameplayMs.reset();
                std::cout << "Submitted the retail payphone gameplay handoff through Vulkan.\n" << std::flush;
                const auto& placements = route.postFight.placements;
                const auto player = std::find_if(placements.rbegin(), placements.rend(), [](const auto& cue) {
                    return cue.actor == "Player" && cue.visible;
                });
                if (player == placements.rend())
                    throw std::runtime_error("Opening checkpoint smoke test did not find a retail player placement.");
                RetailSavedState checkpoint;
                checkpoint.cash = 250;
                checkpoint.armor[0] = 75;
                checkpoint.position = player->position;
                checkpoint.completedScripts = {{windowsOpeningCheckpointScript, -1}};
                render.weaponShopUnlocked = false;
                render.weaponShopApproach = false;
                render.weaponShopDrive = false;
                render.nextMissionMarker.reset();
                restoreOpeningCheckpoint(render, checkpoint);
                update(16);
                if (render.playback.playerCash != 250 || render.playback.playerArmor != 75 ||
                    !render.playback.openingMissionsPaid[0] || !render.nextMissionMarker)
                    throw std::runtime_error("Opening checkpoint did not restore the next mission marker and player.");
                std::cout << "Restored the opening checkpoint and presented the next objective through Vulkan.\n"
                          << std::flush;
                std::cout << "Mission host callees without a production backend:";
                for (const auto& [callee, calls] : render.missionUnboundCalls) std::cout << " " << callee << " x" << calls << ";";
                std::cout << "\n" << std::flush;
                std::cout << "Opening smoke frame timing: " << cityFrameTimingSummary(render) << ".\n" << std::flush;
            }
        }
        return;
    }

    constexpr UINT_PTR startupTimer = 1;
    auto lastTick = std::chrono::steady_clock::now();
    if (logo && !SetTimer(window, startupTimer, 16, nullptr))
        throw std::runtime_error("Could not start the Win32 startup timer.");
    MSG message{};
    BOOL result;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (message.hwnd == window && message.message == WM_TIMER && message.wParam == startupTimer) {
            const auto now = std::chrono::steady_clock::now();
            const auto elapsed = std::chrono::duration<double, std::milli>(now - lastTick);
            lastTick = now;
            if (update(elapsed.count())) KillTimer(window, startupTimer);
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (result < 0) throw std::runtime_error("Could not read the Win32 message queue.");
    quitApplication();
}
}

void presentImage(HWND window, const Image& image, bool smokeTest)
{
    presentImages(window, nullptr, nullptr, image, smokeTest);
}

void presentStartup(HWND window, const StartupLogo& logo, IntroMovie& movie, const SplashFrames& splash,
                    Win32TouchInput& touch, ResourceFileSystem& assets, bool smokeTest, RetailLanguage language,
                    bool openingSmokeTest, bool retailSession)
{
    presentImages(window, &logo, &movie, splash.show, smokeTest, &splash, &touch, &assets, language, openingSmokeTest,
                  retailSession);
}

bool retailSessionRequested()
{
    char* value = nullptr;
    size_t length = 0;
    if (_dupenv_s(&value, &length, "OPENGANGSTAR_RETAIL_SESSION") != 0 || !value) return false;
    const bool on = std::strcmp(value, "1") == 0;
    std::free(value);
    return on;
}
