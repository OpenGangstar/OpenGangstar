#include "session_frame_renderer.h"

#include "retail_actor_scene_draw.h"
#include "retail_visibility.h"
#include "world_session.h"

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

void SessionPicture::show(const std::function<void(VkCommandBuffer)>& scene, const char* dump)
{
    if (scene) draws.setClear(std::nullopt);
    ui.prepare(draws);
    const bool compares = compare.wanted(), dumped = dumps && dump;
    using Readback = SessionUiRenderer::Readback;
    const auto readback = compares || (dumped && scene) ? Readback::layers : dumped ? Readback::picture : Readback::none;
    const auto index = beginFrame(vk);
    if (!vk.imageAcquired) { // OG-648
        finishFrame(vk, index, VK_PIPELINE_STAGE_TRANSFER_BIT);
        ui.finished(false);
        return;
    }
    const auto command = vk.command;
    if (scene) scene(command);
    ui.record(command, draws, readback);

    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barrier.image = vk.images.at(index);
    VK_CALL(vkCmdPipelineBarrier)(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                                  nullptr, 1, &barrier);
    const auto size = ui.extent();
    VkImageCopy copy{};
    copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.extent = {size.width, size.height, 1};
    VK_CALL(vkCmdCopyImage)(command, ui.picture(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, barrier.image, barrier.newLayout, 1,
                            &copy);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = barrier.newLayout;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VK_CALL(vkCmdPipelineBarrier)(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0,
                                  nullptr, 1, &barrier);
    finishFrame(vk, index, VK_PIPELINE_STAGE_TRANSFER_BIT);
    ui.finished(vk.frameDrawn);
    if (!vk.frameDrawn) return;
    if (dumped) {
        if (scene) dumpMenuImage(ui.snapshot(0), (std::string(dump) + "_3d").c_str());
        dumpMenuImage(ui.snapshot(ui.snapshots() - 1), dump);
    }
    if (compares)
        compare.frame(ui, draws, [](const Image& picture, const std::string& name) {
            auto file = "ui_" + name;
            std::replace(file.begin(), file.end(), ' ', '_');
            dumpMenuImage(picture, file.c_str());
        });
}

namespace {
void sessionFrameDigest(uint64_t& h, const void* data, size_t size)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) h = (h ^ bytes[i]) * 0x100000001b3ull;
}

// The city.vert camera rows of the driver's ETS_VIEW / ETS_PROJECTION matrices: CCommonGLDriver's
// projection * view (CMatrix4 row vectors: clip = p * view * projection; setTransformState's product
// retailVisibilityRowProduct), as rows, with the GL window's y axis flipped into Vulkan's (cityCameraMatrix's
// convention: the projection's depth is buildProjectionMatrixPerspectiveFov 0x2566a9's 0..1 range).
// OG-286b review: the depth row is GL ES 1.1's, not Vulkan's. GL clips at -w <= z <= w and glDepthRangef(n, f) maps
// window depth to n + (f - n) * (z / w + 1) / 2; Vulkan clips at 0 <= z <= w and its viewport (minDepth n, maxDepth f)
// maps n + (f - n) * z / w. The row z' = (z + w) / 2 makes the two equal (both the clip volume and every depth value),
// so the per-draw viewport depth range is exactly the recorded glDepthRangef.
CityCameraMatrix sessionFrameCamera(const RetailSceneMatrix& view, const RetailSceneMatrix& projection)
{
    const auto m = retailVisibilityRowProduct(projection, view);
    CityCameraMatrix rows{};
    for (size_t j = 0; j < 4; ++j)
        rows[j] = {m[j], m[4 + j], m[8 + j], m[12 + j]};
    for (auto& value : rows[1]) value = -value;
    for (size_t k = 0; k < 4; ++k) rows[2][k] = 0.5f * (rows[2][k] + rows[3][k]);
    return rows;
}
}

SessionFrameRenderer::SessionFrameRenderer(Vulkan& context, FileSystemBase& files, RetailWorldSession& owner,
                                           const SessionPicture& picture)
    : CityMaterialPipelines(context), assets(files), session(owner), picture(picture)
{
    auto& vk = context;
    auto& boundary = session.boundary();
    fog = boundary.driver().fog;
    if (!fog.set)
        throw std::logic_error("CCustomSceneManager::drawAll 0x2d87a9's draws before GS3DStuff::load step 12's "
                               "CCommonGLDriver::setFog 0x2c54d1: the city pipelines have no fog state.");
    auto* city = session.city();
    auto* world = session.visibilityWorld();
    auto* stream = session.batchStream();
    auto* grid = session.batchGrid();
    auto* tree = session.octTree();
    if (!city || !world || !stream || !grid || !tree)
        throw std::logic_error("CCustomSceneManager::drawAll 0x2d87a9's draws before GS3DStuff::load step 4's "
                               "compileBatch 0x2d94c5 (the session's batch grid, stream and octree).");
    // The compiled batches' vertices and surfaces and the billboard mesh ranges (CityStaticBatches::build).
    batches = std::make_unique<CityStaticBatches>(*city, *world, *stream, *grid, *tree, draw);
    for (size_t i = batches->firstSurface(); i < batches->endSurface(); ++i) reserveCityMaterial(*this, draw.surfaces[i]);
    // OG-758: the CustomSkyBoxSceneNode constructor 0x2f96e9 changed the wrap modes of the sky's texture.
    // It runs in load step 7, before the setFog checked above.
    const auto* sky = boundary.driver().textures.texture(session.host().skyBoxTexture());
    if (!sky) throw std::logic_error("CCustomSceneManager::drawAll 0x2d87a9's draws without the sky's texture (GS3DStuff::load step 7).");
    auto& skyParameters = textureParameters[sky->name];
    skyParameters.wrapS = session.host().skyTextureState().parameter38;
    skyParameters.wrapT = session.host().skyTextureState().parameter39;
    // Room for the textures only a driver record names (the sky box's and the sun glow's, ensured at first use; OG-286c:
    // the actor materials' textures and texture-matrix bindings and the bullet trace's NULL texture). The actor
    // materials a session draws are open-ended (every actor scene it loads), so reserveDriverSet adds a pool of
    // driverTextureSets sets each time one fills.
    prepareCityMaterialTextures(*this, assets, driverTextureSets);
    driverSetsLeft = driverTextureSets;

    target();

    // The static geometry: every vertex CityStaticBatches appended (the billboard ranges are posed per draw), then
    // the billboard surfaces' u32 indices. Host visible: the poses are written in place before each submission.
    const auto vertexBytes = draw.vertices.size() * sizeof(CityVertex);
    indexOffset = vertexBytes;
    buffer(geometry, geometryMemory, std::max<VkDeviceSize>(vertexBytes + draw.indices.size() * sizeof(uint32_t), 4),
           VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    void* mapped = nullptr;
    check(VK_CALL(vkMapMemory)(vk.device, geometryMemory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory (session frame)");
    std::memcpy(mapped, draw.vertices.data(), vertexBytes);
    std::memcpy(static_cast<char*>(mapped) + vertexBytes, draw.indices.data(), draw.indices.size() * sizeof(uint32_t));
    vertices = static_cast<CityVertex*>(mapped);
}

SessionFrameRenderer::~SessionFrameRenderer()
{
    auto& vk = context;
    VK_CALL(vkDeviceWaitIdle)(vk.device);
    if (geometryMemory && vertices) VK_CALL(vkUnmapMemory)(vk.device, geometryMemory);
    for (auto [handle, memory] : {std::pair{geometry, geometryMemory}, std::pair{dynamic, dynamicMemory}}) {
        if (handle) VK_CALL(vkDestroyBuffer)(vk.device, handle, nullptr);
        if (memory) VK_CALL(vkFreeMemory)(vk.device, memory, nullptr);
    }
    for (auto [handle, memory] : actorMatrices) {
        VK_CALL(vkDestroyBuffer)(vk.device, handle, nullptr);
        VK_CALL(vkFreeMemory)(vk.device, memory, nullptr);
    }
    // The current texturePool is CityMaterialPipelines'.
    for (auto pool : fullTexturePools) VK_CALL(vkDestroyDescriptorPool)(vk.device, pool, nullptr);
}

void SessionFrameRenderer::target()
{
    if (pictureGeneration == picture.generation) return;
    releaseCityTargets(*this); // the device is idle
    extent = picture.ui.extent();
    prepareCityTargets(*this, picture.ui.viewFormat(), extent, {picture.ui.picture()}, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    // The pipelines are compatible with every render pass of the format, and take the size with each frame.
    if (pipelineFormat != targetFormat) {
        releaseCityPipelines(*this);
        CityPipelineOptions options;
        options.fog = &fog;
        options.sky = true;
        options.dynamicViewport = true;
        options.vehicleExterior = true; // OG-651: the culled pipelines (materialPipelines[type][1], a trail's type 25)
        options.withoutDepthTest = true;
        prepareCityPipeline(*this, extent, options);
        // Few places draw without the depth test, so every pipeline is checked here.
        for (uint32_t type = 0; type < materialPipelines.size(); ++type) {
            const auto mode = static_cast<CityMaterialMode>(type);
            if (!cityMaterialModeSupported(mode)) continue;
            for (const uint32_t off : {0u, 0x200u, 0x80u, 0x280u}) {
                if ((off & 0x80u) && !cityMaterialTransparent(mode)) continue;
                RetailMaterialState material;
                material.flags &= ~off;
                materialPipeline(mode, material);
            }
        }
        pipelineFormat = targetFormat;
    }
    pictureGeneration = picture.generation;
}

void SessionFrameRenderer::buffer(VkBuffer& handle, VkDeviceMemory& memory, VkDeviceSize size, VkBufferUsageFlags usage)
{
    auto& vk = context;
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    check(VK_CALL(vkCreateBuffer)(vk.device, &info, nullptr, &handle), "vkCreateBuffer (session frame)");
    VkMemoryRequirements requirements{};
    VK_CALL(vkGetBufferMemoryRequirements)(vk.device, handle, &requirements);
    constexpr VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    memory = allocate(vk, requirements, host);
    check(VK_CALL(vkBindBufferMemory)(vk.device, handle, memory, 0), "vkBindBufferMemory (session frame)");
}

// A compile-stream texture identity (retailBatchCityTextureIdentity: the stream's table, then the session boundary's
// extension) as its name; 0 is NULL (the empty name: the neutral texel).
std::string SessionFrameRenderer::streamTextureName(uint32_t identity) const
{
    if (!identity) return {};
    const auto& stream = *session.batchStream();
    const auto& extension = session.boundary().cityTextureExtensionNames();
    const auto index = (identity - 0x0A000000u) / 0x40u;
    if (identity < 0x0A000000u || (identity - 0x0A000000u) % 0x40u || index >= stream.textures.size() + extension.size())
        throw std::logic_error("A city SMaterial texture identity " + std::to_string(identity) +
                               " that is neither the compile stream's nor the session boundary's.");
    return index < stream.textures.size() ? stream.textures[index] : extension[index - stream.textures.size()];
}

// The word a SMaterial::setTexture stored on an actor's material, one of the driver's records, as its name; NULL is empty.
// findTexture 0x2b852d gives one ITexture per file, so "./car_texture.tga" is the car BRES files' own car_texture.tga.
std::string SessionFrameRenderer::storedTextureName(const void* word) const
{
    if (!word) return {};
    const auto& loaded = session.boundary().driver().textures;
    for (uint64_t id = 1; id <= loaded.size(); ++id)
        if (const auto* record = loaded.texture(id); record == word)
            return record->name.rfind("./", 0) == 0 ? record->name.substr(2) : record->name;
    throw std::logic_error("SMaterial::setTexture 0x21d7e5 stored a texture that is not one of the video driver's records.");
}

// A material texture by name, loaded through the city texture path at its first use (the driver records' textures).
const CityTexture& SessionFrameRenderer::texture(const std::string& name)
{
    auto [found, added] = textures.try_emplace(name);
    if (added) {
        try {
            reserveDriverSet();
            loadCityMaterialTexture(*this, assets, name, found->second);
        } catch (...) {
            textures.erase(found);
            throw;
        }
    }
    return found->second;
}

// OG-286c: an actor surface's textures and, when it has a second texture or texture matrices, its texture-matrix
// binding (cityMaterialDescriptor's lookup), made at its first draw: the actor materials are the scenes' live
// RetailActorMaterial words (GS3DStuff::SetMaterialType and the controllers change them), so they cannot be reserved
// when the frame is built as the session-fed city surfaces are.
void SessionFrameRenderer::actorBinding(const CitySurface& surface)
{
    auto& vk = context;
    const auto key = cityTextureBinding(surface);
    texture(surface.texture);
    if (!std::get<1>(key).empty()) texture(std::get<1>(key));
    if ((std::get<1>(key).empty() && std::get<2>(key) == cityIdentityTextureTransform &&
         std::get<3>(key) == cityIdentityTextureTransform) || materialBindings.count(key))
        return;
    VkBuffer matrices = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    buffer(matrices, memory, sizeof(CityUvConstants), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    actorMatrices.push_back({matrices, memory});
    const auto data = cityUvConstants(std::get<2>(key), std::get<3>(key));
    void* mapped = nullptr;
    check(VK_CALL(vkMapMemory)(vk.device, memory, 0, sizeof data, 0, &mapped), "vkMapMemory (actor texture matrices)");
    std::memcpy(mapped, &data, sizeof data);
    VK_CALL(vkUnmapMemory)(vk.device, memory);
    CityMaterialPipelines::Binding binding;
    reserveDriverSet();
    writeCityMaterialBinding(*this, key, binding, matrices);
    materialBindings.emplace(key, binding);
}

// OG-286c review: one set of a driver-time allocation from `texturePool` (see driverSetsLeft).
void SessionFrameRenderer::reserveDriverSet()
{
    if (!driverSetsLeft) {
        const auto next = createCityTexturePool(context, driverTextureSets);
        fullTexturePools.push_back(texturePool);
        texturePool = next;
        driverSetsLeft = driverTextureSets;
    }
    --driverSetsLeft;
}

VkPipeline SessionFrameRenderer::materialPipeline(CityMaterialMode mode, const RetailMaterialState& material) const
{
    const bool blended = cityMaterialTransparent(mode), culls = material.cullsBackFaces(), tests = material.testsDepth();
    const auto which = [&] {
        return "original material mode " + std::to_string(static_cast<uint32_t>(mode)) + " with the flags " + std::to_string(material.flags);
    };
    const auto pipeline = materialPipelines.at(static_cast<size_t>(mode)).at(material.pipelineVariant(blended));
    if (!pipeline) throw std::runtime_error("Missing native pipeline for " + which());
    const std::array<uint32_t, 5> wanted{uint32_t(culls ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE), VK_FRONT_FACE_COUNTER_CLOCKWISE,
                                         tests, tests && !blended, uint32_t(tests ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_NEVER)};
    if (!std::equal(wanted.begin(), wanted.end(), pipelineStates.at(pipeline).begin()))
        throw std::logic_error("setBasicRenderStates 0x2c6661: the native pipeline has other states than " + which());
    return pipeline;
}

SessionFrameRenderer::Result SessionFrameRenderer::prepare()
{
    auto& vk = context;
    auto& boundary = session.boundary();
    // The lifetime rule (SCENE_MANAGER.md "OG-397"): every record list is taken in the frame that drew it.
    const auto calls = boundary.takeDriverCalls();
    const auto batchDraws = boundary.takeBatchDraws();
    const auto vertexDraws = boundary.takeVertexDraws();
    const auto meshDraws = boundary.takeMeshDraws();
    const auto bulletDraws = boundary.takeBulletTraceDraws();
    Result result;
    result.batchDraws = batchDraws.size();
    for (const auto& record : meshDraws) {
        using Source = RetailVideoDriverMeshDraw::Source;
        ++(record.source == Source::cityMesh ? result.cityMeshDraws
           : record.source == Source::actorMesh ? result.actorMeshDraws
           : record.source == Source::actorParticles ? result.actorParticleDraws : result.actorSkinDraws);
    }
    result.vertexDraws = vertexDraws.size();
    result.bulletTraceDraws = bulletDraws.size();
    if (calls.empty() && batchDraws.empty() && vertexDraws.empty() && meshDraws.empty() && bulletDraws.empty())
        return result;
    if (pictureGeneration != picture.generation)
        throw std::logic_error("Application::_Draw 0x2d4fe1: the picture changed under the 3D frame.");
    const auto& driverFog = boundary.driver().fog;
    if (driverFog.glMode != fog.glMode || driverFog.glStart != fog.glStart || driverFog.glEnd != fog.glEnd ||
        driverFog.glColor != fog.glColor)
        throw std::logic_error("CCommonGLDriver::setFog 0x2c54d1 changed the GL fog after the 3D frame's "
                               "pipelines were built (their fog constants are GS3DStuff::load step 12's).");

    // Each record list in call order: the i-th call of a kind names the i-th record of its list.
    std::array<uint32_t, 4> next{};
    const auto expect = [&](RetailVideoDriverCall::Kind kind, uint32_t index, size_t size, const char* list) {
        auto& counter = next.at(static_cast<size_t>(kind));
        if (index != counter || index >= size)
            throw std::logic_error(std::string("RetailVideoDriverState::callOrder does not index the ") + list +
                                   " taken in the same frame (the 3D frame's submission order).");
        ++counter;
    };
    cameras.clear();
    commands.clear();
    std::vector<CityVertex> dynamicVertices;
    std::vector<uint16_t> dynamicIndices;
    std::map<uint32_t, RetailSceneMatrix> posed;  // billboard mesh node -> its world this frame
    std::vector<std::pair<uint32_t, uint32_t>> posedRanges;
    // OG-286c: the batched drawVertexPrimitiveList draws (the sun glow's, the bullet traces') not yet submitted by a
    // flush, in call order. CCommonGLDriver::setCurrentMaterial 0x2c7ff1 flushes when SMaterial::matches fails, and
    // matching draws share one batch, so either way they reach the screen in call order under the camera and depth
    // range of their flush (setTransform's VIEW / PROJECTION cases and setDepthRange flush first).
    std::vector<std::pair<RetailVideoDriverCall::Kind, size_t>> pendingBatch;
    // OG-286c: this frame's actor draws (retailActorDrawListMesh / retailActorDrawListSkin, the actor list's one
    // conversion): world-space CityVertex streams and u32 indices relative to them.
    RetailActorDrawList actorDraws;
    const auto* actorRenderers = boundary.sceneManager().materialRenderers();
    uint64_t digest = 0xcbf29ce484222325ull;
    const auto camera = [&]() -> size_t {
        if (!view || !projection)
            throw std::logic_error("CCustomSceneManager::drawAll 0x2d87a9: a draw before CCameraSceneNode::render "
                                   "0x256324's setTransform(ETS_PROJECTION / ETS_VIEW) on the session's driver.");
        auto rows = sessionFrameCamera(*view, *projection);
        if (cameras.empty() || cameras.back() != rows) cameras.push_back(rows);
        return cameras.size() - 1;
    };
    const auto pipelineFor = [&](const CitySurface& surface) {
        if (!surface.material) throw std::logic_error("setBasicRenderStates 0x2c6661: a session draw without its SMaterial.");
        return materialPipeline(surface.materialMode, *surface.material);
    };
    const auto bindMaterial = [&](Command& command, const CitySurface& surface) {
        // A surface with a second texture or texture matrices needs its reserved binding (the uniform region).
        const auto key = cityTextureBinding(surface);
        if ((!std::get<1>(key).empty() || std::get<2>(key) != cityIdentityTextureTransform ||
             std::get<3>(key) != cityIdentityTextureTransform) && !materialBindings.count(key))
            throw std::logic_error("An SMaterial's texture layer / matrix binding was not reserved by the "
                                   "session-fed CityStaticBatches surfaces.");
        texture(surface.texture);
        if (!std::get<1>(key).empty()) texture(std::get<1>(key));
        command.fragment = cityFragment(surface, 1.f);
        command.descriptor = cityMaterialDescriptor(*this, surface, command.fragment);
    };
    const auto place = [&](Command command, uint8_t kind) {
        command.zNear = zNear;
        command.zFar = zFar;
        command.camera = camera();
        // OG-286b review: the command's state goes into the digest where it is submitted (below), so that the digest
        // covers the submission order and the values actually given to Vulkan.
        sessionFrameDigest(digest, &kind, 1);
        commands.push_back(command);
    };
    // A vertex draw as drawVertexPrimitiveList's arguments: the world transform applied (the sky's too), u16 indices relative to the frame's dynamic vertices.
    const auto vertexCommand = [&](const RetailVideoDriverVertexDraw& record, const CitySurface& surface,
                                   VkPipeline pipeline, bool sky) {
        if (record.indices.size() != size_t(record.primitiveCount) * 3)
            throw std::logic_error("drawVertexPrimitiveList 0x2c90f5: an EPT_TRIANGLES record whose index count is not "
                                   "3 * its primitive count.");
        Command command;
        command.pipeline = pipeline;
        texture(surface.texture);
        if (sky) {
            command.fragment = citySkyFragment(textures.at(surface.texture), surface, 1.f);
            command.descriptor = textures.at(surface.texture).descriptor;
        } else {
            bindMaterial(command, surface);
        }
        command.dynamicVertices = true;
        command.vertexOffset = static_cast<int32_t>(dynamicVertices.size());
        command.firstIndex = static_cast<uint32_t>(dynamicIndices.size());
        command.indexCount = static_cast<uint32_t>(record.indices.size());
        const auto& m = record.world;
        for (const auto& source : record.vertices) {
            const auto& p = source.position;
            const std::array<float, 3> position{m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12],
                                                m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
                                                m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
            dynamicVertices.push_back(citySkyVertex(source, position));
        }
        for (const auto index : record.indices) {
            if (index >= record.vertices.size())
                throw std::logic_error("drawVertexPrimitiveList 0x2c90f5: an index past the record's vertices.");
            dynamicIndices.push_back(index);
        }
        sessionFrameDigest(digest, dynamicVertices.data() + command.vertexOffset,
                           record.vertices.size() * sizeof(CityVertex));
        sessionFrameDigest(digest, record.indices.data(), record.indices.size() * sizeof(uint16_t));
        return command;
    };
    // A driver texture identity (RetailVideoDriverTextures: the sky box's and the sun glow's getTexture) as the name
    // the city texture path loads; 0 is NULL (the neutral texel).
    const auto textureNameOf = [&](std::uint64_t identity) -> std::string {
        if (!identity) return {};
        const auto* entry = boundary.driver().textures.texture(identity);
        if (!entry)
            throw std::logic_error("setMaterial (vt+0x44) with a texture the session's driver does not hold.");
        return entry->name;
    };
    const auto submitGlow = [&](const RetailVideoDriverVertexDraw& record) {
        // CBillboardSceneNode::render 0x252759's SMaterial (+0x16c): step 8's setMaterialType(13) trans_add.
        if (record.material.type != static_cast<uint32_t>(CityMaterialMode::additive))
            throw std::logic_error("CBillboardSceneNode::render 0x252759: a sun glow SMaterial of type " +
                                   std::to_string(record.material.type) + " (the frame has the type-13 "
                                   "trans_add pipeline only).");
        CitySurface surface{};
        surface.texture = textureNameOf(record.material.textures[0]);
        surface.materialMode = CityMaterialMode::additive;
        surface.material = record.material.state;
        surface.primaryStreamPresent = true; // S3DVertex color, EVT_STANDARD
        place(vertexCommand(record, surface, sunGlowPipeline, false), 3);
    };
    // OG-286c: BulletTraceManager::render 0x2f09c5's drawVertexPrimitiveList(vertices, vertexCount, indices,
    // primitiveCount, EVT_STANDARD, EPT_TRIANGLES, EIT_16BIT) under setMaterial(BulletTraceManager() 0x2f0f89's SMaterial)
    // and setTransform(ETS_WORLD, identity) (RetailBulletTraceDraw). OG-431: the record's checks and its S3DVertex draw are
    // retailBulletTraceVertexDraw's (world_host_boundary.h).
    const auto submitBulletTrace = [&](const RetailBulletTraceDraw& record) {
        const auto draw = retailBulletTraceVertexDraw(record);
        CitySurface surface{};
        surface.texture = textureNameOf(record.material.textures[0]);
        surface.materialMode = CityMaterialMode::additive;
        surface.material = record.material.state;
        surface.primaryStreamPresent = true; // S3DVertex color, EVT_STANDARD
        place(vertexCommand(draw, surface, pipelineFor(surface), false), 6);
    };
    // OG-651: a trail's CMeshSceneNode::render 0x25a551 (retailTrailVertexDraw checked type 25 and flags 0x285): the
    // type-25 pipeline with GL_BACK culling, depth tested and unwritten. drawMeshBuffer batches as the glow's draw does.
    const auto submitTrail = [&](const RetailVideoDriverVertexDraw& record) {
        CitySurface surface{};
        surface.texture = textureNameOf(record.material.textures[0]);
        surface.materialMode = CityMaterialMode::textureVertexAlpha;
        surface.material = record.material.state;
        surface.primaryStreamPresent = true; // S3DVertex color, EVT_STANDARD
        place(vertexCommand(record, surface, pipelineFor(surface), false), 8);
    };
    // CCommonGLDriver::flush 0x2c5fa1: the batched draws, in call order.
    const auto flushPendingBatch = [&] {
        const auto batch = std::move(pendingBatch);
        pendingBatch.clear();
        for (const auto& [kind, index] : batch) {
            if (kind == RetailVideoDriverCall::Kind::vertexDraw)
                vertexDraws[index].source == RetailVideoDriverVertexDraw::Source::trail
                    ? submitTrail(vertexDraws[index]) : submitGlow(vertexDraws[index]);
            else submitBulletTrace(bulletDraws[index]);
        }
    };
    for (const auto& call : calls) {
        using Kind = RetailVideoDriverCall::Kind;
        switch (call.kind) {
        // OG-286b review: CCommonGLDriver::setTransform 0x2c7688's ETS_VIEW (0x2c771a) and ETS_PROJECTION (0x2c7764)
        // cases call flush (vt+0x1d8) before storing the matrix (ETS_WORLD's, 0x2c773e, does not): a batched glow is
        // submitted under the camera it was drawn with.
        case Kind::projection:
            flushPendingBatch();
            projection = call.matrix;
            break;
        case Kind::view:
            flushPendingBatch();
            view = call.matrix;
            break;
        case Kind::depthRange:
            // CCommonGLDriver::setDepthRange 0x2c50d9: the flush (a batched draw is submitted first), then the range.
            flushPendingBatch();
            zNear = call.zNear;
            zFar = call.zFar;
            break;
        case Kind::batchDraw: {
            expect(call.kind, call.index, batchDraws.size(), "batch draws");
            // IBatchSceneNode::render 0x2b7975's setOption(0x80, false) flushed before its renderBatch draws.
            flushPendingBatch();
            const auto& record = batchDraws[call.index];
            const auto& node = boundary.batchGridNode();
            if (!node || node->absolute != retailSceneIdentity)
                throw std::logic_error("IBatchSceneNode::render 0x2b7998 setTransform(ETS_WORLD, +0x24): the compiled "
                                       "batch vertices are world space; a grid node +0x24 other than the identity is "
                                       "not modelled.");
            const auto& batchList = batches->batches();
            if (record.batch >= batchList.size())
                throw std::logic_error("IBatchSceneNode::renderBatch 0x2b7825: a batch past the session grid's.");
            const auto& batch = batchList[record.batch];
            const auto& surface = draw.surfaces.at(batch.surface);
            if (record.material.type != static_cast<uint32_t>(surface.materialMode) ||
                streamTextureName(record.material.texture[0]) != surface.texture)
                throw std::logic_error("IBatchSceneNode::renderBatch 0x2b78ac: the batch draw's SMaterial is not its "
                                       "compiled buffer's.");
            Command command;
            command.pipeline = pipelineFor(surface);
            bindMaterial(command, surface);
            command.vertexOffset = static_cast<int32_t>(batch.firstVertex);
            command.firstIndex = static_cast<uint32_t>(dynamicIndices.size());
            command.indexCount = static_cast<uint32_t>(record.indices.size());
            dynamicIndices.insert(dynamicIndices.end(), record.indices.begin(), record.indices.end());
            sessionFrameDigest(digest, &record.batch, sizeof record.batch);
            sessionFrameDigest(digest, record.indices.data(), record.indices.size() * sizeof(uint16_t));
            if (command.indexCount) place(command, 0);
            break;
        }
        case Kind::meshDraw: {
            expect(call.kind, call.index, meshDraws.size(), "mesh draws");
            const auto& record = meshDraws[call.index];
            // OG-286c: CCommonGLDriver::drawMeshBuffer 0x2c58f1 (+0x544, the compile recorder, is NULL outside
            // compileBatch): getBufferLink (vt+0x1fc, CNullDriver 0x2bf9b9) answers NULL, because
            // isHardwareBufferRecommend 0x2bf8e1 reads the buffer's mapping hints (vt+0x6c / vt+0x70) and a
            // CColladaMeshBuffer's are the ctor's EHM_NEVER (0x2a1b69 stores 0 at +0x108 / +0x10c, 0x2a1c44..0x2a1c4e;
            // CMeshBufferProxy 0x2a20c1 / 0x2a20d1 forward to its source; the game never calls setHardwareMappingHint).
            // So it draws through drawVertexPrimitiveList vt+0xa8 (0x2c90f5) with the buffer's arrays: with option 0x80
            // set, a batchable draw appends to the batch after the pending ones (setCurrentMaterial 0x2c7ff1 flushes
            // first when the material differs) and any other draw flushes first (0x2c9280, option 0x100 is clear:
            // the CNullDriver ctor's 0x12 and the world load's 0x80 only) and then draws (0x2c8c49). Either way the
            // pending draws reach the screen before this one, under their own camera and depth range.
            flushPendingBatch();
            if (record.source != RetailVideoDriverMeshDraw::Source::cityMesh) {
                // OG-286c: an actor node's drawMeshBuffer: CColladaMeshSceneNode::render 0x2a2f5d (actorMesh: the
                // resource's current streams under +0x24) or CSkinnedMeshSceneNode::render 0x2b26c9 (actorSkin: the
                // CMeshBufferProxy's process streams at the call, under the identity unless skinning is disabled with
                // no process buffers), converted by the actor list's one conversion and drawn with the node's
                // CMaterial through the same material pipelines and descriptors as the batches.
                // OG-663: a particle node's drawVertexPrimitiveList (collada::CParticleSystemSceneNode::render 0x2ab2a0)
                // goes through the same conversion; its batching rule is the mesh draws' above, so it is drawn in call
                // order too.
                const bool skin = record.source == RetailVideoDriverMeshDraw::Source::actorSkin;
                const bool particles = record.source == RetailVideoDriverMeshDraw::Source::actorParticles;
                if (!record.actor || !record.actorMaterial || (!particles && !record.mesh) || (skin && !record.skinBuffer))
                    throw std::logic_error(std::string(skin ? "irr::collada::CSkinnedMeshSceneNode::render 0x2b26c9"
                                                            : "CColladaMeshSceneNode::render 0x2a2f5d") +
                                           ": an actor mesh record without its node, CMaterial, mesh or proxy buffer.");
                if (!actorRenderers)
                    throw std::logic_error("CColladaMeshSceneNode::render 0x2a2f5d: the session's scene manager has no "
                                           "video driver material renderers (getMaterialRenderer vt+0x154).");
                const auto firstVertex = actorDraws.vertices.size();
                if (skin)
                    retailActorDrawListSkin(actorDraws, *actorRenderers, *record.actor, record.buffer,
                                            *record.skinBuffer, record.world, *record.actorMaterial);
                else if (particles)
                    retailActorDrawListParticles(actorDraws, *actorRenderers, *record.actor, record.particleVertices,
                                                 record.particleIndices, *record.actorMaterial);
                else
                    retailActorDrawListMesh(actorDraws, *actorRenderers, *record.actor, record.buffer, record.world,
                                            *record.actorMaterial);
                auto& surface = actorDraws.surfaces.back();
                // OG-536: the material renderers bind SMaterial +8 (SOLID 0x2cbea9: setTexture(0, *(material + 8)) 0x2cbebe),
                // so a setTexture store is what is drawn: a damaged car body's car_texture_damage. No code of the game stores
                // another layer than 0 that changes a word (ACTOR_MATERIAL.md "Texture layers (OG-273)").
                if (const auto word = record.actorMaterial->texture(0)) surface.texture = storedTextureName(*word);
                Command command;
                command.pipeline = pipelineFor(surface);
                actorBinding(surface);
                command.fragment = cityFragment(surface, 1.f);
                command.descriptor = cityMaterialDescriptor(*this, surface, command.fragment);
                command.dynamicVertices = true;
                command.wideIndices = true;
                command.actor = true;
                command.firstIndex = surface.firstIndex;
                command.indexCount = surface.indexCount;
                const uint64_t buffer = record.buffer;
                sessionFrameDigest(digest, &buffer, sizeof buffer);
                sessionFrameDigest(digest, record.world.data(), sizeof record.world);
                for (auto i = firstVertex; i < actorDraws.vertices.size(); ++i) {
                    const auto& v = actorDraws.vertices[i];
                    for (const auto* field : {v.position.data(), v.normal.data()})
                        sessionFrameDigest(digest, field, 3 * sizeof(float));
                    sessionFrameDigest(digest, v.reflectionNormal.data(), sizeof v.reflectionNormal);
                    sessionFrameDigest(digest, v.uv.data(), sizeof v.uv);
                    sessionFrameDigest(digest, v.auxiliaryUv.data(), sizeof v.auxiliaryUv);
                    sessionFrameDigest(digest, v.color.data(), sizeof v.color);
                }
                sessionFrameDigest(digest, actorDraws.indices.data() + surface.firstIndex,
                                   size_t(surface.indexCount) * sizeof(uint32_t));
                if (command.indexCount) place(command, particles ? 7 : skin ? 5 : 4);
                if (command.indexCount && actorDrawn)
                    actorDrawn({record.actor, surface.texture, surface.materialMode, command.fragment, skin, particles});
                break;
            }
            const auto range = batches->billboardMesh(record.node);
            if (!range || !record.material)
                throw std::logic_error("CColladaMeshSceneNode::render 0x2a2f5d on city mesh node " +
                                       std::to_string(record.node) + ": not a billboard mesh node of the session-fed "
                                       "CityStaticBatches (the only city meshes drawAll renders).");
            if (record.buffer >= range->surfaceCount || !record.mesh ||
                record.mesh->positions.size() != range->mesh->positions.size())
                throw std::logic_error("CColladaMeshSceneNode::render 0x2a2f5d on city mesh node " +
                                       std::to_string(record.node) + ": its mesh buffer is not the billboard range's.");
            // setTransform(ETS_WORLD, +0x24): the range is posed once per frame (every buffer of the node shares it).
            const auto [at, first] = posed.try_emplace(record.node, record.world);
            if (first) {
                poseCityBillboardMesh(*range->mesh, record.world, vertices + range->firstVertex);
                posedRanges.push_back({range->firstVertex, static_cast<uint32_t>(range->mesh->positions.size())});
            } else if (at->second != record.world) {
                throw std::logic_error("CColladaMeshSceneNode::render 0x2a2f5d on city mesh node " +
                                       std::to_string(record.node) + ": two world transforms in one frame.");
            }
            // setMaterial(CMaterial::get(+0x160[data - 1])): the record's SMaterial words over the range's surface.
            const auto& rangeSurface = draw.surfaces.at(range->firstSurface + record.buffer);
            auto surface = cityBatchMaterialSurface(*record.material,
                                                    [&](uint32_t identity) { return streamTextureName(identity); });
            surface.firstIndex = rangeSurface.firstIndex;
            surface.indexCount = rangeSurface.indexCount;
            surface.primaryStreamPresent = rangeSurface.primaryStreamPresent;
            surface.node = rangeSurface.node;
            Command command;
            command.pipeline = pipelineFor(surface);
            bindMaterial(command, surface);
            command.wideIndices = true;
            command.firstIndex = surface.firstIndex;
            command.indexCount = surface.indexCount;
            sessionFrameDigest(digest, &record.node, sizeof record.node);
            const uint64_t buffer = record.buffer;
            sessionFrameDigest(digest, &buffer, sizeof buffer);
            sessionFrameDigest(digest, record.world.data(), sizeof record.world);
            place(command, 1);
            break;
        }
        case Kind::vertexDraw: {
            expect(call.kind, call.index, vertexDraws.size(), "vertex draws");
            const auto& record = vertexDraws[call.index];
            if (record.source == RetailVideoDriverVertexDraw::Source::skyBox) {
                // The sky box's drawVertexPrimitiveList is batched (option 0x80) and flushed by its own render
                // (0x2f96c6): a pending glow goes first, then the sky.
                flushPendingBatch();
                if (record.material.type != retailSkyBoxMaterialType)
                    throw std::logic_error("CustomSkyBoxSceneNode::render 0x2f9591: a sky box SMaterial of type " +
                                           std::to_string(record.material.type) + " (the sky pipeline is type 28's).");
                CitySurface surface{};
                surface.texture = textureNameOf(record.material.textures[0]);
                surface.material = record.material.state;
                surface.primaryStreamPresent = true; // S3DVertex color, EVT_STANDARD
                place(vertexCommand(record, surface, skyPipeline, true), 2);
            } else {
                // The sun glow's drawVertexPrimitiveList is batched (option 0x80 set by the world load and restored by
                // the batch grid's render): it is submitted at the next flush.
                pendingBatch.push_back({call.kind, call.index});
            }
            break;
        }
        case Kind::bulletTraceDraw:
            expect(call.kind, call.index, bulletDraws.size(), "bullet trace draws");
            // OG-286c: the traces' drawVertexPrimitiveList (EPT_TRIANGLES, EIT_16BIT, at most 24 vertices) is batched
            // as the glow's is (option 0x80 is set while drawAll renders the transparent list): it is submitted at the
            // next flush, after any draw batched before it.
            pendingBatch.push_back({call.kind, call.index});
            break;
        }
    }
    // CCommonGLDriver::endScene 0x2c5308 flushes (vt+0x1d8) before glFlush: a draw still batched is submitted there,
    // after every 3D draw of the frame.
    flushPendingBatch();
    if (next[0] != batchDraws.size() || next[1] != vertexDraws.size() || next[2] != meshDraws.size() ||
        next[3] != bulletDraws.size())
        throw std::logic_error("RetailVideoDriverState::callOrder does not name every record taken this frame (the "
                               "3D frame would drop records).");

    // This frame's dynamic vertices (the S3DVertex draws', then OG-286c the actor draws'), u16 indices and (OG-286c)
    // the actor draws' u32 indices, 4-aligned after them. An actor command's vertexOffset is the actor block's start.
    const auto actorVertexBase = static_cast<int32_t>(dynamicVertices.size());
    for (auto& command : commands)
        if (command.actor) command.vertexOffset += actorVertexBase;
    dynamicVertices.insert(dynamicVertices.end(), actorDraws.vertices.begin(), actorDraws.vertices.end());
    dynamicVertexBytes = dynamicVertices.size() * sizeof(CityVertex);
    actorIndexOffset = (dynamicVertexBytes + dynamicIndices.size() * sizeof(uint16_t) + 3) / 4 * 4;
    const auto dynamicBytes = std::max<VkDeviceSize>(actorIndexOffset + actorDraws.indices.size() * sizeof(uint32_t), 4);
    if (dynamicBytes > dynamicCapacity) {
        if (dynamic) VK_CALL(vkDestroyBuffer)(vk.device, dynamic, nullptr);
        if (dynamicMemory) VK_CALL(vkFreeMemory)(vk.device, dynamicMemory, nullptr);
        dynamic = VK_NULL_HANDLE;
        dynamicMemory = VK_NULL_HANDLE;
        buffer(dynamic, dynamicMemory, dynamicBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        dynamicCapacity = dynamicBytes;
    }
    void* mapped = nullptr;
    check(VK_CALL(vkMapMemory)(vk.device, dynamicMemory, 0, dynamicBytes, 0, &mapped), "vkMapMemory (session frame)");
    std::memcpy(mapped, dynamicVertices.data(), dynamicVertexBytes);
    std::memcpy(static_cast<char*>(mapped) + dynamicVertexBytes, dynamicIndices.data(),
                dynamicIndices.size() * sizeof(uint16_t));
    std::memcpy(static_cast<char*>(mapped) + actorIndexOffset, actorDraws.indices.data(),
                actorDraws.indices.size() * sizeof(uint32_t));
    VK_CALL(vkUnmapMemory)(vk.device, dynamicMemory);
    for (const auto& [first, count] : posedRanges) {
        sessionFrameDigest(digest, &first, sizeof first);
        for (uint32_t i = 0; i < count; ++i) {
            const auto& v = vertices[first + i];
            sessionFrameDigest(digest, v.position.data(), sizeof v.position);
            sessionFrameDigest(digest, v.normal.data(), sizeof v.normal);
            sessionFrameDigest(digest, v.reflectionNormal.data(), sizeof v.reflectionNormal);
        }
    }

    for (const auto& command : commands) {
        // The command: its pipeline's and samplers' states, viewport depth range, camera rows, fragment constants and index range.
        const auto& state = pipelineStates.at(command.pipeline);
        sessionFrameDigest(digest, state.data(), sizeof state);
        for (const auto sampler : descriptorSamplers.at(command.descriptor)) // OG-758
            sessionFrameDigest(digest, samplerStates.at(sampler).data(), sizeof(std::array<float, 8>));
        sessionFrameDigest(digest, &command.zNear, sizeof command.zNear);
        sessionFrameDigest(digest, &command.zFar, sizeof command.zFar);
        sessionFrameDigest(digest, cameras[command.camera].data(), sizeof(CityCameraMatrix));
        sessionFrameDigest(digest, &command.fragment, sizeof command.fragment);
        const uint8_t streams = (command.dynamicVertices ? 1 : 0) | (command.wideIndices ? 2 : 0) |
                                (command.actor ? 4 : 0);
        sessionFrameDigest(digest, &streams, 1);
        sessionFrameDigest(digest, &command.firstIndex, sizeof command.firstIndex);
        sessionFrameDigest(digest, &command.indexCount, sizeof command.indexCount);
        sessionFrameDigest(digest, &command.vertexOffset, sizeof command.vertexOffset);
    }
    result.drawn = true;
    result.digest = digest;
    return result;
}

void SessionFrameRenderer::record(VkCommandBuffer into) const
{
    auto& vk = context;
    // The pass: _Draw's clear, then the commands in call order.
    VkClearValue clear[2]{};
    clear[0].color = {{0.f, 0.f, 0.f, 1.f}};
    clear[1].depthStencil = {1.f, 0};
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = renderPass;
    pass.framebuffer = frames.at(0);
    pass.renderArea = {{0, 0}, extent};
    pass.clearValueCount = 2;
    pass.pClearValues = clear;
    VK_CALL(vkCmdBeginRenderPass)(into, &pass, VK_SUBPASS_CONTENTS_INLINE);
    VkPipeline bound = VK_NULL_HANDLE;
    std::optional<size_t> boundCamera;
    VK_CALL(vkCmdSetScissor)(into, 0, 1, &pass.renderArea);
    for (const auto& command : commands) {
        if (command.pipeline != bound) {
            VK_CALL(vkCmdBindPipeline)(into, VK_PIPELINE_BIND_POINT_GRAPHICS, command.pipeline);
            bound = command.pipeline;
        }
        const VkViewport viewport{0, 0, float(extent.width), float(extent.height), command.zNear, command.zFar};
        VK_CALL(vkCmdSetViewport)(into, 0, 1, &viewport);
        if (boundCamera != command.camera) {
            const auto& rows = cameras[command.camera];
            const auto reflection = cityReflectionView(rows);
            VK_CALL(vkCmdPushConstants)(into, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                        96, sizeof reflection, reflection.data());
            VK_CALL(vkCmdPushConstants)(into, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                        0, sizeof rows, rows.data());
            boundCamera = command.camera;
        }
        VK_CALL(vkCmdBindDescriptorSets)(into, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &command.descriptor,
                                         0, nullptr);
        VK_CALL(vkCmdPushConstants)(into, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                    sizeof(CityCameraMatrix), sizeof command.fragment, &command.fragment);
        const VkDeviceSize origin = 0;
        VK_CALL(vkCmdBindVertexBuffers)(into, 0, 1, command.dynamicVertices ? &dynamic : &geometry, &origin);
        if (command.actor)
            VK_CALL(vkCmdBindIndexBuffer)(into, dynamic, actorIndexOffset, VK_INDEX_TYPE_UINT32);
        else if (command.wideIndices)
            VK_CALL(vkCmdBindIndexBuffer)(into, geometry, indexOffset, VK_INDEX_TYPE_UINT32);
        else
            VK_CALL(vkCmdBindIndexBuffer)(into, dynamic, dynamicVertexBytes, VK_INDEX_TYPE_UINT16);
        VK_CALL(vkCmdDrawIndexed)(into, command.indexCount, 1, command.firstIndex, command.vertexOffset, 0);
    }
    VK_CALL(vkCmdEndRenderPass)(into);
}
