#pragma once

// The Vulkan device, its surface and swapchain, and the frame from prepareFrame to the presentation (VULKAN_RECOVERY.md).
#include "bres_material.h"
#include "vulkan_recovery.h"

#include <vulkan/vulkan.h>

#include <chrono>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

void check(VkResult result, const char* operation);

// OG-648: a holder of Vulkan objects that a new swapchain or a new device takes away (recoverVulkan).
struct VulkanOwner {
    virtual void releaseTargets() = 0; // what refers to the swapchain's images
    virtual void buildTargets() = 0;
    virtual void releaseDevice() = 0;  // everything, targets included
    virtual void rebuildDevice() = 0;

protected:
    ~VulkanOwner() = default;
};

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
    VkCommandPool pool = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;
    std::vector<VkImage> images;
    // OG-138 validation: swapchain format and whether its images can be read back.
    VkFormat swapchainFormat = VK_FORMAT_UNDEFINED;
    bool swapchainReadable = false;

    // OG-648 (VULKAN_RECOVERY.md).
    HWND window = nullptr;
    bool renderScene = false;             // the swapchain images are color attachments too
    VkSwapchainCreateInfoKHR info{};      // the swapchain's, oldSwapchain NULL
    VulkanRecovery loss = VulkanRecovery::none; // what the last calls lost, until recoverVulkan has it back
    bool suboptimal = false;              // VK_SUBOPTIMAL_KHR since the swapchain was made
    bool started = false;                 // the first swapchain was made
    bool released = false;                // the owners have no targets (or no device) now, or the images of a retired swapchain
    std::optional<std::chrono::steady_clock::time_point> lostSince;
    std::chrono::steady_clock::time_point nextTry{}; // of a surface or device that is away
    std::chrono::steady_clock::duration waited{};    // for what was lost: no time of the game (the message loop)
    uint64_t frame = 1;                   // the frame a presenting path makes next
    bool imageAcquired = false, frameDrawn = false; // of the last beginFrame / finishFrame
    SwapchainHistory swapchains;
    std::vector<VulkanOwner*> owners;
    VulkanFaults faults;

    template<class Function> Function load(const char* name) const
    {
        const auto address = get(instance, name);
        if (!address) throw std::runtime_error(std::string("Vulkan loader is missing ") + name);
        return reinterpret_cast<Function>(address);
    }

    ~Vulkan();
};

#define VK_CALL(name) vk.load<PFN_##name>(#name)

// OG-648: `run`'s result, or the one that OPENGANGSTAR_VULKAN_FAULTS puts in its place. A presentation, a wait and a
// call that succeeds with VK_SUBOPTIMAL_KHR do their work all the same, as the specification has it. So does a creation of
// a swapchain, which retires the old one also when it fails (createSwapchain destroys what the call made).
template<class Run> VkResult recoverable(Vulkan& vk, VulkanCall call, Run run)
{
    const auto* fault = vk.faults.take(call, vk.frame);
    if (!fault) return run();
    const auto result = fault->result;
    std::cerr << "Injected " << vulkanResultText(result) << " in frame " << vk.frame << ".\n";
    if (call == VulkanCall::present || call == VulkanCall::waitIdle || call == VulkanCall::createSwapchain ||
        result == VK_SUBOPTIMAL_KHR) {
        const auto real = run();
        return real == VK_SUCCESS || real == VK_SUBOPTIMAL_KHR ? result : real;
    }
    return result;
}

bool keepLoss(Vulkan& vk, VkResult result, const char* operation);
VkDeviceMemory allocate(const Vulkan& vk, const VkMemoryRequirements& requirements, VkMemoryPropertyFlags flags);
bool recoverVulkan(Vulkan& vk);
bool waitForVulkan(Vulkan& vk);

// OG-648: WM_QUIT while a frame waited for the graphics device. No std::exception: it is no error, and nothing on the way
// to the message loop may take it for one.
struct WindowClosed {};

void prepareFrame(Vulkan& vk);
uint32_t beginFrame(Vulkan& vk);
void finishFrame(Vulkan& vk, uint32_t index, VkPipelineStageFlags waitStage);
bool submitAndWait(Vulkan& vk, const VkSubmitInfo& submit, const char* operation);
VkImageView imageView(const Vulkan& vk, VkImage image, VkFormat format, VkImageAspectFlags aspect,
                      uint32_t mipLevels = 1);
