#pragma once

// OG-752 (HUD.md "The 2D layers on the graphics device"): draws a SessionUiDraws list with Vulkan into the session's
// picture, over the 3D scene that vulkan.cpp's SessionFrameRenderer drew there. It knows neither the window nor the swapchain: vulkan.cpp gives
// it a device and a command buffer, submits that, and copies the picture to the window.
//
// The caller waits for the queue after every submission (vulkan.cpp finishFrame), so each object exists once.

#include "session_ui_draws.h"
#include "texture.h"

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <memory>

class SessionUiRenderer {
public:
    struct Device {
        PFN_vkGetInstanceProcAddr getInstanceProc = nullptr;
        VkInstance instance = VK_NULL_HANDLE;
        VkPhysicalDevice gpu = VK_NULL_HANDLE;
        VkDevice device = VK_NULL_HANDLE;
    };
    // What `record` copies to memory the CPU can read: the finished picture, or the picture before the first layer and
    // after each one.
    enum class Readback { none, picture, layers };

    SessionUiRenderer();
    ~SessionUiRenderer(); // as `destroy`
    SessionUiRenderer(const SessionUiRenderer&) = delete;
    SessionUiRenderer& operator=(const SessionUiRenderer&) = delete;

    // The objects that do not depend on the picture's size. Throws VulkanFailure; `destroy` is allowed after that.
    void create(const Device& device);
    // Everything. The device is idle, or lost.
    void destroy() noexcept;
    // The picture in one of the four 8-bit formats of a swapchain (UNORM or sRGB; what is drawn are the encoded bytes).
    // Nothing happens when it has this size and format. The queue is idle.
    void resize(VkExtent2D extent, VkFormat format);
    void destroyPicture() noexcept;

    VkImage picture() const;         // `record` leaves it in VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
    VkImageView pictureView() const; // of viewFormat(), for a pass that draws into it before `record`
    VkFormat viewFormat() const;     // the UNORM format of the picture's bytes
    VkExtent2D extent() const;

    // Puts the list's textures, corners and fills where the device reads them. The queue is idle and `draws` has the
    // picture's size. The copies are made by `record`, with the same list.
    void prepare(const SessionUiDraws& draws);
    // Outside a render pass. Without a clear colour in the list the picture holds the 3D scene, in
    // VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL.
    void record(VkCommandBuffer command, const SessionUiDraws& draws, Readback readback = Readback::none);
    // The command buffer of the last `record` has been executed, or never will be: then its textures are not there.
    void finished(bool executed);

    std::size_t snapshots() const;
    Image snapshot(std::size_t index) const; // BGRA, opaque

    struct Statistics {
        std::uint64_t textures = 0, uploads = 0, uploadedBytes = 0, evictions = 0; // since `create`, `textures` now
        std::uint64_t textureBytes = 0;                                            // the heap's size
        std::uint64_t objects = 0, memory = 0; // Vulkan objects and memory blocks that exist now
    };
    Statistics statistics() const;

private:
    struct State;
    std::unique_ptr<State> state;
};
