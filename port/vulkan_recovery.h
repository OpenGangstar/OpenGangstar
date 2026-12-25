#pragma once

// OG-648: what the renderer does with the results that a resized, minimised or moved window, a sleeping display and a
// restarted driver give (VULKAN_RECOVERY.md), and the switch that injects them for tests.
#include <vulkan/vulkan.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

// The calls whose result the renderer recovers from; createTargets is the first one that makes the session's picture for a new
// swapchain.
enum class VulkanCall { capabilities, createSurface, createDevice, createSwapchain, createTargets, acquire, submit, waitIdle, present };

// What brings the picture back. Each step includes the ones before it.
enum class VulkanRecovery {
    none,      // VK_SUCCESS, VK_SUBOPTIMAL_KHR (the image was still shown), and VK_NOT_READY / VK_TIMEOUT (no image yet)
    swapchain, // VK_ERROR_OUT_OF_DATE_KHR, VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT
    surface,   // VK_ERROR_SURFACE_LOST_KHR, VK_ERROR_NATIVE_WINDOW_IN_USE_KHR (vkCreateSwapchainKHR alone)
    device,    // VK_ERROR_DEVICE_LOST
    fatal      // everything else, out of memory among them
};
VulkanRecovery vulkanRecovery(VkResult result);

// "VK_ERROR_DEVICE_LOST", or "VkResult -12345".
std::string vulkanResultText(VkResult result);

struct VulkanFailure : std::runtime_error {
    VulkanFailure(const std::string& operation, VkResult result);
    VkResult result;
};
// Throws VulkanFailure unless `result` is a success code.
void checkVulkan(VkResult result, const char* operation);

// One entry of OPENGANGSTAR_VULKAN_FAULTS: "<call>:<frame>:<result>[*<times>]", entries separated by commas.
//   <call>    capabilities, createSurface, createDevice, createSwapchain, createTargets, acquire, submit, waitIdle or
//             present
//   <frame>   the frame, counted from 1 over every presenting path of the run, at or after which it happens
//   <result>  outOfDate, suboptimal, surfaceLost, deviceLost, fullScreenLost, outOfHostMemory, outOfDeviceMemory,
//             windowInUse, initializationFailed or,
//             for capabilities alone, noExtent (the surface of a minimised window: 0 x 0) and, for acquire alone, timeout
//   <times>   how many calls in a row (1 without it)
// "window:<frame>:<width>x<height>", "window:<frame>:minimize" and "window:<frame>:restore" resize, minimise and restore
// the game's own window before that frame, without activating it.
struct VulkanFault {
    VulkanCall call{};
    std::uint64_t frame = 0;
    VkResult result = VK_SUCCESS;
    bool noExtent = false;
    unsigned times = 1;
};
struct WindowChange {
    enum Kind { size, minimize, restore } kind = size;
    std::uint64_t frame = 0;
    int width = 0, height = 0;
};

// The swapchain in use and the replaced ones, each with the semaphores its presentations wait for (one an image), which the
// presentation engine may still use (VULKAN_RECOVERY.md "Semaphores"). It makes and destroys nothing: what a call returns
// is the caller's to destroy, the semaphores first.
class SwapchainHistory {
public:
    struct Old {
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        std::vector<VkSemaphore> rendered;
    };
    // Replaced swapchains that are kept. A window that changes in every frame never proves that one is free.
    static constexpr std::size_t limit = 8;

    VkSwapchainKHR current() const { return used.swapchain; }
    std::vector<VkSemaphore>& rendered() { return used.rendered; }
    // VkSwapchainCreateInfoKHR::oldSwapchain of the call that follows. The call retires it, also when it fails, and a
    // retired swapchain must not be handed over again: null then.
    VkSwapchainKHR handOver();
    // `next` was made. The oldest ones over `limit` are returned.
    std::vector<Old> replace(VkSwapchainKHR next);
    void setImages(std::size_t count); // the current one's, with no semaphore yet
    // Image `image` of the current one was presented; `waited`: a submission has waited for the semaphore of its acquisition
    // and has ended. The replaced swapchains are returned when it had been presented before and `waited` is true: that
    // earlier presentation has ended then, and all of theirs with it.
    std::vector<Old> presented(std::uint32_t image, bool waited);
    // Everything, the current one last.
    std::vector<Old> takeAll();

private:
    Old used;
    bool retired = false;
    std::vector<bool> shown;
    std::vector<Old> old;
};

class VulkanFaults {
public:
    VulkanFaults() = default;
    // Throws std::runtime_error naming an entry it cannot read. An empty text injects nothing.
    explicit VulkanFaults(const std::string& text);
    // The entry that this call of `frame` meets, used up by one; null for the real result.
    const VulkanFault* take(VulkanCall call, std::uint64_t frame);
    // The next window change due before `frame`, removed; false for none.
    bool takeWindow(std::uint64_t frame, WindowChange& change);
    bool empty() const { return faults.empty() && windows.empty(); }

private:
    std::vector<VulkanFault> faults;
    std::vector<WindowChange> windows;
    VulkanFault taken;
};
