#include "vulkan_recovery.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>
#include <utility>

VulkanRecovery vulkanRecovery(VkResult result)
{
    switch (result) {
    case VK_SUCCESS:
    case VK_SUBOPTIMAL_KHR:
    case VK_NOT_READY:
    case VK_TIMEOUT:
        return VulkanRecovery::none;
    case VK_ERROR_OUT_OF_DATE_KHR:
    case VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT:
        return VulkanRecovery::swapchain;
    case VK_ERROR_SURFACE_LOST_KHR:
    case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR:
        return VulkanRecovery::surface;
    case VK_ERROR_DEVICE_LOST:
        return VulkanRecovery::device;
    default:
        return VulkanRecovery::fatal;
    }
}

std::string vulkanResultText(VkResult result)
{
    switch (result) {
#define RESULT(name) case name: return #name
    RESULT(VK_NOT_READY);
    RESULT(VK_TIMEOUT);
    RESULT(VK_SUBOPTIMAL_KHR);
    RESULT(VK_ERROR_OUT_OF_HOST_MEMORY);
    RESULT(VK_ERROR_OUT_OF_DEVICE_MEMORY);
    RESULT(VK_ERROR_INITIALIZATION_FAILED);
    RESULT(VK_ERROR_DEVICE_LOST);
    RESULT(VK_ERROR_MEMORY_MAP_FAILED);
    RESULT(VK_ERROR_EXTENSION_NOT_PRESENT);
    RESULT(VK_ERROR_INCOMPATIBLE_DRIVER);
    RESULT(VK_ERROR_SURFACE_LOST_KHR);
    RESULT(VK_ERROR_NATIVE_WINDOW_IN_USE_KHR);
    RESULT(VK_ERROR_OUT_OF_DATE_KHR);
    RESULT(VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT);
#undef RESULT
    default: return "VkResult " + std::to_string(result);
    }
}

namespace {
std::string failureText(const std::string& operation, VkResult result)
{
    auto text = operation + " failed with " + vulkanResultText(result);
    if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY)
        text += ": there is not enough memory for the graphics. Close other programs and start the game again.";
    return text;
}

bool number(std::string_view text, std::uint64_t& value)
{
    const auto end = text.data() + text.size();
    const auto read = std::from_chars(text.data(), end, value);
    return !text.empty() && read.ec == std::errc{} && read.ptr == end;
}

template<class Value, size_t count>
const Value* named(const std::array<std::pair<const char*, Value>, count>& values, std::string_view name)
{
    for (const auto& value : values)
        if (value.first == name) return &value.second;
    return nullptr;
}

constexpr std::array<std::pair<const char*, VulkanCall>, 9> calls{{
    {"capabilities", VulkanCall::capabilities}, {"createSurface", VulkanCall::createSurface},
    {"createDevice", VulkanCall::createDevice}, {"createSwapchain", VulkanCall::createSwapchain},
    {"createTargets", VulkanCall::createTargets}, {"acquire", VulkanCall::acquire}, {"submit", VulkanCall::submit}, {"waitIdle", VulkanCall::waitIdle},
    {"present", VulkanCall::present}}};
constexpr std::array<std::pair<const char*, VkResult>, 10> results{{
    {"outOfDate", VK_ERROR_OUT_OF_DATE_KHR}, {"suboptimal", VK_SUBOPTIMAL_KHR},
    {"surfaceLost", VK_ERROR_SURFACE_LOST_KHR}, {"deviceLost", VK_ERROR_DEVICE_LOST},
    {"fullScreenLost", VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT},
    {"outOfHostMemory", VK_ERROR_OUT_OF_HOST_MEMORY}, {"outOfDeviceMemory", VK_ERROR_OUT_OF_DEVICE_MEMORY},
    {"windowInUse", VK_ERROR_NATIVE_WINDOW_IN_USE_KHR}, {"initializationFailed", VK_ERROR_INITIALIZATION_FAILED},
    {"timeout", VK_TIMEOUT}}};
}

VulkanFailure::VulkanFailure(const std::string& operation, VkResult code)
    : std::runtime_error(failureText(operation, code)), result(code) {}

void checkVulkan(VkResult result, const char* operation)
{
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) throw VulkanFailure(operation, result);
}

VkSwapchainKHR SwapchainHistory::handOver()
{
    const auto handed = retired ? VK_NULL_HANDLE : used.swapchain;
    retired = used.swapchain != VK_NULL_HANDLE;
    return handed;
}

std::vector<SwapchainHistory::Old> SwapchainHistory::replace(VkSwapchainKHR next)
{
    if (used.swapchain) old.push_back(std::move(used));
    used = {next, {}};
    retired = false;
    shown.clear();
    std::vector<Old> over;
    while (old.size() > limit) {
        over.push_back(std::move(old.front()));
        old.erase(old.begin());
    }
    return over;
}

void SwapchainHistory::setImages(std::size_t count)
{
    used.rendered.assign(count, VK_NULL_HANDLE);
    shown.assign(count, false);
}

std::vector<SwapchainHistory::Old> SwapchainHistory::presented(std::uint32_t image, bool waited)
{
    const bool before = shown.at(image);
    shown.at(image) = true;
    if (!before || !waited) return {};
    return std::exchange(old, {});
}

std::vector<SwapchainHistory::Old> SwapchainHistory::takeAll()
{
    auto all = std::exchange(old, {});
    if (used.swapchain) all.push_back(std::move(used));
    used = {};
    retired = false;
    shown.clear();
    return all;
}

VulkanFaults::VulkanFaults(const std::string& text)
{
    for (size_t start = 0; start < text.size();) {
        const auto end = std::min(text.find(',', start), text.size());
        const std::string_view entry(text.data() + start, end - start);
        start = end + 1;
        const auto fail = [&] {
            throw std::runtime_error("OPENGANGSTAR_VULKAN_FAULTS: cannot read \"" + std::string(entry) + "\".");
        };
        const auto first = entry.find(':');
        const auto second = first == std::string_view::npos ? first : entry.find(':', first + 1);
        if (second == std::string_view::npos) fail();
        const auto name = entry.substr(0, first);
        auto what = entry.substr(second + 1);
        std::uint64_t frame = 0;
        if (!number(entry.substr(first + 1, second - first - 1), frame) || !frame) fail();
        if (name == "window") {
            WindowChange change;
            change.frame = frame;
            if (what == "minimize") change.kind = WindowChange::minimize;
            else if (what == "restore") change.kind = WindowChange::restore;
            else {
                const auto by = what.find('x');
                std::uint64_t width = 0, height = 0;
                if (by == std::string_view::npos || !number(what.substr(0, by), width) ||
                    !number(what.substr(by + 1), height) || !width || !height || width > 16384 || height > 16384)
                    fail();
                change.width = int(width);
                change.height = int(height);
            }
            windows.push_back(change);
            continue;
        }
        VulkanFault fault;
        fault.frame = frame;
        if (const auto star = what.find('*'); star != std::string_view::npos) {
            std::uint64_t times = 0;
            if (!number(what.substr(star + 1), times) || !times || times > 1000000) fail();
            fault.times = unsigned(times);
            what = what.substr(0, star);
        }
        const auto* call = named(calls, name);
        if (!call) fail();
        fault.call = *call;
        if (what == "noExtent" && fault.call == VulkanCall::capabilities) {
            fault.noExtent = true;
        } else {
            const auto* result = named(results, what);
            if (!result || (*result == VK_TIMEOUT && fault.call != VulkanCall::acquire)) fail();
            fault.result = *result;
        }
        faults.push_back(fault);
    }
}

const VulkanFault* VulkanFaults::take(VulkanCall call, std::uint64_t frame)
{
    const auto found = std::find_if(faults.begin(), faults.end(), [&](const VulkanFault& fault) {
        return fault.call == call && frame >= fault.frame;
    });
    if (found == faults.end()) return nullptr;
    taken = *found;
    if (!--found->times) faults.erase(found);
    return &taken;
}

bool VulkanFaults::takeWindow(std::uint64_t frame, WindowChange& change)
{
    const auto found = std::find_if(windows.begin(), windows.end(),
                                    [&](const WindowChange& window) { return frame >= window.frame; });
    if (found == windows.end()) return false;
    change = *found;
    windows.erase(found);
    return true;
}
