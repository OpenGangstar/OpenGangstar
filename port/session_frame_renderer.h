#pragma once

// The picture of the session on the graphics device, and the 3D scene in it.
#include "session_ui_compare.h"
#include "session_ui_renderer.h"
#include "world_host_boundary.h"
#include "world_material_pipelines.h"

class RetailWorldSession;

// OG-752 (HUD.md "The 2D layers on the graphics device"): the picture of the logo, the intro movie, the splash, the main menu,
// the loading screen (OG-755) and the retail session, which stays on the graphics device: the 3D
// scene (SessionFrameRenderer) and the 2D layers (SessionUiRenderer) are drawn into one image, which is copied to the window
// in the same submission. Nothing is read back, but for the run's own pictures (OPENGANGSTAR_FRAME_DUMP) and the comparison
// with the CPU reference (OPENGANGSTAR_UI_COMPARE).
// OG-740, OG-755: its size is the original's surface (sWindowWidth x sWindowHeight), which is the size of the display
// (nativeInit 0x2d144c, nativeResize 0x2d1420) and which setViewPort 0x2c636d's glViewport covers whole for the 3D scene and
// for every 2D layer. Here that is the window's client area (the swapchain's extent): 854 x 480 unless Windows or a test
// gives it another size. The device screen (569 x 320, retail_device_screen.h) is only the 2D layers' and the touch
// screen's coordinate system. The camera's aspect is still the device screen's, as the original's.
struct SessionPicture final : VulkanOwner {
    explicit SessionPicture(Vulkan& vk) : vk(vk) { vk.owners.push_back(this); }
    ~SessionPicture()
    {
        vk.owners.erase(std::find(vk.owners.begin(), vk.owners.end(), this));
        if (vk.device) VK_CALL(vkDeviceWaitIdle)(vk.device);
        ui.destroy();
        compare.report();
    }
    void releaseTargets() override {} // the picture is an image of its own
    void buildTargets() override
    {
        const auto size = vk.info.imageExtent;
        const auto now = ui.extent();
        if (now.width == size.width && now.height == size.height && format == vk.info.imageFormat) return;
        format = VK_FORMAT_UNDEFINED; // until it is made
        check(recoverable(vk, VulkanCall::createTargets, [] { return VK_SUCCESS; }), "Making the session's picture");
        ui.resize(size, vk.info.imageFormat);
        format = vk.info.imageFormat;
        ++generation;
    }
    void releaseDevice() override
    {
        ui.destroy();
        format = VK_FORMAT_UNDEFINED;
    }
    void rebuildDevice() override
    {
        ui.create({vk.get, vk.instance, vk.gpu, vk.device});
        buildTargets();
    }

    // Starts the frame's list of 2D draws, over what `clear` says (BGRA).
    SessionUiDraws& begin(uint32_t clear)
    {
        draws.begin(ui.extent().width, ui.extent().height, clear);
        return draws;
    }
    // Draws and shows the frame: `scene`, when there is one, records the 3D scene's pass into the picture instead of the
    // clear. `dump` names the picture for OPENGANGSTAR_FRAME_DUMP (none: it is not written).
    void show(const std::function<void(VkCommandBuffer)>& scene, const char* dump);

    Vulkan& vk;
    SessionUiRenderer ui;
    SessionUiDraws draws;
    SessionUiCompare compare;
    VkFormat format = VK_FORMAT_UNDEFINED; // the swapchain's that the picture was made for
    uint64_t generation = 0;               // counts the pictures that were made
    const bool dumps = std::getenv("OPENGANGSTAR_FRAME_DUMP") != nullptr;
};

// ---------------------------------------------------------------- OG-286b: the session's 3D frame
// Application::_Draw 0x2d4fe1's scene: what one CCustomSceneManager::drawAll
// 0x2d87a9 recorded on the session's video driver (world_host_boundary.h RetailVideoDriverState), taken within the
// frame that drew it and submitted in the driver's call order (RetailVideoDriverCall: the camera's
// setTransform(ETS_PROJECTION / ETS_VIEW), glDepthRangef, and each draw by its record list) through the city material
// renderer (CityMaterialPipelines: its pipelines per original material type, the
// material selection cityFragment / cityMaterialDescriptor and the BRES texture path). It renders offscreen at the
// surface's size, cleared as Application::_Draw clears (setClearColor(SColor(255, 0, 0, 0)), clearBuffers(3)), and the
// result is the frame the later _Draw layers (StateMachine::draw, the HUD, ScriptManager::draw, MenuManager::draw)
// paint on. The compiled batch vertices and the billboard mesh ranges come from CityStaticBatches' session-fed
// constructor over the session's step-4 objects (one CityDrawData built once per session).
// OG-286c: it consumes every record kind: the actor mesh / skin draws through the actor list's conversion
// (retailActorDrawListMesh / retailActorDrawListSkin) and the bullet traces as batched S3DVertex draws. A record it
// cannot place faithfully throws a std::logic_error naming the original function. Its brightness is 1: the original's
// fade and mission cover are 2D rectangles ScriptManager::draw 0x33fe71 paints over the scene later in _Draw (drawFade
// 0x33d2f5, Mission::draw 0x33620d; retail_script_manager_draw.h), not a 3D term (SCENE_MANAGER.md "OG-286c").
class SessionFrameRenderer final : public CityMaterialPipelines {
  public:
    SessionFrameRenderer(Vulkan& context, FileSystemBase& assets, RetailWorldSession& session, const SessionPicture& picture);
    ~SessionFrameRenderer();
    struct Result {
        bool drawn = false;
        uint64_t digest = 0;
        // OG-286c: the mesh records split by source (a skin's drawMeshBuffer is a mesh record too, OG-402).
        size_t actorParticleDraws = 0; // OG-663
        size_t batchDraws = 0, cityMeshDraws = 0, actorMeshDraws = 0, actorSkinDraws = 0, vertexDraws = 0,
               bulletTraceDraws = 0;
    };
    // Takes this frame's records and, when it has any, puts what `record` draws where the device reads it. Before the
    // frame's command buffer is begun: a texture that is drawn for the first time is uploaded with a submission of its own.
    Result prepare();
    // The pass that draws them into the picture: `prepare` drew something.
    void record(VkCommandBuffer into) const;
    // The picture was made again, with another size or format.
    void target();
    const RetailWorldSession& owner() const { return session; }
    // OG-536: one actor draw as it goes to the device, in the frame's order.
    struct ActorDraw {
        const RetailActorSceneNode* node = nullptr;
        std::string texture;
        CityMaterialMode mode = CityMaterialMode::solid;
        CityFragmentConstants fragment{};
        bool skin = false, particles = false;
    };
    std::function<void(const ActorDraw&)> actorDrawn; // set by a smoke only
    // OG-648: the GL state the driver's calls leave between frames, for the renderer of the next device.
    struct DriverState {
        const RetailWorldSession* owner = nullptr;
        float zNear = 0, zFar = 1;
        std::optional<RetailSceneMatrix> view, projection;
    };
    DriverState driverState() const { return {&session, zNear, zFar, view, projection}; }
    void restore(const DriverState& state)
    {
        zNear = state.zNear;
        zFar = state.zFar;
        view = state.view;
        projection = state.projection;
    }

  private:
    // OG-754: setBasicRenderStates 0x2c6661 culls back faces and tests the depth per SMaterial. Throws when the pipeline was
    // created with other states.
    VkPipeline materialPipeline(CityMaterialMode mode, const RetailMaterialState& material) const;
    struct Command {
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkDescriptorSet descriptor = VK_NULL_HANDLE;
        CityFragmentConstants fragment{};
        bool dynamicVertices = false; // vertices from `dynamic` (else `geometry`)
        bool wideIndices = false;     // u32 indices from `geometry` (else u16 from `dynamic`)
        // OG-286c: an actor draw: its vertices are this frame's actor CityVertex block (after the S3DVertex ones in
        // `dynamic`, vertexOffset relative to it) and its u32 indices the actor index block (after the u16 ones).
        bool actor = false;
        uint32_t firstIndex = 0, indexCount = 0;
        int32_t vertexOffset = 0;
        float zNear = 0, zFar = 1;
        size_t camera = 0;
    };
    void buffer(VkBuffer& handle, VkDeviceMemory& memory, VkDeviceSize size, VkBufferUsageFlags usage);
    std::string streamTextureName(uint32_t identity) const;
    std::string storedTextureName(const void* word) const;
    const CityTexture& texture(const std::string& name);
    void actorBinding(const CitySurface& surface);
    void reserveDriverSet();

    FileSystemBase& assets;
    RetailWorldSession& session;
    const SessionPicture& picture;
    uint64_t pictureGeneration = 0; // the one `frames` was made for
    VkFormat pipelineFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    // The frame that `prepare` made.
    std::vector<CityCameraMatrix> cameras;
    std::vector<Command> commands;
    VkDeviceSize dynamicVertexBytes = 0, actorIndexOffset = 0;
    RetailVideoDriverFog fog;
    WorldDrawData draw;
    std::unique_ptr<CityStaticBatches> batches;
    VkBuffer geometry = VK_NULL_HANDLE; // draw.vertices (posed in place) then draw.indices
    VkDeviceMemory geometryMemory = VK_NULL_HANDLE;
    CityVertex* vertices = nullptr;
    VkDeviceSize indexOffset = 0;
    VkBuffer dynamic = VK_NULL_HANDLE; // this frame's S3DVertex vertices, then u16 indices
    VkDeviceMemory dynamicMemory = VK_NULL_HANDLE;
    VkDeviceSize dynamicCapacity = 0;
    // OG-286c: the texture-matrix regions of the actor material bindings made at their first draw (one buffer each).
    std::vector<std::pair<VkBuffer, VkDeviceMemory>> actorMatrices;
    // OG-286c review: the texture pool's sets a driver record makes at its first use (texture, actorBinding) are
    // counted, so that a pool is never asked for more sets than it was made with (Vulkan 1.0: undefined behaviour,
    // not a reliable VK_ERROR_OUT_OF_POOL_MEMORY). A full pool is kept here (its sets stay bound to the textures and
    // bindings made from it) and a new one of driverTextureSets sets becomes `texturePool`.
    static constexpr uint32_t driverTextureSets = 256;
    uint32_t driverSetsLeft = 0;
    std::vector<VkDescriptorPool> fullTexturePools;
    // GL state the driver calls leave between frames: glDepthRangef (the OpenGL ES 1.1 initial 0, 1) and the
    // ETS_VIEW / ETS_PROJECTION matrices (unset until the camera's first render).
    float zNear = 0, zFar = 1;
    std::optional<RetailSceneMatrix> view, projection;
};

void dumpMenuImage(const Image& image, const char* name);
