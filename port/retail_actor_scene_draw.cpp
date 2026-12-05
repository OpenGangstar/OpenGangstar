#include "retail_actor_scene_draw.h"

#include "retail_actor_deformation.h"
#include "retail_actor_scene.h"
#include "retail_material.h"

#include <cmath>
#include <cstring>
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

    struct Pending {
        RetailActorSceneNode* node;
        size_t buffer;
        uint32_t flags;
    };
    std::vector<Pending> solid, transparent;
    uint32_t registerFlags = 0; // The entry being rendered's step-0 result.
    bool transparentList = false; // The drawAll list of the entry being rendered.

    // CSceneManager::collectAllNodes 0x219535: preorder over every child (no visibility test),
    // appending each node whose getType is not emty, dmmy, daen or smgr. Animated nodes also join
    // a second list (+0x3c0) that registration does not read. `nested`: the node is below a nested
    // scene edge (an ISceneNode::addChild 0x273479 grab, SCENE_GRAPH.md), i.e. of another scene.
    struct Collected {
        RetailActorSceneNode* node;
        bool nested;
    };
    static void collect(RetailActorSceneNode& node, std::vector<Collected>& nodes, bool nested)
    {
        const auto type = node.type();
        if (type != retailSceneEmptyType && type != 0x796d6d64 && type != 0x6e656164 && type != 0x72676d73)
            nodes.push_back({&node, nested});
        for (auto* child : node.children()) collect(*child, nodes, nested || child->edgeGrabbed());
    }

    // CSceneManager::OnRegisterSceneNode 0x219ac5 / CCustomSceneManager 0x2d7a59 call each
    // collected node's vt+0x10 in list order (ISceneNode's own is `bx lr` 0x272871). For a mesh
    // node that is CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09: hierarchical +0x12c
    // visibility and a mesh, then (not culled) per buffer: byte9 = 1,
    // onPrepareBufferForRendering(0, driver, i), and registration in the material's pass when it
    // returned 4 or 16. A plain IColladaMesh returns 16 (0x2b2e11).
    void registerNodes(RetailActorSceneNode& root)
    {
        std::vector<Collected> collected;
        collect(root, collected, false);
        for (const auto& entry : collected) registerNode(*entry.node, entry.nested);
    }

    void registerNode(RetailActorSceneNode& node, bool nested)
    {
        const bool skin = node.type() == retailSceneSkinnedMeshType;
        if (!skin && node.type() != retailSceneMeshType) {
            // CRootSceneNode::OnRegisterSceneNode 0x29c495 (camera box test, OnAnimate) is the
            // caller's (header). CustomBillboardSceneNode inherits it (OG-231).
            if (node.type() == retailActorRootType) return;
            // particle_system::CForceSceneNode: ISceneNode::OnRegisterSceneNode 0x272871 (`bx lr`).
            if (node.type() == retailActorForceType) return;
            if (node.type() == retailActorParticleType) {
                // CParticleSystemSceneNode::OnRegisterSceneNode 0x2a6261: no visibility test;
                // registerNodeForRendering(node, getMaterial(0), 0, 6): CSceneManager 0x2196fc's
                // pass-6 case 0x219724 tests isCulled (vt+0x174; culling is the caller's) and then
                // (0x219896 -> 0x21980e) pushes a TransparentNodeEntry onto +0x1c4 with no material
                // test. Only pass 3 (0x2197d0) consults isTransparent.
                transparent.push_back({&node, 0, 0});
                return;
            }
            if (node.type() == retailActorLightType)
                throw std::runtime_error("CLightSceneNode::OnRegisterSceneNode 0x259335 (doLightRecalc, ESNRP_LIGHT "
                                         "registration) and render 0x2596e1 (driver dynamic light) are not ported.");
            throw std::runtime_error("Unsupported collected actor scene-node type.");
        }
        if (!node.visible()) return;
        if (auto* mesh = node.mesh()) {
            if (!skin && mesh->morphRuntime())
                throw std::runtime_error("Ordinary actor mesh node over a morph resource is not ported.");
            if (skin && nested)
                throw std::runtime_error("Nested scene skin node drawn through a parent scene's draw list: it needs its "
                                         "own scene's RetailActorDeformationPipeline (unported, SCENE_GRAPH.md).");
            if (skin && !deformation)
                throw std::runtime_error("Actor skin node drawn without its RetailActorDeformationPipeline.");
            const auto buffers = mesh->geometry().buffers.size();
            if (skin && deformation->process(*mesh).bufferCount() != buffers)
                throw std::runtime_error("Actor skin process buffer count differs from its geometry.");
            // 0x2a2a32..0x2a2b74: while +0x155 is set, onMaterialChanged 0x2a2dd9 refills the +0x174
            // pass cache from the live material types, then +0x155 = 0 (before the driver / isCulled
            // tests, which pass here).
            const auto& passes = refreshRetailActorMaterialPasses(node, registry);
            for (size_t buffer = 0; buffer < buffers; ++buffer) {
                mesh->setBufferByte9(buffer, 1);
                const auto flags = skin ? deformation->process(*mesh).prepare(0, buffer) : 16u;
                if (flags == 5)
                    throw std::runtime_error("Actor mesh registration result 5 (mesh vt+0xc) is not ported.");
                if (flags != 4 && flags != 16) continue;
                if (buffer >= node.materialCount())
                    throw std::runtime_error("Actor mesh buffer has no node material (ReadOnlyMaterials is not modelled).");
                // 0x2a2b36..0x2a2b48: registerNodeForRendering in pass 6 when +0x174[i] is set, else 4.
                // The cache, not the live type: setChildrenMaterialType 0x2f7c71 changes a type
                // without notifyMaterialChanged, and a material shared with another node changes
                // under that node's cache (MATERIAL_RENDERERS.md "Material type setter").
                (passes.transparent.at(buffer) ? transparent : solid).push_back({&node, buffer, flags});
            }
        }
    }

    // CCustomSceneManager::drawAll: the solid list, then the transparent list, each in
    // registration order (vulkan.cpp applies the sWindowWidth > 800 sorts to the queued surfaces).
    void render()
    {
        for (const auto* pass : {&solid, &transparent})
            for (const auto& entry : *pass) {
                registerFlags = entry.flags;
                transparentList = pass == &transparent;
                if (entry.node->type() == retailActorParticleType)
                    particle(*entry.node);
                else if (entry.node->type() == retailSceneSkinnedMeshType)
                    skinned(*entry.node, *entry.node->mesh(), entry.buffer);
                else
                    ordinary(*entry.node, *entry.node->mesh(), entry.buffer);
            }
    }
};

} // namespace

RetailActorDrawList retailActorSceneDrawList(RetailActorScene& scene,
                                             const RetailActorDeformationPipeline* deformation,
                                             const RetailMaterialRendererRegistry& registry)
{
    if (deformation && &deformation->scene() != &scene)
        throw std::invalid_argument("Actor deformation pipeline belongs to another scene.");
    Builder builder{deformation, registry, {}, nullptr, {}, {}, 0};
    builder.registerNodes(scene.root());
    builder.render();
    return std::move(builder.list);
}

RetailActorDrawList retailActorSceneDrawList(RetailActorScene& scene,
                                             const RetailActorDeformationPipeline* deformation,
                                             const RetailMaterialRendererRegistry& registry,
                                             const std::optional<std::array<float, 16>>& activeCameraView)
{
    if (deformation && &deformation->scene() != &scene)
        throw std::invalid_argument("Actor deformation pipeline belongs to another scene.");
    Builder builder{deformation, registry, {}, &activeCameraView, {}, {}, 0};
    builder.registerNodes(scene.root());
    builder.render();
    return std::move(builder.list);
}
