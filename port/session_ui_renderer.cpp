#include "session_ui_renderer.h"

#include "vulkan_recovery.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {
constexpr std::uint32_t vertexCode[] =
#include "session_ui_vert.inc"
    ;
constexpr std::uint32_t fragmentCode[] =
#include "session_ui_frag.inc"
    ;

// The flags of session_ui.frag's Style::texels.w.
constexpr std::uint32_t textured = 1, linearFilter = 2, repeated = 4, bgraOrder = 8, premultiplied = 16;

struct Vertex {
    float x, y, u, v;
    std::uint32_t tint; // bytes r, g, b, a
    std::uint32_t style;
};
static_assert(sizeof(Vertex) == 24);

struct Style {
    std::array<float, 4> multiply{1, 1, 1, 1}, add{};
    std::array<std::uint32_t, 4> texels{};
};
static_assert(sizeof(Style) == 48);

// One vkCmdDraw.
struct Batch {
    enum Kind { paint, writeMask, endMask, opaque } kind = paint;
    std::uint32_t source = 1, destination = 0; // glBlendFunc's
    std::uint32_t first = 0, count = 0;        // vertices
    std::uint32_t masks = 0;
};

VkBlendFactor blendFactor(std::uint32_t factor)
{
    switch (factor) {
    case 0: return VK_BLEND_FACTOR_ZERO;
    case 1: return VK_BLEND_FACTOR_ONE;
    case 0x300: return VK_BLEND_FACTOR_SRC_COLOR;
    case 0x301: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 0x302: return VK_BLEND_FACTOR_SRC_ALPHA;
    case 0x303: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 0x304: return VK_BLEND_FACTOR_ONE;  // GL_DST_ALPHA: the original's surface has no alpha
    case 0x305: return VK_BLEND_FACTOR_ZERO; // GL_ONE_MINUS_DST_ALPHA
    case 0x306: return VK_BLEND_FACTOR_DST_COLOR;
    case 0x307: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    default: throw std::runtime_error("The session's 2D renderer has no blend factor " + std::to_string(factor));
    }
}

VkFormat unormOf(VkFormat format)
{
    switch (format) {
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB: return VK_FORMAT_B8G8R8A8_UNORM;
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SRGB: return VK_FORMAT_R8G8B8A8_UNORM;
    default: throw std::logic_error("SessionUiRenderer::resize: format " + std::to_string(int(format)) +
                                    " is none of the window's.");
    }
}

#define SESSION_UI_DEVICE_CALLS(CALL) \
    CALL(vkCreateBuffer) CALL(vkDestroyBuffer) CALL(vkGetBufferMemoryRequirements) CALL(vkBindBufferMemory) \
    CALL(vkCreateImage) CALL(vkDestroyImage) CALL(vkGetImageMemoryRequirements) CALL(vkBindImageMemory) \
    CALL(vkCreateImageView) CALL(vkDestroyImageView) CALL(vkAllocateMemory) CALL(vkFreeMemory) CALL(vkMapMemory) \
    CALL(vkCreateRenderPass) CALL(vkDestroyRenderPass) CALL(vkCreateFramebuffer) CALL(vkDestroyFramebuffer) \
    CALL(vkCreateShaderModule) CALL(vkDestroyShaderModule) CALL(vkCreateDescriptorSetLayout) \
    CALL(vkDestroyDescriptorSetLayout) CALL(vkCreatePipelineLayout) CALL(vkDestroyPipelineLayout) \
    CALL(vkCreateGraphicsPipelines) CALL(vkDestroyPipeline) CALL(vkCreateDescriptorPool) CALL(vkDestroyDescriptorPool) \
    CALL(vkAllocateDescriptorSets) CALL(vkUpdateDescriptorSets) CALL(vkCmdPipelineBarrier) CALL(vkCmdCopyBuffer) \
    CALL(vkCmdCopyImageToBuffer) CALL(vkCmdBeginRenderPass) CALL(vkCmdEndRenderPass) CALL(vkCmdBindPipeline) \
    CALL(vkCmdBindDescriptorSets) CALL(vkCmdBindVertexBuffers) CALL(vkCmdPushConstants) CALL(vkCmdSetViewport) \
    CALL(vkCmdSetScissor) CALL(vkCmdSetStencilReference) CALL(vkCmdDraw)
#define SESSION_UI_INSTANCE_CALLS(CALL) \
    CALL(vkGetPhysicalDeviceMemoryProperties) CALL(vkGetPhysicalDeviceProperties) CALL(vkGetPhysicalDeviceFormatProperties)

struct Calls {
#define CALL(name) PFN_##name name = nullptr;
    SESSION_UI_DEVICE_CALLS(CALL)
    SESSION_UI_INSTANCE_CALLS(CALL)
#undef CALL
};
} // namespace

struct SessionUiRenderer::State {
    struct Buffer {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        void* mapped = nullptr;
    };
    // A texture's texels in the heap, in words.
    struct Stored {
        std::uint32_t first = 0, count = 0;
        std::uint64_t used = 0;     // the frame that last drew it
        std::uint64_t uploaded = 0; // the frame that copies it
    };

    Device device;
    Calls vk;
    VkPhysicalDeviceMemoryProperties memoryTypes{};
    VkDeviceSize heapLimit = 0;
    VkFormat stencilFormat = VK_FORMAT_UNDEFINED;
    std::int64_t objects = 0, memoryBlocks = 0;
    Statistics counts;

    VkShaderModule vertexShader = VK_NULL_HANDLE, fragmentShader = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorPool descriptors = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    Buffer heap, styles, vertices, staging, readback;

    // Of the picture's format.
    VkFormat format = VK_FORMAT_UNDEFINED, viewFormat = VK_FORMAT_UNDEFINED;
    std::array<VkRenderPass, 2> passes{}; // the picture is kept, cleared
    std::map<std::tuple<int, std::uint32_t, std::uint32_t>, VkPipeline> pipelines;
    // Of its size.
    VkExtent2D extent{};
    VkImage color = VK_NULL_HANDLE, stencil = VK_NULL_HANDLE;
    VkDeviceMemory colorMemory = VK_NULL_HANDLE, stencilMemory = VK_NULL_HANDLE;
    VkImageView colorView = VK_NULL_HANDLE, stencilView = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;

    // Of the frame.
    std::uint64_t frame = 1;
    std::map<std::uint64_t, Stored> stored; // by SessionUiTexture::identity
    std::vector<VkBufferCopy> copies;
    std::vector<Vertex> corners;
    std::vector<Style> fills;
    std::vector<Batch> batches;
    std::vector<std::size_t> layerBatches; // the first batch of each layer
    std::size_t snapshotCount = 0;

    // ---------------------------------------------------------------- objects
    std::uint32_t memoryType(std::uint32_t allowed, VkMemoryPropertyFlags wanted) const
    {
        for (std::uint32_t i = 0; i < memoryTypes.memoryTypeCount; ++i)
            if ((allowed & (1u << i)) && (memoryTypes.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
        return UINT32_MAX;
    }
    VkDeviceMemory allocate(const VkMemoryRequirements& needs, VkMemoryPropertyFlags wanted, VkMemoryPropertyFlags liked)
    {
        auto type = memoryType(needs.memoryTypeBits, wanted | liked);
        if (type == UINT32_MAX) type = memoryType(needs.memoryTypeBits, wanted);
        if (type == UINT32_MAX) throw std::runtime_error("No compatible Vulkan memory type.");
        VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        info.allocationSize = needs.size;
        info.memoryTypeIndex = type;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        checkVulkan(vk.vkAllocateMemory(device.device, &info, nullptr, &memory), "vkAllocateMemory");
        ++memoryBlocks;
        return memory;
    }
    template <class Handle, class Destroy> void drop(Handle& handle, Destroy destroy)
    {
        if (!handle) return;
        destroy(device.device, handle, nullptr);
        handle = VK_NULL_HANDLE;
        --objects;
    }
    void dropMemory(VkDeviceMemory& memory)
    {
        if (!memory) return;
        vk.vkFreeMemory(device.device, memory, nullptr);
        memory = VK_NULL_HANDLE;
        --memoryBlocks;
    }
    void drop(Buffer& buffer)
    {
        drop(buffer.buffer, vk.vkDestroyBuffer);
        dropMemory(buffer.memory);
        buffer = {};
    }
    // A buffer of at least `size` bytes; its old contents are gone when it had to grow. True when it is another buffer.
    bool reserve(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage, bool host, VkMemoryPropertyFlags liked = 0)
    {
        if (buffer.buffer && buffer.size >= size) return false;
        VkDeviceSize grown = std::max<VkDeviceSize>(buffer.size, 4096);
        while (grown < size) grown *= 2;
        drop(buffer);
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = grown;
        info.usage = usage;
        checkVulkan(vk.vkCreateBuffer(device.device, &info, nullptr, &buffer.buffer), "vkCreateBuffer");
        ++objects;
        VkMemoryRequirements needs{};
        vk.vkGetBufferMemoryRequirements(device.device, buffer.buffer, &needs);
        constexpr VkMemoryPropertyFlags visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        buffer.memory = allocate(needs, host ? visible : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, liked);
        checkVulkan(vk.vkBindBufferMemory(device.device, buffer.buffer, buffer.memory, 0), "vkBindBufferMemory");
        if (host)
            checkVulkan(vk.vkMapMemory(device.device, buffer.memory, 0, VK_WHOLE_SIZE, 0, &buffer.mapped), "vkMapMemory");
        buffer.size = grown;
        return true;
    }

    void create(const Device& given)
    {
        device = given;
        const auto load = [&](const char* name) {
            const auto address = device.getInstanceProc(device.instance, name);
            if (!address) throw std::runtime_error(std::string("Vulkan loader is missing ") + name);
            return address;
        };
#define CALL(name) vk.name = reinterpret_cast<PFN_##name>(load(#name));
        SESSION_UI_DEVICE_CALLS(CALL)
        SESSION_UI_INSTANCE_CALLS(CALL)
#undef CALL
        vk.vkGetPhysicalDeviceMemoryProperties(device.gpu, &memoryTypes);
        VkPhysicalDeviceProperties properties{};
        vk.vkGetPhysicalDeviceProperties(device.gpu, &properties);
        heapLimit = properties.limits.maxStorageBufferRange / 4 * 4;
        // Vulkan 1.0 (Required Format Support): one of the two with depth can always be used, S8 need not be.
        stencilFormat = VK_FORMAT_UNDEFINED;
        for (const auto candidate : {VK_FORMAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT}) {
            VkFormatProperties support{};
            vk.vkGetPhysicalDeviceFormatProperties(device.gpu, candidate, &support);
            if (!(support.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) continue;
            stencilFormat = candidate;
            break;
        }
        if (stencilFormat == VK_FORMAT_UNDEFINED) throw std::runtime_error("The Vulkan device has no stencil format.");

        const auto shader = [&](const std::uint32_t* code, std::size_t size) {
            VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            info.codeSize = size;
            info.pCode = code;
            VkShaderModule made = VK_NULL_HANDLE;
            checkVulkan(vk.vkCreateShaderModule(device.device, &info, nullptr, &made), "vkCreateShaderModule");
            ++objects;
            return made;
        };
        vertexShader = shader(vertexCode, sizeof vertexCode);
        fragmentShader = shader(fragmentCode, sizeof fragmentCode);

        std::array<VkDescriptorSetLayoutBinding, 2> bindings{};
        for (std::uint32_t i = 0; i < bindings.size(); ++i)
            bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        setInfo.bindingCount = std::uint32_t(bindings.size());
        setInfo.pBindings = bindings.data();
        checkVulkan(vk.vkCreateDescriptorSetLayout(device.device, &setInfo, nullptr, &setLayout),
                    "vkCreateDescriptorSetLayout");
        ++objects;
        const VkPushConstantRange constants{VK_SHADER_STAGE_VERTEX_BIT, 0, 2 * sizeof(float)};
        VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &setLayout;
        layoutInfo.pushConstantRangeCount = 1;
        layoutInfo.pPushConstantRanges = &constants;
        checkVulkan(vk.vkCreatePipelineLayout(device.device, &layoutInfo, nullptr, &layout), "vkCreatePipelineLayout");
        ++objects;
        const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &poolSize;
        checkVulkan(vk.vkCreateDescriptorPool(device.device, &poolInfo, nullptr, &descriptors), "vkCreateDescriptorPool");
        ++objects;
        VkDescriptorSetAllocateInfo setAllocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        setAllocation.descriptorPool = descriptors;
        setAllocation.descriptorSetCount = 1;
        setAllocation.pSetLayouts = &setLayout;
        checkVulkan(vk.vkAllocateDescriptorSets(device.device, &setAllocation, &set), "vkAllocateDescriptorSets");
    }

    void destroyPicture()
    {
        drop(framebuffer, vk.vkDestroyFramebuffer);
        drop(colorView, vk.vkDestroyImageView);
        drop(stencilView, vk.vkDestroyImageView);
        drop(color, vk.vkDestroyImage);
        drop(stencil, vk.vkDestroyImage);
        dropMemory(colorMemory);
        dropMemory(stencilMemory);
        extent = {};
    }
    void destroyFormat()
    {
        for (auto& [key, pipeline] : pipelines) drop(pipeline, vk.vkDestroyPipeline);
        pipelines.clear();
        for (auto& pass : passes) drop(pass, vk.vkDestroyRenderPass);
        format = viewFormat = VK_FORMAT_UNDEFINED;
    }
    void destroy()
    {
        if (!device.device) return;
        destroyPicture();
        destroyFormat();
        for (auto* buffer : {&heap, &styles, &vertices, &staging, &readback}) drop(*buffer);
        drop(descriptors, vk.vkDestroyDescriptorPool);
        set = VK_NULL_HANDLE;
        drop(layout, vk.vkDestroyPipelineLayout);
        drop(setLayout, vk.vkDestroyDescriptorSetLayout);
        drop(vertexShader, vk.vkDestroyShaderModule);
        drop(fragmentShader, vk.vkDestroyShaderModule);
        stored.clear();
        batches.clear();
        copies.clear();
        snapshotCount = 0;
        device = {};
    }

    void makePasses()
    {
        for (std::size_t clears = 0; clears < passes.size(); ++clears) {
            std::array<VkAttachmentDescription, 2> attachments{};
            attachments[0].format = viewFormat;
            attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
            attachments[0].loadOp = clears ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
            attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachments[0].initialLayout = clears ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachments[1].format = stencilFormat;
            attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
            attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; // no mask is open where a pass begins
            attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            const VkAttachmentReference colorReference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            const VkAttachmentReference stencilReference{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
            VkSubpassDescription subpass{};
            subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.colorAttachmentCount = 1;
            subpass.pColorAttachments = &colorReference;
            subpass.pDepthStencilAttachment = &stencilReference;
            constexpr VkPipelineStageFlags tests =
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            constexpr VkAccessFlags colorAccess = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            constexpr VkAccessFlags stencilAccess =
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            std::array<VkSubpassDependency, 2> dependencies{};
            // After what drew or copied the picture before (the 3D scene, a snapshot, the last frame's blit) ...
            dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
            dependencies[0].dstSubpass = 0;
            dependencies[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | tests | VK_PIPELINE_STAGE_TRANSFER_BIT;
            dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | tests;
            dependencies[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            dependencies[0].dstAccessMask = colorAccess | stencilAccess;
            // ... and before what reads it.
            dependencies[1].srcSubpass = 0;
            dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
            dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            dependencies[1].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
            dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            dependencies[1].dstAccessMask = colorAccess | VK_ACCESS_TRANSFER_READ_BIT;
            VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
            info.attachmentCount = std::uint32_t(attachments.size());
            info.pAttachments = attachments.data();
            info.subpassCount = 1;
            info.pSubpasses = &subpass;
            info.dependencyCount = std::uint32_t(dependencies.size());
            info.pDependencies = dependencies.data();
            checkVulkan(vk.vkCreateRenderPass(device.device, &info, nullptr, &passes[clears]), "vkCreateRenderPass");
            ++objects;
        }
    }

    void makeImage(VkFormat imageFormat, VkImageCreateFlags flags, VkImageUsageFlags usage, VkFormat view,
                   VkImageAspectFlags aspect, VkImage& image, VkDeviceMemory& memory, VkImageView& imageView)
    {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.flags = flags;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = imageFormat;
        info.extent = {extent.width, extent.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = usage;
        checkVulkan(vk.vkCreateImage(device.device, &info, nullptr, &image), "vkCreateImage");
        ++objects;
        VkMemoryRequirements needs{};
        vk.vkGetImageMemoryRequirements(device.device, image, &needs);
        memory = allocate(needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
        checkVulkan(vk.vkBindImageMemory(device.device, image, memory, 0), "vkBindImageMemory");
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = view;
        viewInfo.subresourceRange = {aspect, 0, 1, 0, 1};
        checkVulkan(vk.vkCreateImageView(device.device, &viewInfo, nullptr, &imageView), "vkCreateImageView");
        ++objects;
    }

    void resize(VkExtent2D size, VkFormat wanted)
    {
        if (!device.device) throw std::logic_error("SessionUiRenderer::resize without a device.");
        if (!size.width || !size.height) throw std::logic_error("SessionUiRenderer::resize: a picture without a pixel.");
        if (framebuffer && size.width == extent.width && size.height == extent.height && wanted == format) return;
        destroyPicture();
        if (wanted != format) {
            destroyFormat();
            viewFormat = unormOf(wanted);
            makePasses();
            format = wanted;
        }
        extent = size;
        makeImage(format, format == viewFormat ? 0 : VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT,
                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, viewFormat,
                  VK_IMAGE_ASPECT_COLOR_BIT, color, colorMemory, colorView);
        makeImage(stencilFormat, 0, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, stencilFormat,
                  stencilFormat == VK_FORMAT_S8_UINT ? VK_IMAGE_ASPECT_STENCIL_BIT
                                                     : VK_IMAGE_ASPECT_STENCIL_BIT | VK_IMAGE_ASPECT_DEPTH_BIT,
                  stencil, stencilMemory, stencilView);
        const std::array<VkImageView, 2> views{colorView, stencilView};
        VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        info.renderPass = passes[0];
        info.attachmentCount = std::uint32_t(views.size());
        info.pAttachments = views.data();
        info.width = extent.width;
        info.height = extent.height;
        info.layers = 1;
        checkVulkan(vk.vkCreateFramebuffer(device.device, &info, nullptr, &framebuffer), "vkCreateFramebuffer");
        ++objects;
    }

    VkPipeline pipeline(const Batch& batch)
    {
        auto& made = pipelines[{int(batch.kind), batch.source, batch.destination}];
        if (made) return made;
        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        for (auto& stage : stages) stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertexShader;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragmentShader;
        stages[0].pName = stages[1].pName = "main";
        const VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const std::array<VkVertexInputAttributeDescription, 4> attributes{{
            {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, x)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, u)},
            {2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(Vertex, tint)},
            {3, 0, VK_FORMAT_R32_UINT, offsetof(Vertex, style)},
        }};
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &binding;
        input.vertexAttributeDescriptionCount = std::uint32_t(attributes.size());
        input.pVertexAttributeDescriptions = attributes.data();
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        // A pixel's stencil value is the number of masks, from the outermost, that are set there.
        VkPipelineDepthStencilStateCreateInfo stencilState{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        stencilState.stencilTestEnable = batch.kind != Batch::opaque;
        stencilState.front.failOp = stencilState.front.depthFailOp = VK_STENCIL_OP_KEEP;
        stencilState.front.passOp = batch.kind == Batch::writeMask ? VK_STENCIL_OP_INCREMENT_AND_CLAMP
                                    : batch.kind == Batch::endMask ? VK_STENCIL_OP_REPLACE
                                                                   : VK_STENCIL_OP_KEEP;
        stencilState.front.compareOp = batch.kind == Batch::endMask ? VK_COMPARE_OP_LESS : VK_COMPARE_OP_EQUAL;
        stencilState.front.compareMask = stencilState.front.writeMask = 255;
        stencilState.back = stencilState.front;
        VkPipelineColorBlendAttachmentState blend{};
        blend.blendEnable = batch.kind == Batch::paint && !(batch.source == 1 && batch.destination == 0);
        blend.srcColorBlendFactor = blendFactor(batch.source);
        blend.dstColorBlendFactor = blendFactor(batch.destination);
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        // The picture's alpha is 1 (the first batch sees to it) and stays so.
        if (batch.kind == Batch::paint)
            blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        else if (batch.kind == Batch::opaque)
            blend.colorWriteMask = VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blending.attachmentCount = 1;
        blending.pAttachments = &blend;
        const std::array<VkDynamicState, 3> dynamic{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                                                    VK_DYNAMIC_STATE_STENCIL_REFERENCE};
        VkPipelineDynamicStateCreateInfo dynamics{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamics.dynamicStateCount = std::uint32_t(dynamic.size());
        dynamics.pDynamicStates = dynamic.data();
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.stageCount = std::uint32_t(stages.size());
        info.pStages = stages.data();
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &samples;
        info.pDepthStencilState = &stencilState;
        info.pColorBlendState = &blending;
        info.pDynamicState = &dynamics;
        info.layout = layout;
        info.renderPass = passes[0];
        checkVulkan(vk.vkCreateGraphicsPipelines(device.device, VK_NULL_HANDLE, 1, &info, nullptr, &made),
                    "vkCreateGraphicsPipelines");
        ++objects;
        return made;
    }

    // ---------------------------------------------------------------- the textures' heap
    // The first `count` free words, or UINT32_MAX.
    std::uint32_t freeWords(std::uint32_t count) const
    {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> taken;
        taken.reserve(stored.size());
        for (const auto& [identity, texture] : stored) taken.emplace_back(texture.first, texture.count);
        std::sort(taken.begin(), taken.end());
        std::uint64_t at = 0;
        for (const auto& [first, size] : taken) {
            if (first - at >= count) return std::uint32_t(at);
            at = std::uint64_t(first) + size;
        }
        return at + count <= heap.size / 4 ? std::uint32_t(at) : UINT32_MAX;
    }
    void store(const std::map<std::uint64_t, const SessionUiTexture*>& used)
    {
        const auto words = [](const SessionUiTexture& texture) { return std::uint64_t(texture.width) * texture.height; };
        std::uint64_t needed = 0;
        std::vector<std::pair<std::uint64_t, const SessionUiTexture*>> missing;
        for (const auto& [identity, texture] : used) {
            needed += words(*texture);
            if (const auto found = stored.find(identity); found != stored.end()) found->second.used = frame;
            else missing.emplace_back(identity, texture);
        }
        const auto place = [&](std::uint64_t identity, const SessionUiTexture& texture) {
            const auto count = std::uint32_t(words(texture));
            auto first = freeWords(count);
            while (first == UINT32_MAX) {
                auto oldest = stored.end();
                for (auto it = stored.begin(); it != stored.end(); ++it)
                    if (it->second.used != frame && (oldest == stored.end() || it->second.used < oldest->second.used))
                        oldest = it;
                if (oldest == stored.end()) return false;
                stored.erase(oldest);
                ++counts.evictions;
                first = freeWords(count);
            }
            stored[identity] = {first, count, frame, frame};
            return true;
        };
        bool fits = heap.buffer && needed <= heap.size / 4;
        for (std::size_t i = 0; fits && i < missing.size(); ++i) fits = place(missing[i].first, *missing[i].second);
        if (!fits) {
            // A larger heap, with what this frame draws and as much again.
            if (needed * 4 > heapLimit)
                throw std::runtime_error("The textures of one 2D frame (" + std::to_string(needed * 4) +
                                         " bytes) do not fit the graphics device's storage buffer.");
            counts.evictions += stored.size();
            stored.clear();
            constexpr VkDeviceSize least = 16u << 20;
            const auto wanted = std::min<VkDeviceSize>(std::max({least, heap.size * 2, needed * 8}), heapLimit);
            VkDeviceSize size = least;
            while (size < wanted) size *= 2;
            size = std::min(size, heapLimit);
            drop(heap);
            makeHeap(size);
            missing.assign(used.begin(), used.end());
            for (const auto& [identity, texture] : missing)
                if (!place(identity, *texture)) throw std::logic_error("SessionUiRenderer: a new texture heap is too small.");
        }
        VkDeviceSize bytes = 0;
        for (const auto& [identity, texture] : missing) bytes += words(*texture) * 4;
        copies.clear();
        if (!bytes) return;
        reserve(staging, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        VkDeviceSize at = 0;
        for (const auto& [identity, texture] : missing) {
            const auto size = words(*texture) * 4;
            std::memcpy(static_cast<unsigned char*>(staging.mapped) + at, texture->texels, std::size_t(size));
            copies.push_back({at, VkDeviceSize(stored.at(identity).first) * 4, size});
            at += size;
            ++counts.uploads;
        }
        counts.uploadedBytes += bytes;
    }
    void makeHeap(VkDeviceSize size)
    {
        // `reserve` doubles from 4096, so a limit that is no power of two is asked for as it is.
        heap.size = size;
        reserve(heap, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false);
        bound = false;
    }
    bool bound = false; // the descriptor set names the current buffers

    // ---------------------------------------------------------------- the list
    std::uint32_t styleOf(const Style& style)
    {
        if (fills.empty() || std::memcmp(&fills.back(), &style, sizeof style) != 0) fills.push_back(style);
        return std::uint32_t(fills.size() - 1);
    }
    void batch(Batch next, std::size_t from)
    {
        next.first = std::uint32_t(from);
        next.count = std::uint32_t(corners.size() - from);
        if (!next.count) return;
        const bool fresh = !layerBatches.empty() && layerBatches.back() == batches.size();
        if (!batches.empty() && !fresh) {
            auto& last = batches.back();
            if (last.kind == next.kind && last.kind != Batch::endMask && last.source == next.source &&
                last.destination == next.destination && last.masks == next.masks) {
                last.count += next.count;
                return;
            }
        }
        batches.push_back(next);
    }
    void rectangle(double left, double top, double right, double bottom, std::array<float, 4> u, std::array<float, 4> v,
                   std::uint32_t tint, std::uint32_t style)
    { // u and v at (left, top), (right, top), (left, bottom), (right, bottom)
        const std::array<Vertex, 4> p{{{float(left), float(top), u[0], v[0], tint, style},
                                       {float(right), float(top), u[1], v[1], tint, style},
                                       {float(left), float(bottom), u[2], v[2], tint, style},
                                       {float(right), float(bottom), u[3], v[3], tint, style}}};
        corners.insert(corners.end(), {p[0], p[1], p[2], p[1], p[3], p[2]});
    }
    static std::uint32_t flagsOf(const SessionUiTexture& texture)
    {
        return textured | (texture.linear ? linearFilter : 0) | (texture.repeat ? repeated : 0) | (texture.bgra ? bgraOrder : 0);
    }
    static SessionUiTexture textureOf(const Image& image)
    {
        return {image.bgra.data(), image.width, image.height, image.identity.value(), true, true, true, nullptr};
    }

    void add(const RetailDriver2DQuad& quad)
    {
        Style style;
        if (quad.texture) {
            const auto texture = textureOf(*quad.texture);
            style.texels = {stored.at(texture.identity).first, texture.width, texture.height, flagsOf(texture)};
        }
        const auto index = styleOf(style);
        const auto from = corners.size();
        // A place of the quad (its dest coordinates) in texels, through the driver's texture matrix.
        const auto texel = [&](double x, double y) -> std::array<float, 2> {
            if (!quad.texture) return {0, 0};
            auto at = retailDriver2DTexturePlace(quad, x, y);
            if (quad.textureMatrix != RetailSpriteGlobals::identity)
                at = retailTextureMatrixCoordinates(quad.textureMatrix, at[0], at[1]);
            return {float(at[0] * quad.texture->width), float(at[1] * quad.texture->height)};
        };
        const RetailDriver2DMapping map(quad, extent.width, extent.height);
        const auto& c = quad.corners;
        if (quad.wholePixels()) {
            // The pixels it covers, exactly: the rectangle's edges lie between pixels, and at each centre the interpolated
            // texel is the one that the original's edges give there.
            const auto cover = retailDriver2DCover(quad, extent.width, extent.height);
            if (cover[0] < cover[2] && cover[1] < cover[3]) {
                std::array<float, 4> u{}, v{};
                for (std::size_t i = 0; i < 4; ++i) {
                    const auto place = map.place(double(cover[i & 1 ? 2 : 0]), double(cover[i & 2 ? 3 : 1]));
                    const auto at = texel(place[0], place[1]);
                    u[i] = at[0];
                    v[i] = at[1];
                }
                rectangle(double(cover[0]), double(cover[1]), double(cover[2]), double(cover[3]), u, v, c[0].color, index);
            }
        } else {
            const auto window = retailDriver2DWindowCorners(quad, extent.width, extent.height);
            for (const std::size_t i : {0, 1, 2, 2, 1, 3}) { // the indices 0x410b18
                // The device moves a corner to its grid; the texel is the one of that place.
                const float x = SessionUiDraws::onGrid(float(window[i][0])), y = SessionUiDraws::onGrid(float(window[i][1]));
                const auto place = map.place(x, y);
                const auto at = texel(place[0], place[1]);
                corners.push_back({x, y, at[0], at[1], c[i].color, index});
            }
        }
        Batch next;
        using Material = RetailDriver2DQuad::Material;
        next.source = quad.material == Material::solid ? 1 : 0x302;
        next.destination = quad.material == Material::solid ? 0 : quad.material == Material::additive ? 1 : 0x303;
        batch(next, from);
    }

    void prepare(const SessionUiDraws& draws)
    {
        if (!framebuffer || draws.width() != extent.width || draws.height() != extent.height)
            throw std::logic_error("SessionUiRenderer::prepare: the list has another size than the picture.");
        if (draws.masks()) throw std::logic_error("SessionUiRenderer::prepare: the list ends inside a mask.");
        ++frame;
        std::map<std::uint64_t, const SessionUiTexture*> used;
        std::map<std::uint64_t, SessionUiTexture> quadTextures;
        const auto use = [&](const SessionUiTexture& texture) {
            if (!texture.texels || !texture.width || !texture.height)
                throw std::logic_error("SessionUiRenderer::prepare: a texture without a texel.");
            used.emplace(texture.identity, &texture);
        };
        for (const auto& quad : draws.quads())
            if (quad.texture) use(quadTextures.emplace(quad.texture->identity.value(), textureOf(*quad.texture)).first->second);
        for (const auto& draw : draws.triangleDraws())
            if (draw.fill.texture && !draw.writesMask) use(*draw.fill.texture);
        store(used);

        corners.clear();
        fills.clear();
        batches.clear();
        layerBatches.clear();
        const auto whole = [&](Batch::Kind kind, std::uint32_t masks) {
            const auto from = corners.size();
            rectangle(0, 0, extent.width, extent.height, {}, {}, 0xffffffffu, styleOf({}));
            Batch next;
            next.kind = kind;
            next.masks = masks;
            batch(next, from);
        };
        whole(Batch::opaque, 0);
        std::size_t layer = 0;
        for (std::size_t i = 0; i < draws.ops().size(); ++i) {
            for (; layer < draws.layers().size() && draws.layers()[layer].firstOp <= i; ++layer)
                layerBatches.push_back(batches.size());
            const auto& op = draws.ops()[i];
            if (op.kind == SessionUiDraws::Op::endMask) {
                whole(Batch::endMask, std::uint32_t(op.index));
                continue;
            }
            if (op.kind == SessionUiDraws::Op::quad) {
                add(draws.quads()[op.index]);
                continue;
            }
            const auto& draw = draws.triangleDraws()[op.index];
            if (!draw.count) continue;
            Style style;
            if (!draw.writesMask) {
                style.multiply = draw.fill.multiply;
                style.add = draw.fill.add;
                if (const auto& texture = draw.fill.texture)
                    style.texels = {stored.at(texture->identity).first, texture->width, texture->height, flagsOf(*texture)};
                if (draw.fill.premultiply) style.texels[3] |= premultiplied;
            }
            const auto index = styleOf(style);
            const auto from = corners.size();
            for (std::size_t at = draw.first; at < draw.first + draw.count; ++at) {
                const auto& point = draws.points()[at];
                corners.push_back({point.x, point.y, point.u, point.v, 0xffffffffu, index});
            }
            Batch next;
            next.kind = draw.writesMask ? Batch::writeMask : Batch::paint;
            if (!draw.writesMask) {
                next.source = draw.blend.source;
                next.destination = draw.blend.destination;
            }
            next.masks = draw.masks;
            batch(next, from);
        }
        for (; layer < draws.layers().size(); ++layer) layerBatches.push_back(batches.size());

        // At least one element: a descriptor names no empty buffer.
        if (!heap.buffer) makeHeap(16u << 20);
        if (reserve(styles, fills.size() * sizeof(Style), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) bound = false;
        reserve(vertices, corners.size() * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true);
        std::memcpy(styles.mapped, fills.data(), fills.size() * sizeof(Style));
        std::memcpy(vertices.mapped, corners.data(), corners.size() * sizeof(Vertex));
        if (!bound) {
            const std::array<VkDescriptorBufferInfo, 2> buffers{{{heap.buffer, 0, heap.size},
                                                                 {styles.buffer, 0, VK_WHOLE_SIZE}}};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = set;
            write.descriptorCount = std::uint32_t(buffers.size()); // goes on in binding 1
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = buffers.data();
            vk.vkUpdateDescriptorSets(device.device, 1, &write, 0, nullptr);
            bound = true;
        }
        for (const auto& each : batches) (void)pipeline(each); // so that `record` creates nothing
    }

    VkImageMemoryBarrier pictureBarrier(VkAccessFlags from, VkAccessFlags to, VkImageLayout before, VkImageLayout after) const
    {
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.srcAccessMask = from;
        barrier.dstAccessMask = to;
        barrier.oldLayout = before;
        barrier.newLayout = after;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = color;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        return barrier;
    }

    void record(VkCommandBuffer command, const SessionUiDraws& draws, Readback mode)
    {
        if (batches.empty()) throw std::logic_error("SessionUiRenderer::record without prepare.");
        const VkDeviceSize bytes = VkDeviceSize(extent.width) * extent.height * 4;
        const std::size_t wanted = mode == Readback::none ? 0 : mode == Readback::picture ? 1 : layerBatches.size() + 1;
        if (wanted)
            reserve(readback, bytes * wanted, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        snapshotCount = 0;
        if (!copies.empty()) {
            vk.vkCmdCopyBuffer(command, staging.buffer, heap.buffer, std::uint32_t(copies.size()), copies.data());
            VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.buffer = heap.buffer;
            barrier.size = VK_WHOLE_SIZE;
            vk.vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                                    nullptr, 1, &barrier, 0, nullptr);
        }

        bool clears = draws.clear().has_value();
        const auto pass = [&](std::size_t first, std::size_t last) {
            std::array<VkClearValue, 2> values{};
            if (clears)
                for (unsigned channel = 0; channel < 3; ++channel)
                    values[0].color.float32[channel] = float((*draws.clear() >> (16 - 8 * channel)) & 255u) / 255.f;
            values[0].color.float32[3] = 1;
            VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            begin.renderPass = passes[clears ? 1 : 0];
            begin.framebuffer = framebuffer;
            begin.renderArea = {{0, 0}, extent};
            begin.clearValueCount = std::uint32_t(values.size());
            begin.pClearValues = values.data();
            clears = false;
            vk.vkCmdBeginRenderPass(command, &begin, VK_SUBPASS_CONTENTS_INLINE);
            const VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
            vk.vkCmdSetViewport(command, 0, 1, &viewport);
            vk.vkCmdSetScissor(command, 0, 1, &begin.renderArea);
            vk.vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
            const VkDeviceSize offset = 0;
            vk.vkCmdBindVertexBuffers(command, 0, 1, &vertices.buffer, &offset);
            const std::array<float, 2> scale{2.f / float(extent.width), 2.f / float(extent.height)};
            vk.vkCmdPushConstants(command, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof scale, scale.data());
            VkPipeline current = VK_NULL_HANDLE;
            for (auto i = first; i < last; ++i) {
                const auto& each = batches[i];
                const auto wantedPipeline = pipeline(each);
                if (wantedPipeline != current)
                    vk.vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, current = wantedPipeline);
                vk.vkCmdSetStencilReference(command, VK_STENCIL_FACE_FRONT_AND_BACK, each.masks);
                vk.vkCmdDraw(command, each.count, 1, each.first, 0);
            }
            vk.vkCmdEndRenderPass(command);
        };
        // The picture goes to TRANSFER_SRC and, unless it is finished, back.
        const auto toSource = [&] {
            const auto barrier = pictureBarrier(VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                                                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            vk.vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0,
                                    nullptr, 0, nullptr, 1, &barrier);
        };
        const auto snapshot = [&] {
            VkBufferImageCopy region{};
            region.bufferOffset = bytes * snapshotCount++;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {extent.width, extent.height, 1};
            vk.vkCmdCopyImageToBuffer(command, color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);
        };
        if (mode == Readback::layers) {
            std::size_t first = 0;
            for (std::size_t i = 0; i <= layerBatches.size(); ++i) {
                const auto last = i < layerBatches.size() ? layerBatches[i] : batches.size();
                pass(first, last);
                first = last;
                toSource();
                snapshot();
                if (i == layerBatches.size()) break;
                const auto back = pictureBarrier(0, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                vk.vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                        0, 0, nullptr, 0, nullptr, 1, &back);
            }
        } else {
            pass(0, batches.size());
            toSource();
            if (mode == Readback::picture) snapshot();
        }
        if (snapshotCount) {
            VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
            host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            host.srcQueueFamilyIndex = host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            host.buffer = readback.buffer;
            host.size = VK_WHOLE_SIZE;
            vk.vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &host,
                                    0, nullptr);
        }
    }
};

SessionUiRenderer::SessionUiRenderer() : state(std::make_unique<State>()) {}
SessionUiRenderer::~SessionUiRenderer() { destroy(); }

void SessionUiRenderer::create(const Device& device)
{
    destroy();
    state->counts = {};
    state->create(device);
}
void SessionUiRenderer::destroy() noexcept { state->destroy(); }
void SessionUiRenderer::resize(VkExtent2D extent, VkFormat format) { state->resize(extent, format); }
void SessionUiRenderer::destroyPicture() noexcept
{
    if (state->device.device) state->destroyPicture();
}
VkImage SessionUiRenderer::picture() const { return state->color; }
VkImageView SessionUiRenderer::pictureView() const { return state->colorView; }
VkFormat SessionUiRenderer::viewFormat() const { return state->viewFormat; }
VkExtent2D SessionUiRenderer::extent() const { return state->extent; }
void SessionUiRenderer::prepare(const SessionUiDraws& draws) { state->prepare(draws); }
void SessionUiRenderer::record(VkCommandBuffer command, const SessionUiDraws& draws, Readback readback)
{
    state->record(command, draws, readback);
}
void SessionUiRenderer::finished(bool executed)
{
    state->copies.clear();
    state->batches.clear();
    if (executed) return;
    state->snapshotCount = 0;
    for (auto it = state->stored.begin(); it != state->stored.end();)
        it = it->second.uploaded == state->frame ? state->stored.erase(it) : std::next(it);
}
std::size_t SessionUiRenderer::snapshots() const { return state->snapshotCount; }
Image SessionUiRenderer::snapshot(std::size_t index) const
{
    if (index >= state->snapshotCount) throw std::logic_error("SessionUiRenderer::snapshot: none was read back.");
    const auto pixels = std::size_t(state->extent.width) * state->extent.height;
    Image out{state->extent.width, state->extent.height, std::vector<std::uint32_t>(pixels)};
    std::memcpy(out.bgra.data(), static_cast<const std::uint32_t*>(state->readback.mapped) + pixels * index, pixels * 4);
    const bool rgba = state->viewFormat == VK_FORMAT_R8G8B8A8_UNORM;
    for (auto& pixel : out.bgra) {
        if (rgba) pixel = (pixel & 0x0000ff00u) | ((pixel & 0x00ff0000u) >> 16) | ((pixel & 0xffu) << 16);
        pixel |= 0xff000000u;
    }
    return out;
}
SessionUiRenderer::Statistics SessionUiRenderer::statistics() const
{
    auto counts = state->counts;
    counts.textures = state->stored.size();
    counts.textureBytes = state->heap.size;
    counts.objects = std::uint64_t(state->objects);
    counts.memory = std::uint64_t(state->memoryBlocks);
    return counts;
}
