// OG-648: which results the renderer recovers from and how, their names, and OPENGANGSTAR_VULKAN_FAULTS.
#include "../vulkan_recovery.h"

#include <iostream>

namespace {
int checks = 0;
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

void refused(const std::string& text)
{
    try {
        VulkanFaults faults(text);
    } catch (const std::runtime_error& error) {
        require(std::string(error.what()).find("OPENGANGSTAR_VULKAN_FAULTS") == 0, "The refusal does not name the switch.");
        return;
    }
    throw std::runtime_error("Accepted \"" + text + "\".");
}

void results()
{
    require(vulkanRecovery(VK_SUCCESS) == VulkanRecovery::none, "VK_SUCCESS");
    require(vulkanRecovery(VK_SUBOPTIMAL_KHR) == VulkanRecovery::none, "VK_SUBOPTIMAL_KHR shows its image");
    require(vulkanRecovery(VK_ERROR_OUT_OF_DATE_KHR) == VulkanRecovery::swapchain, "VK_ERROR_OUT_OF_DATE_KHR");
    require(vulkanRecovery(VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT) == VulkanRecovery::swapchain,
            "VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT");
    require(vulkanRecovery(VK_ERROR_SURFACE_LOST_KHR) == VulkanRecovery::surface, "VK_ERROR_SURFACE_LOST_KHR");
    require(vulkanRecovery(VK_ERROR_NATIVE_WINDOW_IN_USE_KHR) == VulkanRecovery::surface, "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR");
    require(vulkanRecovery(VK_ERROR_DEVICE_LOST) == VulkanRecovery::device, "VK_ERROR_DEVICE_LOST");
    for (auto result : {VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_INITIALIZATION_FAILED,
                        VK_ERROR_UNKNOWN})
        require(vulkanRecovery(result) == VulkanRecovery::fatal, "A fatal result is recovered from.");
    require(VulkanRecovery::none < VulkanRecovery::swapchain && VulkanRecovery::swapchain < VulkanRecovery::surface &&
            VulkanRecovery::surface < VulkanRecovery::device && VulkanRecovery::device < VulkanRecovery::fatal,
            "The steps are not in order.");
    checkVulkan(VK_SUBOPTIMAL_KHR, "call");
    try {
        checkVulkan(VK_ERROR_OUT_OF_DEVICE_MEMORY, "vkAllocateMemory");
        throw std::runtime_error("Out of memory passed.");
    } catch (const VulkanFailure& failure) {
        require(failure.result == VK_ERROR_OUT_OF_DEVICE_MEMORY, "The result is lost.");
        require(std::string(failure.what()).find("vkAllocateMemory failed with VK_ERROR_OUT_OF_DEVICE_MEMORY: there is not "
                                                 "enough memory") == 0, failure.what());
    }
    require(vulkanResultText(VkResult(-12345)) == "VkResult -12345", "An unknown result's text");
}

void faults()
{
    require(VulkanFaults().empty() && VulkanFaults("").empty(), "No text injects something.");
    VulkanFaults list("acquire:3:outOfDate,present:5:suboptimal*2,capabilities:1:noExtent,"
                      "window:4:640x360,window:6:minimize,window:7:restore");
    require(!list.empty(), "The list is empty.");
    require(!list.take(VulkanCall::acquire, 2), "Too early.");
    require(!list.take(VulkanCall::submit, 9), "Another call.");
    const auto* fault = list.take(VulkanCall::acquire, 3);
    require(fault && fault->result == VK_ERROR_OUT_OF_DATE_KHR && !fault->noExtent, "acquire:3:outOfDate");
    require(!list.take(VulkanCall::acquire, 3), "One entry is one call.");
    for (int i = 0; i < 2; ++i) {
        fault = list.take(VulkanCall::present, 6); // the first call at or after frame 5
        require(fault && fault->result == VK_SUBOPTIMAL_KHR, "present:5:suboptimal*2");
    }
    require(!list.take(VulkanCall::present, 7), "*2 is two calls.");
    fault = list.take(VulkanCall::capabilities, 1);
    require(fault && fault->noExtent && fault->result == VK_SUCCESS, "capabilities:1:noExtent");
    WindowChange change;
    require(!list.takeWindow(3, change), "The window changes too early.");
    require(list.takeWindow(4, change) && change.kind == WindowChange::size && change.width == 640 && change.height == 360,
            "window:4:640x360");
    require(!list.takeWindow(5, change), "One window entry is one change.");
    require(list.takeWindow(7, change) && change.kind == WindowChange::minimize, "window:6:minimize");
    require(list.takeWindow(7, change) && change.kind == WindowChange::restore, "window:7:restore");
    require(list.empty(), "Something is left.");
    for (const char* text : {"acquire", "acquire:3", "acquire:0:outOfDate", "acquire:x:outOfDate", "draw:3:outOfDate",
                             "acquire:3:late", "acquire:3:noExtent", "present:3:timeout", "acquire:3:outOfDate*0", "acquire:3:outOfDate*",
                             "window:3:640", "window:3:0x360", "window:3:maximize", "acquire:3:outOfDate,,"})
        refused(text);
}

VkSwapchainKHR swapchain(uint64_t number) { return VkSwapchainKHR(number); }
VkSemaphore semaphore(uint64_t number) { return VkSemaphore(number); }

void history()
{
    using Old = SwapchainHistory::Old;
    SwapchainHistory chains;
    require(chains.handOver() == VK_NULL_HANDLE, "The first swapchain has no old one.");
    require(chains.replace(swapchain(1)).empty() && chains.current() == swapchain(1), "The first swapchain.");
    chains.setImages(3);
    require(chains.rendered() == std::vector<VkSemaphore>(3, VK_NULL_HANDLE), "A semaphore an image.");
    for (uint64_t i = 0; i < 3; ++i) chains.rendered()[size_t(i)] = semaphore(11 + i);
    require(chains.presented(0, true).empty() && chains.presented(0, true).empty(), "Nothing was replaced.");

    // vkCreateSwapchainKHR retires oldSwapchain, also when it fails: handed over once only.
    require(chains.handOver() == swapchain(1), "The one in use is handed over.");
    require(chains.handOver() == VK_NULL_HANDLE && chains.handOver() == VK_NULL_HANDLE, "A retired swapchain was handed over.");
    require(chains.current() == swapchain(1), "A failed creation loses the swapchain.");

    // Two replacements in a row; both old ones stay, with their semaphores, until an image of the last has come back.
    require(chains.replace(swapchain(2)).empty(), "The old swapchain goes at once.");
    chains.setImages(2);
    chains.rendered()[0] = semaphore(21);
    require(chains.presented(0, true).empty(), "A first presentation proves nothing about the old swapchain.");
    require(chains.handOver() == swapchain(2), "The new swapchain is not retired.");
    require(chains.replace(swapchain(3)).empty(), "The second old swapchain goes at once.");
    chains.setImages(2);
    require(chains.presented(0, true).empty() && chains.presented(1, true).empty(), "Another swapchain's presentations count.");
    require(chains.presented(1, false).empty(), "The return of the acquisition alone proves nothing.");
    auto old = chains.presented(1, true);
    require(old.size() == 2 && old[0].swapchain == swapchain(1) && old[1].swapchain == swapchain(2), "The replaced swapchains.");
    require(old[0].rendered == std::vector<VkSemaphore>({semaphore(11), semaphore(12), semaphore(13)}) &&
            old[1].rendered == std::vector<VkSemaphore>({semaphore(21), VK_NULL_HANDLE}), "Their semaphores.");
    require(chains.presented(0, true).empty() && chains.current() == swapchain(3), "Taken once.");

    // A window that changes in every frame: the oldest ones go.
    std::vector<Old> gone;
    for (uint64_t i = 4; i < 24; ++i) {
        require(chains.handOver() == swapchain(i - 1), "The last one is handed over.");
        for (auto& each : chains.replace(swapchain(i))) gone.push_back(std::move(each));
        chains.setImages(1);
    }
    require(gone.size() == 20 - SwapchainHistory::limit, "The replaced swapchains pile up.");
    for (size_t i = 0; i < gone.size(); ++i) require(gone[i].swapchain == swapchain(3 + i), "Not the oldest one.");

    // A lost surface or device takes them all, the one in use last, and nothing is retired after it.
    require(chains.handOver() == swapchain(23), "Handed over before the loss.");
    old = chains.takeAll();
    require(old.size() == SwapchainHistory::limit + 1 && old.back().swapchain == swapchain(23), "Everything.");
    require(chains.current() == VK_NULL_HANDLE && chains.takeAll().empty() && chains.rendered().empty(), "Something is left.");
    require(chains.handOver() == VK_NULL_HANDLE && chains.replace(swapchain(30)).empty(), "After a loss.");
    require(chains.handOver() == swapchain(30), "The one after a loss is not retired.");
}
}

int main()
{
    try {
        results();
        faults();
        history();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << checks << " Vulkan recovery checks passed.\n";
}
