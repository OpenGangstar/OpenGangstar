#include "retail_actor_scene_draw.h"

#include "retail_actor_deformation.h"
#include "retail_actor_scene.h"
#include "retail_deformation.h"
#include "retail_material.h"
#include "retail_particles.h"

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
    // Null: the caller gave no active-camera information (a node with particles throws).
    const std::optional<RetailSceneMatrix>* cameraView = nullptr;

    // CMaterial::get(+0x160[buffer]): the node's material for a mesh buffer.
    static const RetailActorMaterial& nodeMaterial(const RetailActorSceneNode& node, size_t buffer)
    {
        if (buffer >= node.materialCount())
            throw std::runtime_error("Actor mesh buffer has no node material (ReadOnlyMaterials is not modelled).");
        return *node.materialOwner(buffer);
    }
    // The material's renderer and its city surface fields (registry selection by type id).
    CitySurface surface(const RetailActorSceneNode& node, const CityMesh& geometry, const RetailActorMaterial& owner,
                        uint32_t firstIndex, uint32_t indexCount, bool normalsPresent)
    {
        return surface(node, &geometry, owner, firstIndex, indexCount, normalsPresent, !geometry.colors.empty());
    }
    // geometry is null for a particle node (CPSQuadMeshBuffer: positions, normals, one UV set and
    // a vertex color stream, which getRenderData always writes).
    CitySurface surface(const RetailActorSceneNode& node, const CityMesh* mesh, const RetailActorMaterial& owner,
                        uint32_t firstIndex, uint32_t indexCount, bool normalsPresent, bool primaryStream)
    {
        static const CityMesh noGeometry{};
        const auto& geometry = mesh ? *mesh : noGeometry;
        const auto& material = owner.current();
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

    void emit(const RetailActorSceneNode& node, const CityMesh& geometry, size_t buffer,
              const RetailActorMaterial& material, uint32_t base, size_t firstVertex, size_t endVertex,
              bool normalsPresent, bool worldIdentity, uint32_t flags)
    {
        const auto& indices = geometry.buffers.at(buffer).indices;
        const auto firstIndex = static_cast<uint32_t>(list.indices.size());
        // OG-185: the shared nonfinite-vertex triangle rule (world_static_batches.h cityAppendDrawnTriangles,
        // SKINNING.md "Zero-weight vertices"), the same one city_view's appendScene applies.
        const auto count = cityAppendDrawnTriangles(list.indices, indices, base, firstVertex, endVertex,
            [&](size_t index) -> const Vec3& { return list.vertices.at(base + (index - firstVertex)).position; });
        auto drawn = surface(node, geometry, material, firstIndex, count, normalsPresent);
        if (reflectionMode(drawn.materialMode) && !normalsPresent)
            throw std::runtime_error("Actor reflection material without a current normal stream is unresolved.");
        list.surfaces.push_back(std::move(drawn));
        list.registrations.push_back({&node, buffer, worldIdentity, registerFlags, flags, base, firstVertex, endVertex, transparentList});
    }

    // OG-397: CColladaMeshSceneNode::render 0x2a2f5d's drawMeshBuffer (retailColladaMeshRender through SwitchOffDraw's
    // RetailActorMeshDriver): the resource's current streams under the setTransform(WORLD) and setMaterial before it.
    void ordinary(const RetailActorSceneNode& node, const RetailActorSceneMesh& mesh, size_t buffer,
                  const RetailSceneMatrix& world, const RetailActorMaterial& material)
    {
        const auto& geometry = mesh.geometry();
        const auto& loaded = mesh.loadedSourceStreams();
        const auto& positions = loaded ? loaded->positions : geometry.positions;
        const auto& normals = loaded ? loaded->normals : geometry.normals;
        if (positions.size() != geometry.positions.size() || (!normals.empty() && normals.size() != positions.size()))
            throw std::runtime_error("Actor ordinary mesh current streams do not match its geometry.");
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
        emit(node, geometry, buffer, material, base, 0, positions.size(), !normals.empty(), false, 0);
    }

    // OG-402: irr::collada::CSkinnedMeshSceneNode::render 0x2b26c9's drawMeshBuffer (retailSkinnedMeshRender through
    // SwitchOffDraw's RetailActorMeshDriver): the skin buffer's current process stream under the setTransform(WORLD)
    // and setMaterial before it. WORLD = IdentityMatrix (enabled skinning or present process buffers: the software
    // stream already carries the joint absolute matrices) leaves the stream as is; the disabled branch's +0x24 (or
    // +0x24 * bind shape) transforms it as an ordinary node's.
    void skinned(const RetailActorSceneNode& node, const RetailActorSceneMesh& mesh, size_t buffer,
                 const RetailDeformationView& view, const RetailSceneMatrix& world, bool worldIdentity,
                 const RetailActorMaterial& material, uint32_t flags)
    {
        const auto& geometry = mesh.geometry();
        if (!view.positionsPresent())
            throw std::runtime_error("Actor skin render has no current process position stream.");
        const auto streams = view.streams();
        if (view.geometry().positions.size() != geometry.positions.size())
            throw std::runtime_error("Actor skin process geometry differs from its node resource.");
        const auto first = view.firstVertex(), end = view.endVertex();
        if (first > end || end > streams.currentPositions.size())
            throw std::runtime_error("Actor skin process vertex range exceeds its stream.");
        const bool normals = !streams.currentNormals.empty();
        const auto basis = normalBasis(world);
        const auto base = static_cast<uint32_t>(list.vertices.size());
        for (size_t i = first; i < end; ++i) {
            auto v = vertex(geometry, i);
            if (worldIdentity) {
                v.position = streams.currentPositions[i];
                if (normals) {
                    v.normal = streams.currentNormals.at(i);
                    v.reflectionNormal = {v.normal[0], v.normal[1], v.normal[2], streams.floatNormals ? 1.f : 0.f};
                }
            } else {
                v.position = point(world, streams.currentPositions[i]);
                if (normals) {
                    v.normal = apply(basis, streams.currentNormals.at(i));
                    const auto raw = linear(world, streams.currentNormals.at(i));
                    v.reflectionNormal = {raw[0], raw[1], raw[2], streams.floatNormals ? 1.f : 0.f};
                }
            }
            list.vertices.push_back(v);
        }
        emit(node, geometry, buffer, material, base, first, end, normals, worldIdentity, flags);
    }

    // collada::CParticleSystemSceneNode::render 0x2ab179 (OG-231, OG-663: retailActorSceneNodeRender)'s
    // drawVertexPrimitiveList of the PRenderDataBillboardModel quads under WORLD = identity.
    void particle(const RetailActorSceneNode& node, const std::vector<RetailParticleVertex>& quads,
                  const std::vector<uint16_t>& quadIndices, const RetailActorMaterial& material)
    {
        const auto base = static_cast<uint32_t>(list.vertices.size());
        for (const auto& source : quads) {
            CityVertex vertex{source.position, source.uv, retailMaterialRgba(source.color)};
            vertex.normal = source.normal;
            list.vertices.push_back(vertex);
        }
        const auto firstIndex = static_cast<uint32_t>(list.indices.size());
        for (const auto index : quadIndices) list.indices.push_back(base + index);
        auto drawn = surface(node, nullptr, material, firstIndex,
                             static_cast<uint32_t>(quadIndices.size()), true, true);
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
struct SwitchOffDraw final : RetailActorRegistrationHost, RetailActorSceneRenderNode::Renderer, RetailActorMeshDriver {
    Builder& builder;
    RetailSceneManager manager;
    std::vector<std::unique_ptr<RetailActorSceneRenderNode>> renderNodes;
    std::map<const RetailActorSceneNode*, RetailActorSceneRenderNode*> byNode;
    std::map<std::pair<const RetailActorSceneNode*, std::size_t>, uint32_t> prepared; // (node, data): step-0 result
    std::set<const RetailActorSceneNode*> nestedNodes;
    // OG-490: retailActorSceneDrawListWithoutLights' out list (null: a light node throws in its registration).
    std::vector<const RetailActorSceneNode*>* leftOutLights = nullptr;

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
        if (type == retailActorLightType && leftOutLights) {
            leftOutLights->push_back(&node);
        } else if (type != retailSceneEmptyType && type != 0x796d6d64 && type != 0x6e656164 && type != 0x72676d73) {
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
        // OG-397: 'daem', and 'emty' over a mesh (its database-path filter returns): the one 0x2a2f5d; OG-402: 'daes'
        // through the one 0x2b26c9; OG-663: 'daep' through the one 0x2ab179
        retailActorSceneNodeRender(node, data, *this);
    }

    // OG-397: render 0x2a2f5d's driver calls into the draw list: the last setTransform(WORLD) and setMaterial are the
    // drawMeshBuffer's world matrix and material.
    std::optional<RetailSceneMatrix> world;
    const RetailActorMaterial* material = nullptr;
    void setTransform(const RetailSceneMatrix& matrix) override { world = matrix; }
    void setMaterial(const RetailActorMaterial& value) override { material = &value; }
    void drawMeshBuffer(RetailActorSceneNode& node, std::size_t buffer) override
    {
        if (!world || !material)
            throw std::logic_error("CColladaMeshSceneNode::render 0x2a3040 drawMeshBuffer before its setTransform / "
                                   "setMaterial.");
        builder.ordinary(node, *node.mesh(), buffer, *world, *material);
    }
    // OG-402: render 0x2b26c9's drawMeshBuffer (0x2b2772) of the skin's proxy buffer.
    void drawSkinMeshBuffer(RetailActorSceneNode& node, std::size_t buffer, const RetailDeformationView& view,
                            std::uint32_t flags) override
    {
        if (!world || !material)
            throw std::logic_error("irr::collada::CSkinnedMeshSceneNode::render 0x2b2772 drawMeshBuffer before its "
                                   "setTransform / setMaterial.");
        builder.skinned(node, *node.mesh(), buffer, view, *world, *world == retailSceneIdentity, *material, flags);
    }
    // OG-663: render 0x2ab179's active camera and drawVertexPrimitiveList.
    std::optional<RetailSceneMatrix> activeCameraView(const RetailActorSceneNode& node) override
    {
        if (builder.cameraView) return *builder.cameraView;
        if (!node.particleSystem()->system().particles().empty())
            throw std::runtime_error("Actor particle node drawn without the active camera view "
                                     "(retailActorSceneDrawList's activeCameraView).");
        return std::nullopt; // nothing is drawn, so the view is not used
    }
    void drawParticles(RetailActorSceneNode& node, std::vector<RetailParticleVertex> vertices,
                       std::vector<uint16_t> indices) override
    {
        if (!world || !material)
            throw std::logic_error("collada::CParticleSystemSceneNode::render 0x2ab2a0 drawVertexPrimitiveList before "
                                   "its setTransform / setMaterial.");
        builder.particle(node, vertices, indices, *material);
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
    if (!drawer)
        throw std::logic_error("render vt+0x1c (CCustomSceneManager::drawAll 0x2d87a9) on actor node '" + actor->uid() +
                               "': no video driver is bound to its scene manager node.");
    drawer->render(*actor, data);
}

// CColladaMeshSceneNode::render 0x2a2f5d (header).
void retailColladaMeshRender(RetailColladaMeshRender& node, void* data)
{
    // 0x2a2f64..0x2a2f6e: +0x14c's +8 is read before any test (the NULL test at 0x2a2ff2 is never reached with NULL).
    if (!node.hasMesh())
        throw std::logic_error("CColladaMeshSceneNode::render 0x2a2f6e on a node without a mesh (+0x14c NULL): the "
                               "original reads the mesh's database (+8) through NULL.");
    if (node.databasePathFiltered()) return; // 0x2a2f88 / 0x2a2fa2..0x2a2fda: a strstr match returns
    if (!node.hasVideoDriver()) return;      // 0x2a2fe6 SceneManager vt+0x1c; 0x2a2ff8 NULL returns
    node.setWorldTransform();                // 0x2a2ffa..0x2a3004 setTransform(ETS_WORLD 1, this + 0x24)
    // 0x2a300a: data - 1 (an unsigned subtraction: data 0 indexes the array at -1, which no registration passes).
    const auto buffer = reinterpret_cast<std::uintptr_t>(data) - 1;
    if (!node.hasMeshBuffer(buffer)) return; // 0x2a3014 mesh vt+4 getMeshBuffer; 0x2a301a NULL returns
    const bool readOnly = node.readOnlyMaterials(); // 0x2a3020 ldrb +0x154
    node.setMaterial(buffer, readOnly);             // 0x2a302a / 0x2a3054, then 0x2a3034 vt+0x44
    node.drawMeshBuffer(buffer);                    // 0x2a3040 vt+0xe4
}

namespace {

// OG-397: an actor 'daem' / 'emty' node as retailColladaMeshRender reads it (RetailActorSceneNode's runtime type is
// getType 0x2a27b1's database-path answer, so 'emty' over a mesh is the filter's match), over `driver`.
struct ActorMeshRender final : RetailColladaMeshRender {
    RetailActorSceneNode& node;
    RetailActorMeshDriver& driver;
    ActorMeshRender(RetailActorSceneNode& n, RetailActorMeshDriver& d) : node(n), driver(d) {}
    bool hasMesh() override { return node.mesh() != nullptr; }
    bool databasePathFiltered() override { return node.type() == retailSceneEmptyType; }
    bool hasVideoDriver() override { return true; } // the session's application driver, or the city render's
    void setWorldTransform() override { driver.setTransform(node.absolute()); }
    bool hasMeshBuffer(std::size_t buffer) override
    {
        if (buffer >= node.mesh()->geometry().buffers.size())
            throw std::logic_error("CColladaMesh::getMeshBuffer 0x2a0e81 (CColladaMeshSceneNode::render 0x2a3014) on "
                                   "actor node '" + node.uid() + "': mesh buffer " + std::to_string(buffer) +
                                   " is past its array (unchecked in the original).");
        return true; // a CColladaMesh's buffer array holds no NULL
    }
    bool readOnlyMaterials() override { return false; } // +0x154: the ctor's 0 (0x2a2c30); nothing sets it
    void setMaterial(std::size_t buffer, bool bufferMaterial) override
    {
        if (bufferMaterial)
            throw std::logic_error("CColladaMeshBuffer::getMaterial (CColladaMeshSceneNode::render 0x2a302a) on actor "
                                   "node '" + node.uid() + "': ReadOnlyMaterials is not modelled.");
        driver.setMaterial(Builder::nodeMaterial(node, buffer)); // 0x2a3054 CMaterial::get(+0x160[buffer])
    }
    void drawMeshBuffer(std::size_t buffer) override { driver.drawMeshBuffer(node, buffer); }
};

} // namespace

// CSkinnedMeshSceneNode::render 0x2b26c9 (header).
void retailSkinnedMeshRender(RetailSkinnedMeshRender& node, void* data)
{
    // 0x2b26d2..0x2b26e6: SceneManager (+0x118) vt+0x1c getVideoDriver, before the mesh is read.
    const bool driver = node.hasVideoDriver();
    if (!node.hasMesh()) return; // 0x2b26ee..0x2b26f4: +0x14c NULL returns
    if (!driver) return;         // 0x2b26f6..0x2b26f8: a NULL driver returns
    if (node.skinningEnabled() || node.processBuffersPresent()) {
        node.setIdentityWorldTransform(); // 0x2b270a..0x2b2718 setTransform(ETS_WORLD, irr::core::IdentityMatrix)
    } else if (node.meshType() != 2 || node.bindShapeIdentity()) {
        node.setNodeWorldTransform(); // 0x2b27ca..0x2b27ea: getType != 2, or byte +0x26 set: setTransform(ETS_WORLD, +0x24)
    } else {
        node.setBindShapeWorldTransform(); // 0x2b27ee..0x2b280e: setTransform(ETS_WORLD, +0x24 * SSkin(+0x70)+4)
    }
    // 0x2b271a..0x2b2732 (re-read): byte +0x25 set and byte +0x24 clear prepare the buffer; byte +0x25 clear never does.
    const bool prepare = node.skinningEnabled() && !node.processBuffersPresent();
    // 0x2b2736..0x2b273a: data - 1 (unsigned).
    const auto buffer = reinterpret_cast<std::uintptr_t>(data) - 1;
    if (!node.hasMeshBuffer(buffer)) return; // 0x2b273c..0x2b2746 mesh vt+4 getMeshBuffer; NULL returns
    bool release = false;
    if (prepare) // 0x2b27b0..0x2b27c8: onPrepareBufferForRendering(1, driver, data - 1) & 4
        release = (node.prepareBuffer(buffer) & 4u) != 0;
    const bool readOnly = node.readOnlyMaterials(); // 0x2b274c..0x2b2754 ldrb +0x154
    node.setMaterial(buffer, readOnly);             // 0x2b2756..0x2b275c / 0x2b2798..0x2b27aa, then 0x2b2766 vt+0x44
    node.drawMeshBuffer(buffer);                    // 0x2b2768..0x2b2772 vt+0xe4
    if (release)
        node.releaseProcessBuffer(buffer); // 0x2b2778..0x2b2786 mesh vt+0x30 releaseProcessBuffer(driver, data - 1)
}

std::shared_ptr<RetailActorDeformationPipeline> retailActorNodeDeformation(const RetailActorSceneNode& node)
{
    for (const auto* at = &node; at; at = at->parent())
        if (auto* scene = at->rootScene()) return scene->deformation();
    return nullptr;
}

namespace {

// OG-402: an actor 'daes' node as retailSkinnedMeshRender reads it: its +0x14c skin is the node's resource, whose
// CColladaSkinnedMesh state (bytes +0x24 / +0x25, the proxy buffers, prepare / release) is its scene's deformation
// composition's process; over `driver`.
struct ActorSkinRender final : RetailSkinnedMeshRender {
    RetailActorSceneNode& node;
    RetailActorMeshDriver& driver;
    RetailDeformationMesh* skin = nullptr;
    std::uint32_t prepared = 0;
    ActorSkinRender(RetailActorSceneNode& n, RetailActorMeshDriver& d) : node(n), driver(d) {}
    RetailDeformationMesh& process()
    {
        if (!skin) {
            const auto& pipeline = driver.deformation(node);
            skin = &pipeline.process(*node.mesh());
            if (skin->kind() != RetailDeformationMesh::Kind::skin)
                throw std::logic_error("irr::collada::CSkinnedMeshSceneNode::render 0x2b26c9 on actor node '" +
                                       node.uid() + "': its +0x14c resource is not a CColladaSkinnedMesh process.");
        }
        return *skin;
    }
    bool hasVideoDriver() override { return true; } // the session's application driver, or the city render's
    bool hasMesh() override { return node.mesh() != nullptr; }
    bool skinningEnabled() override { return process().skinningEnabled(); }
    bool processBuffersPresent() override { return process().processBuffersPresent(); }
    // CColladaSkinnedMesh::getType 0x2b0de5 answers 2; the native skin resource is always that class (the modular skin
    // class has no native node).
    std::int32_t meshType() override { return 2; }
    bool bindShapeIdentity() override { return node.mesh()->bindShapeIdentity(); }
    void setIdentityWorldTransform() override { driver.setTransform(retailSceneIdentity); }
    void setNodeWorldTransform() override { driver.setTransform(node.absolute()); }
    void setBindShapeWorldTransform() override
    {
        // operator*(CMatrix4, SMatrix) 0x2b12e9: the result's +0x40 is 0; the left's definitelyIdentity byte set copies
        // the SMatrix's 16 words (0x2b12fe..0x2b1304); otherwise rowMatrixProduct34 0x2b0e15 (GOT +0x498), whose
        // affine arithmetic is retailSceneMultiply's (ACTOR_SCENE.md: the skin palette's same wrapper).
        const auto* source = node.mesh()->skin();
        if (!source)
            throw std::logic_error("irr::collada::CSkinnedMeshSceneNode::render 0x2b27f0 on actor node '" + node.uid() +
                                   "': its +0x14c has no SSkin (+0x70).");
        driver.setTransform(node.absoluteIdentityHint() ? source->bindShape
                                                        : retailSceneMultiply(node.absolute(), source->bindShape));
    }
    bool hasMeshBuffer(std::size_t buffer) override
    {
        if (buffer >= process().bufferCount())
            throw std::logic_error("CColladaSkinnedMesh::getMeshBuffer 0x2b0e0d (CSkinnedMeshSceneNode::render 0x2b2740) "
                                   "on actor node '" + node.uid() + "': mesh buffer " + std::to_string(buffer) +
                                   " is past its SBuffer array (unchecked in the original).");
        return true; // every SBuffer holds its CMeshBufferProxy
    }
    std::uint32_t prepareBuffer(std::size_t buffer) override { return prepared = process().prepare(1, buffer); }
    bool readOnlyMaterials() override { return false; } // +0x154: the ctor's 0 (0x2a2c30); nothing sets it
    void setMaterial(std::size_t buffer, bool bufferMaterial) override
    {
        if (bufferMaterial)
            throw std::logic_error("CMeshBufferProxy::getMaterial (CSkinnedMeshSceneNode::render 0x2b275c) on actor "
                                   "node '" + node.uid() + "': ReadOnlyMaterials is not modelled.");
        driver.setMaterial(Builder::nodeMaterial(node, buffer)); // 0x2b27aa CMaterial::get(+0x160[buffer])
    }
    void drawMeshBuffer(std::size_t buffer) override
    {
        driver.drawSkinMeshBuffer(node, buffer, process().view(buffer), prepared);
    }
    void releaseProcessBuffer(std::size_t buffer) override { process().release(buffer); }
};

// OG-663: collada::CParticleSystemSceneNode::render 0x2ab179 (the data is unused). `driver` is its SceneManager's video
// driver (0x2ab198; NULL returns there, and both native drivers exist).
void particleSystemRender(RetailActorSceneNode& node, RetailActorMeshDriver& driver)
{
    // 0x2ab1a0..0x2ab1c8 / 0x2ab2ea..0x2ab318: the camera's view, or the identity, into the render model (+0x160).
    const auto view = driver.activeCameraView(node).value_or(retailSceneIdentity);
    driver.setTransform(retailSceneIdentity); // 0x2ab1fc
    // 0x2ab212 getRenderData: the billboard quads; the material color is getMaterial(0)'s SMaterial +0x54.
    const auto& material = *node.materialOwner(0);
    std::vector<RetailParticleVertex> vertices;
    std::vector<uint16_t> indices;
    node.particleSystem()->system().renderData(view, material.current().state.diffuse, vertices, indices);
    // 0x2ab21c: +0x1ac (a TextureTransformTrack) is never set: constructing such a node throws (retail_actor_scene.cpp).
    driver.setMaterial(material);  // 0x2ab236
    if (vertices.empty()) return; // 0x2ab260: no particles
    driver.drawParticles(node, std::move(vertices), std::move(indices)); // 0x2ab2a0
}

} // namespace

std::optional<RetailSceneMatrix> RetailActorMeshDriver::activeCameraView(const RetailActorSceneNode& node)
{
    throw std::logic_error("collada::CParticleSystemSceneNode::render 0x2ab179 (CCustomSceneManager::drawAll 0x2d87a9, "
                           "render vt+0x1c) on actor node '" + node.uid() + "': this video driver has no particle draw "
                           "record.");
}

void RetailActorMeshDriver::drawParticles(RetailActorSceneNode& node, std::vector<RetailParticleVertex>,
                                          std::vector<std::uint16_t>)
{
    throw std::logic_error("collada::CParticleSystemSceneNode::render 0x2ab2a0 drawVertexPrimitiveList on actor node '" +
                           node.uid() + "': this video driver has no particle draw record.");
}

void retailActorSceneNodeRender(RetailActorSceneNode& node, void* data, RetailActorMeshDriver& driver)
{
    const auto type = node.type();
    if (type == retailSceneSkinnedMeshType) {
        ActorSkinRender render{node, driver};
        retailSkinnedMeshRender(render, data);
        return;
    }
    if (type == retailActorParticleType) {
        particleSystemRender(node, driver);
        return;
    }
    if (type != retailSceneMeshType && !(type == retailSceneEmptyType && node.mesh()))
        throw std::logic_error("render vt+0x1c on actor node '" + node.uid() + "': its class registers no drawAll entry.");
    ActorMeshRender render{node, driver};
    retailColladaMeshRender(render, data);
}

std::int32_t RetailActorSceneRenderNode::renderVertexCount(void* data)
{
    // OG-515: CColladaMeshSceneNode::getRenderVertexCount 0x2a26cd, vt+0x20 of every class that registers solid entries
    // here (CColladaMeshSceneNode, collada::CSkinnedMeshSceneNode and CustomSkinnedMeshSceneNode share it; vtables
    // 0x49cbf0 / 0x4a13b8 / 0x4ab390): +0x14c (the mesh) vt+4 getMeshBuffer(data - 1) (0x2a26d6..0x2a26dc), then its
    // vt+0x24 getVertexCount (0x2a26e2): CColladaMeshBuffer::getVertexCount 0x2a1679, or for a skin's CMeshBufferProxy
    // 0x2a2035 its source buffer's (+0xc): the vertex count of the mesh's shared source stream, its positions (the city
    // mesh nodes' rule, world_host_boundary.cpp, oracle-checked by OG-144 on the compile's 1,354 draws).
    const auto type = actor->type();
    if (type != retailSceneMeshType && type != retailSceneSkinnedMeshType && type != retailSceneEmptyType)
        throw std::logic_error("SDefaultNodeEntry::operator< 0x29f205 getRenderVertexCount (vt+0x20) on actor node '" +
                               actor->uid() + "': its class registers no solid entry.");
    const auto* mesh = actor->mesh();
    if (!mesh)
        throw std::logic_error("CColladaMeshSceneNode::getRenderVertexCount 0x2a26cd on actor node '" + actor->uid() +
                               "': getMeshBuffer through a NULL mesh (+0x14c).");
    const auto buffer = reinterpret_cast<std::uintptr_t>(data);
    if (buffer == 0 || buffer > mesh->geometry().buffers.size())
        throw std::logic_error("CColladaMeshSceneNode::getRenderVertexCount 0x2a26cd on actor node '" + actor->uid() +
                               "': getMeshBuffer(data - 1) past the mesh's buffers (data " + std::to_string(buffer) +
                               ").");
    return static_cast<std::int32_t>(mesh->geometry().positions.size());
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

RetailActorDrawList retailActorSceneDrawListWithoutLights(RetailActorScene& scene,
                                                          const RetailActorDeformationPipeline* deformation,
                                                          const RetailMaterialRendererRegistry& registry,
                                                          std::vector<const RetailActorSceneNode*>& lights)
{
    if (deformation && &deformation->scene() != &scene)
        throw std::invalid_argument("Actor deformation pipeline belongs to another scene.");
    Builder builder{deformation, registry, {}, nullptr};
    SwitchOffDraw draw{builder};
    draw.leftOutLights = &lights;
    draw.registerNodes(scene.root());
    draw.render();
    return std::move(builder.list);
}

// OG-286c: the one drawMeshBuffer conversion (Builder::ordinary / Builder::skinned) for a caller with its own driver
// records: the switch-on 3D frame. The SwitchOffDraw driver above reaches the same two members.
void retailActorDrawListMesh(RetailActorDrawList& list, const RetailMaterialRendererRegistry& registry,
                             const RetailActorSceneNode& node, std::size_t buffer, const RetailSceneMatrix& world,
                             const RetailActorMaterial& material)
{
    if (!node.mesh())
        throw std::logic_error("CColladaMeshSceneNode::render 0x2a3040 drawMeshBuffer on actor node '" + node.uid() +
                               "' with no +0x14c mesh.");
    Builder builder{nullptr, registry, std::move(list), nullptr};
    try {
        builder.ordinary(node, *node.mesh(), buffer, world, material);
    } catch (...) {
        list = std::move(builder.list);
        throw;
    }
    list = std::move(builder.list);
}

void retailActorDrawListSkin(RetailActorDrawList& list, const RetailMaterialRendererRegistry& registry,
                             const RetailActorSceneNode& node, std::size_t buffer, const RetailDeformationView& view,
                             const RetailSceneMatrix& world, const RetailActorMaterial& material)
{
    if (!node.mesh())
        throw std::logic_error("irr::collada::CSkinnedMeshSceneNode::render 0x2b2772 drawMeshBuffer on actor node '" +
                               node.uid() + "' with no +0x14c mesh.");
    Builder builder{nullptr, registry, std::move(list), nullptr};
    try {
        builder.skinned(node, *node.mesh(), buffer, view, world, world == retailSceneIdentity, material, 0);
    } catch (...) {
        list = std::move(builder.list);
        throw;
    }
    list = std::move(builder.list);
}

void retailActorDrawListParticles(RetailActorDrawList& list, const RetailMaterialRendererRegistry& registry,
                                  const RetailActorSceneNode& node, const std::vector<RetailParticleVertex>& vertices,
                                  const std::vector<std::uint16_t>& indices, const RetailActorMaterial& material)
{
    Builder builder{nullptr, registry, std::move(list), nullptr};
    try {
        builder.particle(node, vertices, indices, material);
    } catch (...) {
        list = std::move(builder.list);
        throw;
    }
    list = std::move(builder.list);
}
