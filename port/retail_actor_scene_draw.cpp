#include "retail_actor_scene_draw.h"

#include "retail_actor_deformation.h"
#include "retail_actor_scene.h"
#include "retail_material.h"

#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <utility>
#include <stdexcept>
#include <string>

namespace {

using Vec3 = std::array<float, 3>;

Vec3 linear(const RetailSceneMatrix& m, const Vec3& v)
{
    return {m[0] * v[0] + m[4] * v[1] + m[8] * v[2], m[1] * v[0] + m[5] * v[1] + m[9] * v[2],
            m[2] * v[0] + m[6] * v[1] + m[10] * v[2]};
}

Vec3 point(const RetailSceneMatrix& m, const Vec3& v)
{
    const auto r = linear(m, v);
    return {r[0] + m[12], r[1] + m[13], r[2] + m[14]};
}

Vec3 cross(const Vec3& a, const Vec3& b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

// The city vertex's `normal` field: the inverse transpose of the world basis, the convention the
// city path's CityVertex::normal uses. city.frag does not read it (the reflection texgen reads
// reflectionNormal, the raw world-linear normal), so it never changes a pixel.
std::array<Vec3, 3> normalBasis(const RetailSceneMatrix& m)
{
    const Vec3 c0{m[0], m[1], m[2]}, c1{m[4], m[5], m[6]}, c2{m[8], m[9], m[10]};
    const auto x = cross(c1, c2);
    const auto determinant = c0[0] * x[0] + c0[1] * x[1] + c0[2] * x[2];
    if (std::abs(determinant) < 1e-12f) return {};
    const auto inverse = 1.f / determinant;
    const auto scaled = [&](const Vec3& v) { return Vec3{v[0] * inverse, v[1] * inverse, v[2] * inverse}; };
    return {scaled(x), scaled(cross(c2, c0)), scaled(cross(c0, c1))};
}

Vec3 apply(const std::array<Vec3, 3>& basis, const Vec3& v)
{
    Vec3 r{};
    for (size_t axis = 0; axis < 3; ++axis)
        r[axis] = basis[0][axis] * v[0] + basis[1][axis] * v[1] + basis[2][axis] * v[2];
    return r;
}

float bitsFloat(uint32_t bits)
{
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

bool reflectionMode(CityMaterialMode mode)
{
    return mode == CityMaterialMode::reflection || mode == CityMaterialMode::transparentReflection;
}

struct Builder {
    const RetailActorDeformationPipeline* deformation;
    const RetailMaterialRendererRegistry& registry;
    RetailActorDrawList list;
    // Null: the caller gave no active-camera information (particle draws throw).
    const std::optional<RetailSceneMatrix>* cameraView = nullptr;

    // The node material's renderer and its city surface fields (registry selection by type id).
    CitySurface surface(const RetailActorSceneNode& node, const CityMesh& geometry, size_t buffer,
                        uint32_t firstIndex, uint32_t indexCount, bool normalsPresent)
    {
        return surface(node, &geometry, buffer, firstIndex, indexCount, normalsPresent, !geometry.colors.empty());
    }
    // geometry is null for a particle node (CPSQuadMeshBuffer: positions, normals, one UV set and
    // a vertex color stream, which getRenderData always writes).
    CitySurface surface(const RetailActorSceneNode& node, const CityMesh* mesh, size_t buffer, uint32_t firstIndex,
                        uint32_t indexCount, bool normalsPresent, bool primaryStream)
    {
        static const CityMesh noGeometry{};
        const auto& geometry = mesh ? *mesh : noGeometry;
        if (buffer >= node.materialCount())
            throw std::runtime_error("Actor mesh buffer has no node material (ReadOnlyMaterials is not modelled).");
        const auto& material = node.materialOwner(buffer)->current();
        const auto type = static_cast<uint32_t>(material.mode);
        if (retailSelectVulkanMaterial(registry, type) != RetailVulkanMaterialPath::cityMaterial)
            throw std::runtime_error("Actor material type " + std::to_string(type) +
                                     " has no city Vulkan material path.");
        const auto* renderer = registry.getMaterialRenderer(type);
        const auto state = renderer->state(type);
        if (renderer->record().transparent != cityMaterialTransparent(material.mode))
            throw std::runtime_error("Registered actor material renderer transparency differs from its city pipeline.");
        if (state.alphaTest && state.alphaFunc != 0x204)
            throw std::runtime_error("Unmapped original actor alpha function.");
        const bool twoStage = material.mode == CityMaterialMode::lightmap || reflectionMode(material.mode);
        if (twoStage && !material.texture.empty() && geometry.texCoords.empty())
            throw std::runtime_error("Unsupported original current-coordinate fallback without authored UV0.");
        const bool secondBound = !material.additionalTextures.empty() && !material.additionalTextures[0].empty();
        const bool generatesUv = material.mode != CityMaterialMode::lightmap && geometry.floatNormals && normalsPresent;
        if (twoStage && secondBound && !generatesUv && geometry.auxiliaryTexCoords.empty())
            throw std::runtime_error("Unsupported original current-coordinate fallback without authored UV1.");
        CitySurface result{firstIndex, indexCount, material.texture,
            {1, 1, 1, state.alphaTest ? bitsFloat(state.alphaRefBits) : 0.f}, 0, UINT32_MAX, false};
        result.materialMode = material.mode;
        result.material = material.state;
        result.primaryStreamPresent = primaryStream;
        const auto& absolute = node.absolute();
        result.node = std::make_shared<CitySurfaceNode>(
            CitySurfaceNode{{absolute[12], absolute[13], absolute[14]}, node.renderingLayer(), 0});
        result.additionalTextures = material.additionalTextures;
        result.textureTransforms = material.textureTransforms;
        return result;
    }

    CityVertex vertex(const CityMesh& geometry, size_t i)
    {
        CityVertex result{};
        result.uv = geometry.texCoords.empty() ? std::array<float, 2>{} : geometry.texCoords.at(i);
        if (!geometry.colors.empty()) result.color = geometry.colors.at(i);
        if (!geometry.auxiliaryTexCoords.empty()) result.auxiliaryUv = geometry.auxiliaryTexCoords.at(i);
        return result;
    }

    void emit(const RetailActorSceneNode& node, const CityMesh& geometry, size_t buffer, uint32_t base,
              size_t firstVertex, size_t endVertex, bool normalsPresent, bool worldIdentity, uint32_t flags)
    {
        const auto& indices = geometry.buffers.at(buffer).indices;
        const auto firstIndex = static_cast<uint32_t>(list.indices.size());
        // OG-185: the shared nonfinite-vertex triangle rule (city_view.h cityAppendDrawnTriangles,
        // SKINNING.md "Zero-weight vertices"), the same one city_view's appendScene applies.
        const auto count = cityAppendDrawnTriangles(list.indices, indices, base, firstVertex, endVertex,
            [&](size_t index) -> const Vec3& { return list.vertices.at(base + (index - firstVertex)).position; });
        auto drawn = surface(node, geometry, buffer, firstIndex, count, normalsPresent);
        if (reflectionMode(drawn.materialMode) && !normalsPresent)
            throw std::runtime_error("Actor reflection material without a current normal stream is unresolved.");
        list.surfaces.push_back(std::move(drawn));
        list.registrations.push_back({&node, buffer, worldIdentity, registerFlags, flags, base, firstVertex, endVertex, transparentList});
    }

    // CColladaMeshSceneNode::render: WORLD = node absolute over the resource's current streams.
    void ordinary(const RetailActorSceneNode& node, const RetailActorSceneMesh& mesh, size_t buffer)
    {
        const auto& geometry = mesh.geometry();
        const auto& loaded = mesh.loadedSourceStreams();
        const auto& positions = loaded ? loaded->positions : geometry.positions;
        const auto& normals = loaded ? loaded->normals : geometry.normals;
        if (positions.size() != geometry.positions.size() || (!normals.empty() && normals.size() != positions.size()))
            throw std::runtime_error("Actor ordinary mesh current streams do not match its geometry.");
        const auto& world = node.absolute();
        const auto basis = normalBasis(world);
        const auto base = static_cast<uint32_t>(list.vertices.size());
        for (size_t i = 0; i < positions.size(); ++i) {
            auto v = vertex(geometry, i);
            v.position = point(world, positions[i]);
            if (!normals.empty()) {
                v.normal = apply(basis, normals[i]);
                const auto raw = linear(world, normals[i]);
                v.reflectionNormal = {raw[0], raw[1], raw[2], geometry.floatNormals ? 1.f : 0.f};
            }
            list.vertices.push_back(v);
        }
        emit(node, geometry, buffer, base, 0, positions.size(), !normals.empty(), false, 0);
    }

    // irr::collada::CSkinnedMeshSceneNode::render: the software-skinned current stream, WORLD = I.
    void skinned(const RetailActorSceneNode& node, const RetailActorSceneMesh& mesh, size_t buffer)
    {
        auto& process = deformation->process(mesh);
        const auto& geometry = mesh.geometry();
        {
            const bool present = process.processBuffersPresent();
            const bool enabled = process.skinningEnabled();
            if (!enabled && !present)
                throw std::runtime_error("Disabled actor skin without process buffers (render 0x2b27ca) is not ported.");
            uint32_t flags = 0;
            if (enabled && !present) flags = process.prepare(1, buffer);
            const auto view = process.view(buffer);
            if (!view.positionsPresent())
                throw std::runtime_error("Actor skin render has no current process position stream.");
            const auto streams = view.streams();
            if (view.geometry().positions.size() != geometry.positions.size())
                throw std::runtime_error("Actor skin process geometry differs from its node resource.");
            const auto first = view.firstVertex(), end = view.endVertex();
            if (first > end || end > streams.currentPositions.size())
                throw std::runtime_error("Actor skin process vertex range exceeds its stream.");
            const bool normals = !streams.currentNormals.empty();
            const auto base = static_cast<uint32_t>(list.vertices.size());
            for (size_t i = first; i < end; ++i) {
                auto v = vertex(geometry, i);
                v.position = streams.currentPositions[i];
                if (normals) {
                    v.normal = streams.currentNormals.at(i);
                    v.reflectionNormal = {v.normal[0], v.normal[1], v.normal[2], streams.floatNormals ? 1.f : 0.f};
                }
                list.vertices.push_back(v);
            }
            emit(node, geometry, buffer, base, first, end, normals, true, flags);
            if (flags & 4) process.release(buffer);
        }
    }

    // collada::CParticleSystemSceneNode::render 0x2ab179 (OG-231): the PRenderDataBillboardModel
    // quads (RetailParticleSystem::renderData) over the active camera's view, WORLD = identity,
    // drawn with getMaterial(0) (its SMaterial+0x54 color is getRenderData's material color).
    void particle(const RetailActorSceneNode& node)
    {
        const auto& state = *node.particleSystem();
        if (state.system().particles().empty()) return; // Only the transform/material are set.
        if (!cameraView)
            throw std::runtime_error("Actor particle node drawn without the active camera view "
                                     "(retailActorSceneDrawList's activeCameraView).");
        const auto view = cameraView->value_or(retailSceneIdentity);
        const auto& material = node.materialOwner(0)->current();
        std::vector<RetailParticleVertex> quads;
        std::vector<uint16_t> quadIndices;
        state.system().renderData(view, material.state.diffuse, quads, quadIndices);
        const auto base = static_cast<uint32_t>(list.vertices.size());
        for (const auto& source : quads) {
            CityVertex vertex{source.position, source.uv, retailMaterialRgba(source.color)};
            vertex.normal = source.normal;
            list.vertices.push_back(vertex);
        }
        const auto firstIndex = static_cast<uint32_t>(list.indices.size());
        for (const auto index : quadIndices) list.indices.push_back(base + index);
        auto drawn = surface(node, nullptr, 0, firstIndex, static_cast<uint32_t>(quadIndices.size()), true, true);
        if (reflectionMode(drawn.materialMode))
            throw std::runtime_error("Actor particle reflection material is not ported.");
        list.surfaces.push_back(std::move(drawn));
        list.registrations.push_back({&node, 0, true, 0, 0, base, 0, quads.size(), transparentList});
    }

    uint32_t registerFlags = 0; // The entry being rendered's step-0 result.
    bool transparentList = false; // The drawAll list of the entry being rendered.
};

// OG-390: the switch-off draw list's scene manager side. Registration goes through the one
// retailActorOnRegisterSceneNode onto `manager` (a RetailSceneManager over the registry with no active camera); the
// render phase is drawAll's list order over that manager's lists, each entry's render(data) building the draw list.
struct SwitchOffDraw final : RetailActorRegistrationHost, RetailActorSceneRenderNode::Renderer {
    Builder& builder;
    RetailSceneManager manager;
    std::vector<std::unique_ptr<RetailActorSceneRenderNode>> renderNodes;
    std::map<const RetailActorSceneNode*, RetailActorSceneRenderNode*> byNode;
    std::map<std::pair<const RetailActorSceneNode*, std::size_t>, uint32_t> prepared; // (node, data): step-0 result
    std::set<const RetailActorSceneNode*> nestedNodes;

    explicit SwitchOffDraw(Builder& b) : builder(b), manager(&b.registry) {}

    RetailActorSceneRenderNode& renderNode(RetailActorSceneNode& node)
    {
        auto& found = byNode[&node];
        if (!found) {
            renderNodes.push_back(std::make_unique<RetailActorSceneRenderNode>(node, this));
            found = renderNodes.back().get();
        }
        return *found;
    }

    bool hasVideoDriver() override { return true; } // the city render's driver
    bool isCulled(RetailActorSceneNode& node) override { return manager.isCulled(renderNode(node)); }
    const RetailMaterialRendererRegistry& materialRenderers() override { return builder.registry; }
    uint32_t registerNodeForRendering(RetailActorSceneNode& node, const RetailActorMaterial& material, std::size_t data,
                                      std::int32_t pass, uint32_t flags) override
    {
        prepared[{&node, data}] = flags;
        return manager.registerNodeForRendering(renderNode(node), material, reinterpret_cast<void*>(data), pass);
    }
    const RetailActorDeformationPipeline& deformation(RetailActorSceneNode& node) override
    {
        if (nestedNodes.count(&node))
            throw std::runtime_error("Nested scene skin node drawn through a parent scene's draw list: it needs its "
                                     "own scene's RetailActorDeformationPipeline (unported, SCENE_GRAPH.md).");
        if (!builder.deformation)
            throw std::runtime_error("Actor skin node drawn without its RetailActorDeformationPipeline.");
        return *builder.deformation;
    }

    // CSceneManager::collectAllNodes 0x219535: preorder over every child (no visibility test),
    // appending each node whose getType is not emty, dmmy, daen or smgr. Animated nodes also join
    // a second list (+0x3c0) that registration does not read. `nested`: the node is below a nested
    // scene edge (an ISceneNode::addChild 0x273479 grab, SCENE_GRAPH.md), i.e. of another scene.
    void collect(RetailActorSceneNode& node, std::vector<RetailActorSceneNode*>& nodes, bool nested)
    {
        const auto type = node.type();
        if (type != retailSceneEmptyType && type != 0x796d6d64 && type != 0x6e656164 && type != 0x72676d73) {
            nodes.push_back(&node);
            if (nested) nestedNodes.insert(&node);
        }
        for (auto* child : node.children()) collect(*child, nodes, nested || child->edgeGrabbed());
    }

    // CSceneManager::OnRegisterSceneNode 0x219ac5 / CCustomSceneManager 0x2d7a59 call each
    // collected node's vt+0x10 in list order.
    void registerNodes(RetailActorSceneNode& root)
    {
        std::vector<RetailActorSceneNode*> collected;
        collect(root, collected, false);
        for (auto* node : collected) retailActorOnRegisterSceneNode(*node, *this);
    }

    // CCustomSceneManager::drawAll 0x2d87a9: the solid list, then the transparent list, each read by index in
    // registration order (vulkan.cpp applies the sWindowWidth > 800 sorts to the queued surfaces), each entry's
    // render (vt+0x1c).
    void render()
    {
        builder.transparentList = false;
        for (std::size_t i = 0; i < manager.solidList().size(); ++i) {
            const auto entry = manager.solidList()[i];
            entry.node->render(entry.data);
        }
        builder.transparentList = true;
        for (std::size_t i = 0; i < manager.transparentList().size(); ++i) {
            const auto entry = manager.transparentList()[i];
            entry.node->render(entry.data);
        }
    }

    void render(RetailActorSceneNode& node, void* data) override
    {
        const auto value = reinterpret_cast<std::size_t>(data);
        builder.registerFlags = prepared.at({&node, value});
        // OG-399: CColladaMeshSceneNode::render 0x2a2f6e..0x2a2fda: strstr of the mesh's database path against the five
        // strings getType 0x2a27b1 answers 'emty' for (retailSceneMeshRuntimeType); a match returns before
        // getVideoDriver, so a database-path-filtered mesh node registers (0x2a2a09) but draws nothing.
        if (node.type() == retailSceneEmptyType) return;
        if (node.type() == retailActorParticleType)
            builder.particle(node);
        else if (node.type() == retailSceneSkinnedMeshType)
            builder.skinned(node, *node.mesh(), value - 1);
        else
            builder.ordinary(node, *node.mesh(), value - 1);
    }
};

// OG-399: an actor mesh / skin node (or an 'emty' node over a mesh) and its RetailActorRegistrationHost as the
// CColladaMeshSceneNode retailColladaMeshOnRegisterSceneNode walks.
struct ActorMeshRegistration final : RetailColladaMeshRegistration {
    RetailActorSceneNode& node;
    RetailActorRegistrationHost& host;
    RetailActorSceneMesh& mesh;
    const bool skin;
    const RetailActorDeformationPipeline* pipeline = nullptr;
    ActorMeshRegistration(RetailActorSceneNode& n, RetailActorRegistrationHost& h, RetailActorSceneMesh& m)
        : node(n), host(h), mesh(m), skin(n.type() == retailSceneSkinnedMeshType) {}

    bool isVisible() override { return node.visible(); }
    bool hasMesh() override { return true; } // the caller tests +0x14c
    RetailActorMaterialPasses& materialPasses() override { return node.materialPasses(); }
    std::size_t materialCount() override { return node.materialCount(); }
    std::uint32_t materialType(std::size_t i) override { return node.materialOwner(i)->type(); }
    bool hasVideoDriver() override { return host.hasVideoDriver(); }
    const RetailMaterialRendererRegistry& materialRenderers() override { return host.materialRenderers(); }
    bool isCulled() override { return host.isCulled(node); }
    std::size_t meshBufferCount() override { return mesh.geometry().buffers.size(); }
    void setMeshBufferByte9(std::size_t buffer, std::uint8_t value) override { mesh.setBufferByte9(buffer, value); }
    std::optional<std::int32_t> automaticCulling() override { return node.automaticCulling(); }
    void setAutomaticCulling(std::int32_t value) override { node.setAutomaticCulling(value); }
    std::uint32_t prepareBuffer(std::size_t buffer) override
    {
        // A plain IColladaMesh returns 16 (0x2b2e11); a skin's vt+0x2c is its scene's deformation pipeline step 0.
        if (!skin) return 16;
        if (!pipeline) {
            pipeline = &host.deformation(node);
            if (pipeline->process(mesh).bufferCount() != meshBufferCount())
                throw std::runtime_error("Actor skin process buffer count differs from its geometry.");
        }
        return pipeline->process(mesh).prepare(0, buffer);
    }
    std::uint32_t registerBuffer(std::size_t buffer, std::int32_t pass, std::uint32_t prepared) override
    {
        return host.registerNodeForRendering(node, *node.materialOwner(buffer), buffer + 1, pass, prepared);
    }
};

} // namespace

// CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 (header).
void retailColladaMeshOnRegisterSceneNode(RetailColladaMeshRegistration& node)
{
    if (!node.isVisible()) return; // 0x2a2a1a ldr [this, #0x12c]
    if (!node.hasMesh()) return;   // 0x2a2a2c ldr [this, #0x14c]
    // 0x2a2a32..0x2a2a3a, 0x2a2b68..0x2a2b74: +0x155 set: onMaterialChanged 0x2a2dd9 (vt+0xf4) refills the +0x174 pass
    // cache from the live material types, then +0x155 = 0.
    auto& passes = node.materialPasses();
    if (passes.changed) {
        retailColladaMeshOnMaterialChanged(passes, node.meshBufferCount(), node.materialCount(),
                                           [&node](std::size_t i) { return node.materialType(i); },
                                           node.materialRenderers());
        passes.changed = false;
    }
    if (!node.hasVideoDriver()) return; // 0x2a2a44 SceneManager vt+0x1c
    if (node.isCulled()) {              // 0x2a2a5a SceneManager vt+0x174
        // 0x2a2a60..0x2a2a8a: getMeshBufferCount (mesh vt+0), then from buffer 1 (`cmp r0, #1; bls`) getMeshBuffer
        // (mesh vt+4) byte9 = 0.
        const auto buffers = node.meshBufferCount();
        for (size_t buffer = 1; buffer < buffers; ++buffer) node.setMeshBufferByte9(buffer, 0);
        return; // 0x2a2a8e ISceneNode::OnRegisterSceneNode 0x272871
    }
    // 0x2a2aa0..0x2a2aa6: +0x120 saved and set to isCulled's 0 (EAC_OFF) while the buffers register, so the pass-4/6
    // isCulled of each registration passes; 0x2a2b54..0x2a2b5a restore it.
    const auto saved = node.automaticCulling();
    if (!saved)
        throw std::logic_error("CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2aa0 saves +0x120: the node's "
                               "construction culling value is not modelled.");
    node.setAutomaticCulling(0);
    struct Restore {
        RetailColladaMeshRegistration& node;
        std::int32_t value;
        ~Restore() { node.setAutomaticCulling(value); }
    } restore{node, *saved};
    const auto buffers = node.meshBufferCount(); // 0x2a2aa8..0x2a2ab0 mesh vt+0 getMeshBufferCount
    for (size_t buffer = 0; buffer < buffers; ++buffer) {
        node.setMeshBufferByte9(buffer, 1); // 0x2a2b04 (getMeshBuffer, node vt+0x118, is never NULL here)
        // 0x2a2b06..0x2a2b22: ReadOnlyMaterials (+0x154) is the ctor's 0 (0x2a2c30): CMaterial::get(+0x160[i]).
        if (buffer >= node.materialCount())
            throw std::runtime_error("CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2b18: mesh buffer " +
                                     std::to_string(buffer) + " has no node CMaterial (+0x160[i] past +0x168; "
                                     "ReadOnlyMaterials is not modelled).");
        // 0x2a2ad6: the mesh's onPrepareBufferForRendering(0, driver, i) (vt+0x2c).
        const uint32_t flags = node.prepareBuffer(buffer);
        if (flags == 5)
            throw std::runtime_error("CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2b7c: mesh registration "
                                     "result 5 (the mesh's vt+0xc) is not ported.");
        if (flags != 4 && flags != 16) continue;
        // 0x2a2b26..0x2a2b48: registerNodeForRendering(this, material, i + 1) in pass 6 when +0x174[i] is set, else 4.
        // The cache, not the live type: setChildrenMaterialType 0x2f7c71 changes a type without
        // notifyMaterialChanged, and a material shared with another node changes under that node's cache
        // (MATERIAL_RENDERERS.md "Material type setter").
        const auto pass = passes.transparent.at(buffer) ? 6 : 4;
        node.registerBuffer(buffer, pass, flags);
    }
}

namespace {

// CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 on an actor node (retailColladaMeshOnRegisterSceneNode).
void meshOnRegisterSceneNode(RetailActorSceneNode& node, RetailActorRegistrationHost& host)
{
    if (!node.visible()) return; // 0x2a2a1a ldr [this, #0x12c]
    auto* mesh = node.mesh();
    if (!mesh) return; // 0x2a2a2c ldr [this, #0x14c]
    if (node.type() != retailSceneSkinnedMeshType && mesh->morphRuntime())
        throw std::runtime_error("Ordinary actor mesh node over a morph resource is not ported.");
    ActorMeshRegistration registration{node, host, *mesh};
    retailColladaMeshOnRegisterSceneNode(registration);
}

} // namespace

void retailActorOnRegisterSceneNode(RetailActorSceneNode& node, RetailActorRegistrationHost& host)
{
    const auto type = node.type();
    if (type == retailSceneMeshType || type == retailSceneSkinnedMeshType || (type == retailSceneEmptyType && node.mesh())) {
        meshOnRegisterSceneNode(node, host);
        return;
    }
    if (type == retailActorParticleType) {
        // collada::CParticleSystemSceneNode::OnRegisterSceneNode 0x2a6261: no visibility test;
        // registerNodeForRendering(this, getMaterial(0) (vt+0x94), 0, 6): CSceneManager 0x2196fd's pass-6 case
        // 0x219724 tests isCulled and then (0x219896 -> 0x21980e) pushes a TransparentNodeEntry onto +0x1c4 with no
        // material test. Only pass 3 (0x2197d0) consults isTransparent.
        if (!node.materialCount())
            throw std::runtime_error("collada::CParticleSystemSceneNode::OnRegisterSceneNode 0x2a6276: the actor "
                                     "particle node has no getMaterial(0).");
        host.registerNodeForRendering(node, *node.materialOwner(0), 0, 6, 0);
        return;
    }
    // CRootSceneNode::OnRegisterSceneNode 0x29c495 with +0x1d8 == 1 (also CustomBillboardSceneNode, OG-231),
    // collada::CSceneNode, particle_system::CForceSceneNode and CEmptySceneNode: ISceneNode::OnRegisterSceneNode
    // 0x272871 (`bx lr`). None recurses into its children.
    if (type == retailActorRootType || type == retailActorContainerType || type == retailActorForceType ||
        type == retailSceneEmptyType)
        return;
    if (type == retailActorLightType)
        throw std::runtime_error("CLightSceneNode::OnRegisterSceneNode 0x259335 (doLightRecalc, ESNRP_LIGHT "
                                 "registration) and render 0x2596e1 (driver dynamic light) are not ported.");
    throw std::runtime_error("Unsupported collected actor scene-node type.");
}

std::int32_t RetailActorSceneRenderNode::automaticCulling()
{
    const auto value = actor->automaticCulling();
    if (!value)
        throw std::logic_error("ISceneNode::getAutomaticCulling 0x272a39 (CSceneManager::isCulled 0x219d2d) on actor "
                               "node '" + actor->uid() + "': its construction culling value is not modelled.");
    return *value;
}

RetailBatchVector RetailActorSceneRenderNode::absoluteTranslation()
{
    const auto& absolute = actor->absolute();
    return {absolute[12], absolute[13], absolute[14]};
}

std::int32_t RetailActorSceneRenderNode::renderingLayer() { return actor->renderingLayer(); }

void RetailActorSceneRenderNode::render(void* data)
{
    if (drawer) {
        drawer->render(*actor, data);
        return;
    }
    const auto type = actor->type();
    // OG-399: CColladaMeshSceneNode::render 0x2a2f6e..0x2a2fda returns on a database-path-filtered ('emty') mesh node
    // before any driver call (SwitchOffDraw::render above): nothing to record.
    if (type == retailSceneEmptyType && actor->mesh()) return;
    const char* function = type == retailActorParticleType ? "collada::CParticleSystemSceneNode::render 0x2ab179"
        : type == retailSceneSkinnedMeshType               ? "irr::collada::CSkinnedMeshSceneNode::render 0x2b26c9"
                                                           : "CColladaMeshSceneNode::render 0x2a2f5d";
    throw std::logic_error(std::string(function) + " (CCustomSceneManager::drawAll 0x2d87a9, render vt+0x1c) on actor "
                           "node '" + actor->uid() + "': the session's video driver has no actor draw records "
                           "(setTransform / setMaterial / drawMeshBuffer); actor nodes are drawn only by the switch-off "
                           "retailActorSceneDrawList.");
}

std::int32_t RetailActorSceneRenderNode::renderVertexCount(void*)
{
    throw std::logic_error("CColladaMeshSceneNode::getRenderVertexCount 0x2a26cd (SDefaultNodeEntry::operator< "
                           "0x29f205) on actor node '" + actor->uid() + "' is not ported.");
}

RetailBatchBox RetailActorSceneRenderNode::transformedBoundingBox()
{
    const auto& box = actor->transformedBoundingBox();
    return {box[0], box[1]};
}

RetailActorDrawList retailActorSceneDrawList(RetailActorScene& scene,
                                             const RetailActorDeformationPipeline* deformation,
                                             const RetailMaterialRendererRegistry& registry)
{
    if (deformation && &deformation->scene() != &scene)
        throw std::invalid_argument("Actor deformation pipeline belongs to another scene.");
    Builder builder{deformation, registry, {}, nullptr};
    SwitchOffDraw draw{builder};
    draw.registerNodes(scene.root());
    draw.render();
    return std::move(builder.list);
}

RetailActorDrawList retailActorSceneDrawList(RetailActorScene& scene,
                                             const RetailActorDeformationPipeline* deformation,
                                             const RetailMaterialRendererRegistry& registry,
                                             const std::optional<std::array<float, 16>>& activeCameraView)
{
    if (deformation && &deformation->scene() != &scene)
        throw std::invalid_argument("Actor deformation pipeline belongs to another scene.");
    Builder builder{deformation, registry, {}, &activeCameraView};
    SwitchOffDraw draw{builder};
    draw.registerNodes(scene.root());
    draw.render();
    return std::move(builder.list);
}
