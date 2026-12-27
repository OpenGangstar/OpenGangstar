#include "vulkan_device.h"

#include "private_desktop.h"

#include <algorithm>

void check(VkResult result, const char* operation) { checkVulkan(result, operation); }

// OG-648: true when the call did its work. Else its loss is kept for recoverVulkan; a fatal result throws.
bool keepLoss(Vulkan& vk, VkResult result, const char* operation)
{
    const auto loss = vulkanRecovery(result);
    if (loss == VulkanRecovery::none) {
        vk.suboptimal |= result == VK_SUBOPTIMAL_KHR;
        return true;
    }
    if (loss == VulkanRecovery::fatal) throw VulkanFailure(operation, result);
    if (loss > vk.loss) {
        vk.loss = loss;
        std::cerr << operation << " returned " << vulkanResultText(result) << " in frame " << vk.frame << ".\n";
    }
    return false;
}

namespace {
void destroySwapchains(Vulkan& vk, const std::vector<SwapchainHistory::Old>& swapchains)
{
    for (const auto& old : swapchains) {
        for (auto semaphore : old.rendered)
            if (semaphore) VK_CALL(vkDestroySemaphore)(vk.device, semaphore, nullptr);
        VK_CALL(vkDestroySwapchainKHR)(vk.device, old.swapchain, nullptr);
    }
}

void destroySwapchains(Vulkan& vk)
{
    // Without VK_EXT_swapchain_maintenance1 no call tells when the last presentation ended; the queue is idle.
    destroySwapchains(vk, vk.swapchains.takeAll());
    vk.images.clear();
}

// Everything of openDevice, prepareCommands and createSwapchain, however far they came.
void closeDevice(Vulkan& vk)
{
    if (vk.device) {
        VK_CALL(vkDeviceWaitIdle)(vk.device);
        if (vk.acquired) VK_CALL(vkDestroySemaphore)(vk.device, vk.acquired, nullptr);
        if (vk.pool) VK_CALL(vkDestroyCommandPool)(vk.device, vk.pool, nullptr);
        destroySwapchains(vk);
        VK_CALL(vkDestroyDevice)(vk.device, nullptr);
    }
    if (vk.surface) VK_CALL(vkDestroySurfaceKHR)(vk.instance, vk.surface, nullptr);
    if (vk.instance) VK_CALL(vkDestroyInstance)(vk.instance, nullptr);
    vk.acquired = VK_NULL_HANDLE;
    vk.pool = VK_NULL_HANDLE;
    vk.command = VK_NULL_HANDLE;
    vk.device = VK_NULL_HANDLE;
    vk.queue = VK_NULL_HANDLE;
    vk.gpu = VK_NULL_HANDLE;
    vk.surface = VK_NULL_HANDLE;
    vk.instance = VK_NULL_HANDLE;
}
}

Vulkan::~Vulkan()
{
    closeDevice(*this);
    if (loader) FreeLibrary(loader);
}

namespace {
void createSurface(Vulkan& vk)
{
    VkWin32SurfaceCreateInfoKHR surfaceInfo{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    surfaceInfo.hinstance = GetModuleHandleW(nullptr);
    surfaceInfo.hwnd = vk.window;
    check(recoverable(vk, VulkanCall::createSurface, [&] {
        return VK_CALL(vkCreateWin32SurfaceKHR)(vk.instance, &surfaceInfo, nullptr, &vk.surface);
    }), "vkCreateWin32SurfaceKHR");
}

// No graphics device that can show the game: while a driver restarts, one may be back later.
struct NoVulkanDevice : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void openDevice(Vulkan& vk)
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

    createSurface(vk);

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
    if (!vk.gpu) throw NoVulkanDevice("No 64-bit Vulkan graphics queue can present to the window.");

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
    check(recoverable(vk, VulkanCall::createDevice, [&] {
        return VK_CALL(vkCreateDevice)(vk.gpu, &deviceInfo, nullptr, &vk.device);
    }), "vkCreateDevice");
    VK_CALL(vkGetDeviceQueue)(vk.device, vk.family, 0, &vk.queue);
}

VkSurfaceCapabilitiesKHR surfaceCapabilities(Vulkan& vk)
{
    VkSurfaceCapabilitiesKHR caps{};
    if (const auto* fault = vk.faults.take(VulkanCall::capabilities, vk.frame)) {
        std::cerr << "Injected " << (fault->noExtent ? "no extent" : vulkanResultText(fault->result))
                  << " in frame " << vk.frame << ".\n";
        check(fault->result, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        if (fault->noExtent) return caps;
    }
    check(VK_CALL(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)(vk.gpu, vk.surface, &caps),
          "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    return caps;
}

// The extent is 0 x 0 while the surface has none (a minimised window): there is no swapchain to make then.
VkSwapchainCreateInfoKHR swapchainInfo(Vulkan& vk, HWND window, bool renderScene)
{
    const auto caps = surfaceCapabilities(vk);
    if (!caps.currentExtent.width || !caps.currentExtent.height)
        return {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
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

namespace {
// OG-648: a swapchain for the surface as it is now; false while that has no extent. The old one is handed over and kept
// until an image of the new one comes back from a presentation (beginFrame).
bool createSwapchain(Vulkan& vk)
{
    auto info = swapchainInfo(vk, vk.window, vk.renderScene);
    if (!info.imageExtent.width || !info.imageExtent.height) return false;
    info.oldSwapchain = vk.swapchains.handOver();
    // The implementation may free the images of a retired swapchain, also when the call fails: until there is a new one, no
    // frame may be recorded for the old targets (prepareFrame waits).
    if (vk.swapchains.current()) vk.released = true;
    VkSwapchainKHR next = VK_NULL_HANDLE;
    VkResult made = VK_NOT_READY;
    const auto result = recoverable(vk, VulkanCall::createSwapchain, [&] {
        return made = VK_CALL(vkCreateSwapchainKHR)(vk.device, &info, nullptr, &next);
    });
    if (made == VK_SUCCESS && vulkanRecovery(result) != VulkanRecovery::none) // an injected failure
        VK_CALL(vkDestroySwapchainKHR)(vk.device, next, nullptr);
    check(result, "vkCreateSwapchainKHR");
    info.oldSwapchain = VK_NULL_HANDLE;
    vk.suboptimal = false;
    vk.info = info;
    vk.swapchainFormat = info.imageFormat;
    vk.swapchainReadable = (info.imageUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    destroySwapchains(vk, vk.swapchains.replace(next)); // before anything below can fail
    uint32_t count = 0;
    check(VK_CALL(vkGetSwapchainImagesKHR)(vk.device, next, &count, nullptr), "vkGetSwapchainImagesKHR");
    vk.images.resize(count);
    check(VK_CALL(vkGetSwapchainImagesKHR)(vk.device, next, &count, vk.images.data()), "vkGetSwapchainImagesKHR");
    vk.swapchains.setImages(count);
    // Presentation consumes a semaphore separately from command execution.
    // Reacquiring its image proves that semaphore is safe to use again.
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto& complete : vk.swapchains.rendered())
        check(VK_CALL(vkCreateSemaphore)(vk.device, &semaphore, nullptr, &complete), "vkCreateSemaphore");
    return true;
}

void prepareCommands(Vulkan& vk)
{
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    check(VK_CALL(vkCreateSemaphore)(vk.device, &semaphore, nullptr, &vk.acquired), "vkCreateSemaphore");
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.queueFamilyIndex = vk.family;
    check(VK_CALL(vkCreateCommandPool)(vk.device, &poolInfo, nullptr, &vk.pool), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocation.commandPool = vk.pool;
    allocation.commandBufferCount = 1;
    check(VK_CALL(vkAllocateCommandBuffers)(vk.device, &allocation, &vk.command), "vkAllocateCommandBuffers");
}

bool windowHasArea(HWND window)
{
    RECT client{};
    return !IsIconic(window) && GetClientRect(window, &client) && client.right > 0 && client.bottom > 0;
}
}

// OG-648 (VULKAN_RECOVERY.md): brings back what the last calls lost: a swapchain, the surface with it, or the device with
// everything on it. False while that is not possible yet: the window has no area, or the driver is not back.
bool recoverVulkan(Vulkan& vk)
{
    if (vk.loss == VulkanRecovery::none && !vk.suboptimal) return true;
    if (!windowHasArea(vk.window)) {
        vk.lostSince.reset(); // not the driver's delay
        return false;
    }
    const auto now = std::chrono::steady_clock::now();
    if (vk.released && now < vk.nextTry) return false;
    struct Spent {
        Vulkan& vk;
        std::chrono::steady_clock::time_point since;
        ~Spent() { vk.waited += std::chrono::steady_clock::now() - since; }
    } spent{vk, now};
    if (!vk.lostSince) vk.lostSince = now;
    std::string reason;
    try {
        if (vk.loss == VulkanRecovery::none) {
            // VK_SUBOPTIMAL_KHR: a new swapchain only when it would be another one.
            vk.suboptimal = false;
            const auto caps = surfaceCapabilities(vk);
            if (caps.currentExtent.width == vk.info.imageExtent.width &&
                caps.currentExtent.height == vk.info.imageExtent.height && caps.currentTransform == vk.info.preTransform) {
                vk.lostSince.reset();
                return true;
            }
            vk.loss = VulkanRecovery::swapchain;
        }
        const auto loss = vk.loss;
        if (loss == VulkanRecovery::device) {
            vk.released = true;
            for (auto* owner : vk.owners) owner->releaseDevice();
            closeDevice(vk);
            openDevice(vk);
            prepareCommands(vk);
        } else if (loss == VulkanRecovery::surface) {
            vk.released = true;
            VK_CALL(vkDeviceWaitIdle)(vk.device);
            for (auto* owner : vk.owners) owner->releaseTargets();
            destroySwapchains(vk);
            if (vk.surface) VK_CALL(vkDestroySurfaceKHR)(vk.instance, vk.surface, nullptr);
            vk.surface = VK_NULL_HANDLE;
            createSurface(vk);
            VkBool32 present = false;
            check(VK_CALL(vkGetPhysicalDeviceSurfaceSupportKHR)(vk.gpu, vk.family, vk.surface, &present),
                  "vkGetPhysicalDeviceSurfaceSupportKHR");
            if (!present) throw VulkanFailure("Presenting to the new window surface", VK_ERROR_DEVICE_LOST);
        }
        if (!createSwapchain(vk)) {
            vk.lostSince.reset();
            return false;
        }
        vk.loss = VulkanRecovery::none;
        for (auto* owner : vk.owners) {
            if (loss == VulkanRecovery::device) owner->rebuildDevice();
            else owner->buildTargets();
        }
        if (vk.loss == VulkanRecovery::none) {
            if (vk.started)
                std::cerr << "Made a new Vulkan "
                          << (loss == VulkanRecovery::device ? "device, surface and swapchain"
                              : loss == VulkanRecovery::surface ? "surface and swapchain" : "swapchain")
                          << " of " << vk.info.imageExtent.width << " x " << vk.info.imageExtent.height << " for frame "
                          << vk.frame << ".\n";
            vk.started = true;
            vk.released = false;
            vk.lostSince.reset();
            return true;
        }
        reason = "the device was lost again";
    } catch (const VulkanFailure& failure) {
        reason = failure.what();
        const auto loss = vulkanRecovery(failure.result);
        // vkCreateSwapchainKHR too can answer VK_ERROR_INITIALIZATION_FAILED: then the next try has a new surface.
        const bool driverAway = vk.started && (failure.result == VK_ERROR_INITIALIZATION_FAILED ||
            (vk.loss == VulkanRecovery::device && (failure.result == VK_ERROR_INCOMPATIBLE_DRIVER ||
                                                   failure.result == VK_ERROR_EXTENSION_NOT_PRESENT)));
        if (loss == VulkanRecovery::fatal && !driverAway) throw;
        vk.loss = std::max(vk.loss, loss == VulkanRecovery::fatal ? VulkanRecovery::surface : loss);
    } catch (const NoVulkanDevice& failure) {
        if (!vk.started) throw;
        reason = failure.what();
    }
    if (now - *vk.lostSince > std::chrono::seconds(30))
        throw std::runtime_error("The graphics device was lost and did not come back within 30 seconds (" + reason +
                                 "). Start the game again; it continues from its last save.");
    vk.nextTry = std::chrono::steady_clock::now() + std::chrono::milliseconds(250); // a new instance each time is work
    return false;
}

namespace {
void changeWindow(Vulkan& vk)
{
    WindowChange change;
    while (vk.faults.takeWindow(vk.frame, change)) {
        std::cerr << "Changed the window before frame " << vk.frame << ".\n";
        if (change.kind == WindowChange::size) {
            RECT area{0, 0, change.width, change.height};
            AdjustWindowRect(&area, DWORD(GetWindowLongPtrW(vk.window, GWL_STYLE)), FALSE);
            SetWindowPos(vk.window, nullptr, 0, 0, area.right - area.left, area.bottom - area.top,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            // OG-749: on the user's desktop the restored window took the foreground, SW_SHOWNOACTIVATE or not.
            if (!onPrivateDesktop())
                throw std::runtime_error("OPENGANGSTAR_VULKAN_FAULTS minimises the window only on a desktop of the run's own.");
            ShowWindow(vk.window, change.kind == WindowChange::minimize ? SW_SHOWMINNOACTIVE : SW_SHOWNOACTIVATE);
        }
    }
}
}

// Waits for recoverVulkan; the window's messages are handled meanwhile. False when the program is to end (WM_QUIT, which
// stays in the queue).
bool waitForVulkan(Vulkan& vk)
{
    struct Waited {
        Vulkan& vk;
        std::chrono::steady_clock::duration before;
        std::chrono::steady_clock::time_point since;
        ~Waited() { vk.waited = before + (std::chrono::steady_clock::now() - since); }
    } waited{vk, vk.waited, std::chrono::steady_clock::now()};
    while (!recoverVulkan(vk)) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 16, QS_ALLINPUT);
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                PostQuitMessage(int(message.wParam));
                return false;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return true;
}

// OG-648: the start of every frame. What was lost is back when it returns, or the frame has the old targets to be recorded
// into and is not shown: the game never waits in the middle of its own update for a window to come back.
void prepareFrame(Vulkan& vk)
{
    changeWindow(vk);
    if (recoverVulkan(vk) || !vk.released) return;
    if (!waitForVulkan(vk)) throw WindowClosed{};
}

uint32_t beginFrame(Vulkan& vk)
{
    uint32_t index = 0;
    vk.imageAcquired = false;
    if (vk.loss == VulkanRecovery::none) {
        // After a second without an image this frame is not shown and the next one asks again.
        constexpr uint64_t timeout = 1000000000;
        const auto result = recoverable(vk, VulkanCall::acquire, [&] {
            return VK_CALL(vkAcquireNextImageKHR)(vk.device, vk.swapchains.current(), timeout, vk.acquired,
                                                  VK_NULL_HANDLE, &index);
        });
        vk.imageAcquired = keepLoss(vk, result, "vkAcquireNextImageKHR") && result != VK_TIMEOUT && result != VK_NOT_READY;
    }
    if (!vk.imageAcquired) index = 0;
    check(VK_CALL(vkResetCommandPool)(vk.device, vk.pool, 0), "vkResetCommandPool");
    const auto command = vk.command;
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(VK_CALL(vkBeginCommandBuffer)(command, &begin), "vkBeginCommandBuffer");
    return index;
}

// OG-648: vk.frameDrawn: the frame was submitted and has been drawn. Without an image it is neither.
void finishFrame(Vulkan& vk, uint32_t index, VkPipelineStageFlags waitStage)
{
    check(VK_CALL(vkEndCommandBuffer)(vk.command), "vkEndCommandBuffer");
    vk.frameDrawn = false;
    struct FrameEnd {
        uint64_t& frame;
        ~FrameEnd() { ++frame; }
    } frameEnd{vk.frame};
    if (!vk.imageAcquired) return;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &vk.acquired;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &vk.command;
    submit.signalSemaphoreCount = 1;
    const auto rendered = vk.swapchains.rendered().at(index);
    const auto swapchain = vk.swapchains.current();
    submit.pSignalSemaphores = &rendered;
    if (!keepLoss(vk, recoverable(vk, VulkanCall::submit, [&] {
            return VK_CALL(vkQueueSubmit)(vk.queue, 1, &submit, VK_NULL_HANDLE);
        }), "vkQueueSubmit"))
        return;
    VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &rendered;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain;
    presentInfo.pImageIndices = &index;
    // An out-of-date or lost surface still waits for the semaphore, so it is free again as after a presentation.
    keepLoss(vk, recoverable(vk, VulkanCall::present, [&] {
        return VK_CALL(vkQueuePresentKHR)(vk.queue, &presentInfo);
    }), "vkQueuePresentKHR");
    vk.frameDrawn = keepLoss(vk, recoverable(vk, VulkanCall::waitIdle, [&] {
        return VK_CALL(vkQueueWaitIdle)(vk.queue);
    }), "vkQueueWaitIdle");
    // The submission has waited for vk.acquired: the presentation engine is done with what this image showed before. The
    // return of vkAcquireNextImageKHR alone does not say so.
    destroySwapchains(vk, vk.swapchains.presented(index, vk.frameDrawn));
}

// OG-648: a submission outside the presented frame, waited for. False when the device was lost: what it draws or copies is
// made again with the next device (recoverVulkan).
bool submitAndWait(Vulkan& vk, const VkSubmitInfo& submit, const char* operation)
{
    return keepLoss(vk, recoverable(vk, VulkanCall::submit, [&] {
        return VK_CALL(vkQueueSubmit)(vk.queue, 1, &submit, VK_NULL_HANDLE);
    }), operation) && keepLoss(vk, recoverable(vk, VulkanCall::waitIdle, [&] {
        return VK_CALL(vkQueueWaitIdle)(vk.queue);
    }), operation);
}

VkImageView imageView(const Vulkan& vk, VkImage image, VkFormat format, VkImageAspectFlags aspect,
                      uint32_t mipLevels)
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
