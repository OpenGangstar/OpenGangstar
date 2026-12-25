#include "world_static_batches.h"
#include "game_assets.h"
#include "retail_batch_grid.h"
#include "retail_billboard.h"
#include "retail_camera.h"
#include "retail_scene.h"
#include "retail_visibility.h"
#include "vertex_transform.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <utility>

using namespace vertexTransform;

CityMaterialMode citySurfaceMaterialMode(const CityMaterial& material, bool placedCity)
{
    const std::string_view texture = material.texture;
    const auto name = texture.substr(texture.find_last_of("/\\") + 1);
    if (placedCity && (name == "props_alpha.tga" || name == "props_alpha_01.tga"))
        return CityMaterialMode::alphaReference;
    return material.mode;
}

namespace {
// GS3DStuff::updateVisibility host over the reconstructed city graph after load step 4.
// Scene-node identities are RetailVisibilityWorld graph indices; `bulletManager` is the
// extra identity of GS3DStuff::s_bulletManager.
class CityVisibilityHost final : public RetailVisibilityHost {
public:
    std::vector<RetailVisibilityGraphNode> graph;
    std::vector<uint8_t> detached;  // compiled by compileBatch and detached by drawAll (CleanParents)
    std::vector<uint8_t> shown;     // ISceneNode::IsVisible
    std::vector<uint32_t> lights;
    uint32_t bulletManager = 0;

    uint32_t type(uint32_t node) const override
    {
        return node == bulletManager ? retailVisibilityUnknownType : graph.at(node).type;
    }
    bool visible(uint32_t node) const override { return shown.at(node) != 0; }
    void setVisible(uint32_t node, bool value) override { shown.at(node) = value; }
    std::vector<uint32_t> children(uint32_t node) const override
    {
        std::vector<uint32_t> result;
        if (node == bulletManager) return result;
        for (const auto child : graph.at(node).children)
            if (!detached[child]) result.push_back(child);
        return result;
    }
    // Production has no original SpawnPoint instances or Box2D static-body host behind this
    // pass yet (VISIBILITY.md): CitySpawnScheduler and the collision terrain keep their paths.
    void updateSpawnPoint(int32_t, uint32_t) override {}
    void destroyCollisionBodies(int32_t) override {}
    void createCollisionBodies(int32_t) override {}
    // No production object is a canonical LevelObject of GameObjectManager list 0, and the
    // sun glow, sky box, player nodes, explosion, blood and impacts have no production scene
    // nodes; the bullet manager exists with no trace children (VISIBILITY.md).
    RetailVisibilityDynamic dynamicScene() override
    {
        RetailVisibilityDynamic scene;
        scene.bulletManager = bulletManager;
        scene.lights = lights;
        return scene;
    }
};

// OG-383: FNV-1a over raw bytes (the billboard pose digest; the float words are hashed bit-exactly).
void cityDigestBytes(uint64_t& h, const void* data, size_t size)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) h = (h ^ bytes[i]) * 0x100000001b3ull;
}

uint64_t cityRenderableDigest(const std::vector<RetailVisibilityEntry>& list)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (const auto& entry : list) {
        const uint32_t value = entry ? *entry : 0xffffffffu;
        for (int i = 0; i < 4; ++i) h = (h ^ ((value >> (8 * i)) & 0xff)) * 0x100000001b3ull;
    }
    return h;
}

// OG-378: the scene manager's root (CSceneManager's own ISceneNode) as the parent of the city's root children on
// the switch-off path. Nothing moves the root: its relative stays the ctor's identity, so its stored +0x24 is the
// identity, and updateAbsolutePosition 0x273141 never recomputes it (parentless, no 0xbf flag bit). The ctor
// leaves 0x40 set (flags 0x240, RetailActorSceneNode) and the first root walk's ISceneNode::OnAnimate 0x273335
// clears it (0x273392); that walk is one of the load loop's Application::_Draw scene updates (every load update
// walks the root, OG-373), so every walk after the load sees it clear. The absolute's definitelyIdentity byte is clear (the ctor's update recomposes).
// RetailWorldSession reads the same three values from its RetailActorGraph root (tests/world_session.cpp checks
// that they are these).
RetailCityScene::RootParent cityStaticBatchesRootParent()
{
    RetailCityScene::RootParent root;
    root.absolute = retailSceneIdentity;
    root.changed = false;
    root.identity = false;
    return root;
}
} // namespace

struct CityStaticBatches::State {
    // City path: its own step-4 city (OG-138). Session-fed (OG-286): none; `grid` is the session's.
    std::unique_ptr<RetailBatchGrid> ownedGrid;
    RetailBatchGrid* grid = nullptr;
    bool sessionFed = false;
    std::vector<Batch> batches;
    size_t firstSurface = 0, endSurface = 0;
    uint32_t indexCapacity = 0;
    Summary summary;
    // City path only: the step-6 visibility arrays and their scene host.
    CityVisibilityHost host;
    std::unique_ptr<RetailVisibilityOctTree> tree;
    std::unique_ptr<RetailVisibilityPass> pass;
    // OG-378: City path only: the live city scene (GS3DStuff::load steps 3 and 4), the one owner of the city's
    // scene-node state on the switch-off path, and the CameraManager camera's stored +0x24 translation its root
    // walk reads (addCameraSceneNode 0x218a45 stores (0,0,0); RetailCameraNode).
    std::unique_ptr<RetailCityScene> scene;
    std::array<float, 3> cameraStored = RetailCameraNode{}.position;
    // world.roots.billboardNodes: the billboard roots the scene passed to draw() must have.
    std::vector<uint32_t> billboardRootNodes;
    // OG-144: one record per drawable billboard mesh node (not 'emty': render() filters those).
    struct BillboardMesh {
        uint32_t node = 0;
        std::shared_ptr<const CityMesh> mesh;  // owned copy: the CityAssets need not outlive the batches
        uint32_t firstVertex = 0;
        size_t firstSurface = 0, surfaceCount = 0;
        std::shared_ptr<CitySurfaceNode> renderNode;
        std::vector<bool> transparent;         // per surface: cityMaterialTransparent(mode)
    };
    std::vector<BillboardMesh> billboardMeshes;
    std::vector<int32_t> billboardMeshOf;      // graph node -> index into billboardMeshes, -1
    Frame frame;
};

CityStaticBatches::CityStaticBatches(const CityAssets& city, WorldDrawData& draw, int32_t windowWidth)
    : state(std::make_unique<State>())
{
    auto& s = *state;
    // GS3DStuff::load steps 3 and 4 as RetailWorldSession's loadCityVisual / buildCity perform them
    // (world_session.cpp), on this path's own live scene (OG-378): loadCityPart per part, step 4's buildWorld
    // under the root, compileBatch's CleanParents of every registered node. The world is the one
    // retailVisibilityCityWorld exports (the same loadPart / buildWorld).
    s.scene = std::make_unique<RetailCityScene>(city);
    for (size_t part = 0; part < city.districts.size(); ++part) s.scene->loadPart(part);
    const auto world = s.scene->buildWorld(cityStaticBatchesRootParent());
    const auto stream = retailBatchCityStream(city, world, windowWidth);
    s.scene->detachCompiled(stream.registeredNodes);
    s.ownedGrid = std::make_unique<RetailBatchGrid>(stream.draws);
    s.grid = s.ownedGrid.get();
    s.tree = std::make_unique<RetailVisibilityOctTree>(world.roots.roots, 20);
    // updateVisibility state after load step 4: BuildRootNodes hid every root, SetVisibility(city,
    // true) showed the city subtree again, and the billboard roots it had moved stay hidden.
    auto& host = s.host;
    host.graph = world.graph;
    host.bulletManager = static_cast<uint32_t>(world.graph.size());
    host.detached.assign(world.graph.size(), 0);
    for (const auto node : stream.registeredNodes) host.detached.at(node) = 1;
    host.shown.assign(world.graph.size() + 1, 1);
    for (const auto node : world.roots.billboardNodes) host.shown.at(node) = 0;
    host.lights = world.lights;
    // Step 6: the visibility arrays over the step-4 tree.
    s.pass = std::make_unique<RetailVisibilityPass>(*s.tree);
    build(city, world, stream, *s.tree, draw);
}

CityStaticBatches::CityStaticBatches(const CityAssets& city, const RetailVisibilityWorld& world,
                                     const RetailBatchCityStream& stream, RetailBatchGrid& grid,
                                     const RetailVisibilityOctTree& tree, WorldDrawData& draw)
    : state(std::make_unique<State>())
{
    // compileBatch appends one segment per batchable draw and drops the others (BATCH_GRID.md).
    if (grid.segments().size() + grid.droppedDraws().size() != stream.draws.size())
        throw std::invalid_argument("CityStaticBatches: the session's batch grid was not compiled from its batch stream.");
    if (world.meshBindings.size() != world.graph.size())
        throw std::invalid_argument("CityStaticBatches: the session's visibility world has no mesh binding per node.");
    auto& s = *state;
    s.grid = &grid;
    s.sessionFed = true;
    build(city, world, stream, tree, draw);
}

void CityStaticBatches::build(const CityAssets& city, const RetailVisibilityWorld& world,
                              const RetailBatchCityStream& stream, const RetailVisibilityOctTree& tree,
                              WorldDrawData& draw)
{
    auto& s = *state;
    const auto& grid = *s.grid;
    auto& summary = s.summary;
    summary.streamDraws = stream.draws.size();
    summary.registeredNodes = stream.registeredNodes.size();
    summary.filteredNodes = stream.filteredGraphNodes.size();
    summary.filteredDraws = stream.filteredNodes;
    summary.textures = stream.textures.size();
    summary.batches = grid.batches().size();
    summary.opaqueBatches = grid.opaqueBatchCount();
    summary.segments = grid.segments().size();
    summary.droppedDraws = grid.droppedDraws().size();
    const auto textureName = [&](uint32_t id) -> std::string {
        if (!id) return {};
        const auto index = (id - 0x0A000000u) / 0x40u;
        if (id < 0x0A000000u || index >= stream.textures.size()) throw std::runtime_error("Unknown batch texture id.");
        return stream.textures[index];
    };
    const auto origin = std::make_shared<CitySurfaceNode>(CitySurfaceNode{{0, 0, 0}});
    s.firstSurface = draw.surfaces.size();
    for (uint32_t b = 0; b < grid.batches().size(); ++b) {
        const auto& batch = grid.batches()[b];
        const auto& buffer = batch.buffer;
        const auto& m = buffer.material;
        for (const auto& matrix : m.textureMatrix)
            if (matrix) throw std::runtime_error("Unsupported compiled batch texture matrix.");
        const auto mode = static_cast<CityMaterialMode>(m.type);
        if (!cityMaterialModeSupported(mode))
            throw std::runtime_error("Unsupported compiled batch material type " + std::to_string(m.type));
        // Vertex layout after quantizeComponents (BATCH_GRID.md "API contract for OG-138").
        if (!buffer.position.offset || buffer.position.type != 6)
            throw std::runtime_error("Compiled batch without float positions.");
        const auto first = static_cast<uint32_t>(draw.vertices.size());
        const auto count = buffer.vertexCount();
        const auto* bytes = buffer.vertices.data();
        const auto read = [&](const RetailBatchComponent& c, uint32_t k, size_t i, std::array<float, 2>& out) {
            const auto* at = bytes + size_t(k) * buffer.stride + *c.offset;
            if (c.type == 2) {
                int16_t v[2];
                std::memcpy(v, at, sizeof v);
                out = {float(v[0]) * buffer.texScale[i][0] + buffer.texBias[i][0],
                       float(v[1]) * buffer.texScale[i][1] + buffer.texBias[i][1]};
            } else if (c.type == 6) {
                std::memcpy(out.data(), at, sizeof out);
            } else {
                throw std::runtime_error("Unsupported compiled batch texture coordinate type.");
            }
        };
        for (uint32_t k = 0; k < count; ++k) {
            CityVertex vertex{};
            std::memcpy(vertex.position.data(), bytes + size_t(k) * buffer.stride + *buffer.position.offset, 12);
            if (buffer.color0.offset) {
                uint32_t word = 0;
                std::memcpy(&word, bytes + size_t(k) * buffer.stride + *buffer.color0.offset, 4);
                vertex.color = retailMaterialRgba(word);
            }
            if (buffer.tex[0].offset) read(buffer.tex[0], k, 0, vertex.uv);
            if (buffer.tex[1].offset) read(buffer.tex[1], k, 1, vertex.auxiliaryUv);
            // normal and reflectionNormal stay zero: the quantized normal slot is never written.
            draw.vertices.push_back(vertex);
        }
        summary.vertices += count;
        if (mode == CityMaterialMode::reflection || mode == CityMaterialMode::transparentReflection)
            ++summary.reflectionBatches;
        const bool twoStage = mode == CityMaterialMode::lightmap || mode == CityMaterialMode::reflection ||
                              mode == CityMaterialMode::transparentReflection;
        if (twoStage && m.texture[1] && !buffer.tex[1].offset) ++summary.missingSecondCoordinates;
        auto surface = cityBatchMaterialSurface(m, textureName);
        surface.primaryStreamPresent = buffer.color0.offset.has_value();
        // The grid node is a scene-root child at the origin; transparent registrations sort
        // with its position (BATCH_GRID.md).
        surface.node = origin;
        const auto capacity = static_cast<uint32_t>(batch.retainedIndices.size());
        s.batches.push_back({draw.surfaces.size(), first, s.indexCapacity, capacity, b < grid.opaqueBatchCount()});
        s.indexCapacity += capacity;
        draw.surfaces.push_back(std::move(surface));
    }
    s.endSurface = draw.surfaces.size();

    summary.octreeNodes = static_cast<size_t>(tree.nodeCount());
    summary.billboardRoots = world.billboardRoots.size();
    summary.customBillboards = static_cast<size_t>(std::count_if(
        world.billboardRoots.begin(), world.billboardRoots.end(), [](const auto& root) { return root.customBillboard; }));
    s.billboardRootNodes = world.roots.billboardNodes;

    // OG-144: billboard subtrees stay attached and dynamic. Each drawable mesh node gets its
    // own surfaces and a vertex range holding the mesh-local vertices; draw() poses them with
    // the stored AbsoluteTransformation the city scene's root walk left (OG-378).
    s.billboardMeshOf.assign(world.graph.size(), -1);
    std::function<void(uint32_t)> collect = [&](uint32_t node) {
        const auto& binding = world.meshBindings[node];
        if (binding.mesh && world.graph[node].type != retailSceneEmptyType) {
            const auto& mesh = *binding.mesh;
            State::BillboardMesh record;
            record.node = node;
            if (!mesh.rawBoundsCm) throw std::runtime_error("Billboard mesh without its SMesh box.");
            record.mesh = std::make_shared<const CityMesh>(mesh);
            record.firstVertex = static_cast<uint32_t>(draw.vertices.size());
            record.firstSurface = draw.surfaces.size();
            record.renderNode = std::make_shared<CitySurfaceNode>(
                CitySurfaceNode{{binding.absolute[12], binding.absolute[13], binding.absolute[14]}});
            for (size_t i = 0; i < mesh.positions.size(); ++i) {
                CityVertex vertex{mesh.positions[i], mesh.texCoords.empty() ? std::array<float, 2>{} : mesh.texCoords[i]};
                if (!mesh.colors.empty()) vertex.color = mesh.colors[i];
                if (!mesh.auxiliaryTexCoords.empty()) vertex.auxiliaryUv = mesh.auxiliaryTexCoords[i];
                if (!mesh.normals.empty()) {
                    vertex.normal = mesh.normals[i];
                    setReflectionNormal(vertex, mesh.normals[i], mesh.floatNormals ? 1.f : 0.f);
                }
                draw.vertices.push_back(vertex);
            }
            for (size_t i = 0; i < mesh.buffers.size(); ++i) {
                const auto material = resolveCityMaterial(city, *binding.scene, *binding.scene, *binding.geometry, mesh, i);
                const auto mode = citySurfaceMaterialMode(material, true);
                if (!cityMaterialModeSupported(mode))
                    throw std::runtime_error("Unsupported billboard material mode " +
                                             std::to_string(static_cast<uint32_t>(mode)));
                const bool alphaTest = mode == CityMaterialMode::alphaReference;
                CitySurface surface{static_cast<uint32_t>(draw.indices.size()),
                                    static_cast<uint32_t>(mesh.buffers[i].indices.size()), material.texture,
                                    {1, 1, 1, alphaTest ? 0.5f : 0.f}, 0, UINT32_MAX, false};
                surface.materialMode = mode;
                surface.material = material.state;
                surface.primaryStreamPresent = !mesh.colors.empty();
                surface.node = record.renderNode;
                surface.additionalTextures = material.additionalTextures;
                surface.textureTransforms = material.textureTransforms;
                record.transparent.push_back(cityMaterialTransparent(mode));
                for (const auto index : mesh.buffers[i].indices) draw.indices.push_back(record.firstVertex + index);
                draw.surfaces.push_back(std::move(surface));
            }
            record.surfaceCount = draw.surfaces.size() - record.firstSurface;
            summary.billboardVertices += mesh.positions.size();
            summary.billboardSurfaces += record.surfaceCount;
            s.billboardMeshOf[node] = static_cast<int32_t>(s.billboardMeshes.size());
            s.billboardMeshes.push_back(std::move(record));
        }
        for (const auto child : world.graph[node].children) collect(child);
    };
    for (const auto root : world.roots.billboardNodes) collect(root);
    summary.billboardMeshNodes = s.billboardMeshes.size();
    s.endSurface = draw.surfaces.size();
}

CityStaticBatches::~CityStaticBatches() = default;

const std::vector<CityStaticBatches::Batch>& CityStaticBatches::batches() const { return state->batches; }
size_t CityStaticBatches::firstSurface() const { return state->firstSurface; }
size_t CityStaticBatches::endSurface() const { return state->endSurface; }
uint32_t CityStaticBatches::indexCapacity() const { return state->indexCapacity; }
const CityStaticBatches::Summary& CityStaticBatches::summary() const { return state->summary; }
bool CityStaticBatches::sessionFed() const { return state->sessionFed; }

const RetailVisibilityHost& CityStaticBatches::cityVisibilityHost() const
{
    if (state->sessionFed)
        throw std::logic_error("CityStaticBatches: a session-fed instance has no City visibility host; the session's "
                               "is RetailWorldSession::visibilityHost() (K23).");
    return state->host;
}

const RetailCityScene& CityStaticBatches::cityScene() const
{
    if (state->sessionFed)
        throw std::logic_error("CityStaticBatches: a session-fed instance owns no city scene; the session's is "
                               "RetailWorldSession::cityScene() (OG-373).");
    return *state->scene;
}

const std::array<float, 3>& CityStaticBatches::cameraStoredPosition() const
{
    if (state->sessionFed)
        throw std::logic_error("CityStaticBatches: a session-fed instance walks no root; the session's camera +0x24 "
                               "is RetailWorldSessionBoundary::cameraAbsolute().");
    return state->cameraStored;
}

CitySurface cityBatchMaterialSurface(const RetailBatchMaterial& m, const std::function<std::string(uint32_t)>& textureName)
{
    const auto mode = static_cast<CityMaterialMode>(m.type);
    if (!cityMaterialModeSupported(mode))
        throw std::runtime_error("Unsupported SMaterial type " + std::to_string(m.type) + " for a city surface.");
    if (m.texture[2] || m.texture[3] || m.textureMatrix[2] || m.textureMatrix[3])
        throw std::logic_error("An SMaterial with layer 2 / 3 textures has no city surface stage.");
    CitySurface surface{0, 0, textureName(m.texture[0]),
                        {1, 1, 1, mode == CityMaterialMode::alphaReference ? 0.5f : 0.f}, 0, UINT32_MAX, false};
    surface.materialMode = mode;
    RetailMaterialState material;
    material.vertexColorControl = m.word0;
    material.flags = m.flags;
    material.ambient = m.ambient;
    material.emissive = m.emissive;
    material.specular = m.specular;
    material.diffuse = m.diffuse;
    material.dirtyFlags = m.dirty;
    surface.material = material;
    if (m.texture[1]) surface.additionalTextures = {textureName(m.texture[1])};
    for (size_t t = 0; t < 2; ++t) {
        if (!m.textureMatrix[t]) continue;
        // retailCityMeshMaterialWords' packing of a CityTextureTransform: rows 0..2 of columns 0 and 1.
        const auto& a = m.textureMatrix[t]->m;
        if (a[2] != 0 || a[3] != 0 || a[6] != 0 || a[7] != 0 || a[10] != 1 || a[11] != 0 || a[12] != 0 ||
            a[13] != 0 || a[14] != 0 || a[15] != 1)
            throw std::logic_error("An SMaterial texture matrix beyond the 2D texture transform of a city surface.");
        surface.textureTransforms[t] = {a[0], a[4], a[8], a[1], a[5], a[9]};
    }
    return surface;
}

std::optional<CityStaticBatches::BillboardMeshRange> CityStaticBatches::billboardMesh(uint32_t node) const
{
    const auto& s = *state;
    if (node >= s.billboardMeshOf.size() || s.billboardMeshOf[node] < 0) return std::nullopt;
    const auto& record = s.billboardMeshes[static_cast<size_t>(s.billboardMeshOf[node])];
    return BillboardMeshRange{record.mesh.get(), record.firstVertex, record.firstSurface, record.surfaceCount};
}

void poseCityBillboardMesh(const CityMesh& mesh, const std::array<float, 16>& absolute, CityVertex* vertices)
{
    const auto transform = affine(absolute);
    const auto normals = normalTransform(transform);
    for (size_t i = 0; i < mesh.positions.size(); ++i) {
        auto& v = vertices[i];
        v.position = point(transform, mesh.positions[i]);
        if (!mesh.normals.empty()) {
            v.normal = direction(normals, mesh.normals[i]);
            setReflectionNormal(v, direction(transform, mesh.normals[i]), mesh.floatNormals ? 1.f : 0.f);
        }
    }
}

const CityStaticBatches::Frame& CityStaticBatches::update(const RetailVisibilityCamera& camera, uint32_t tick,
                                                          uint32_t elapsedMs, CityVertex* vertices)
{
    auto& s = *state;
    if (s.sessionFed)
        throw std::logic_error("CityStaticBatches::update on a session-fed instance: GS3DStuff::updateVisibility "
                               "0x2dd7e1 is the session's (RetailWorldSession::updateVisibility); draw its frame "
                               "with draw().");
    // GS3DStuff::update: updateVisibility with the camera's view-frustum box.
    const auto& visibility = s.pass->update(s.host, retailVisibilityFrustum(camera).boundingBox, elapsedMs);
    // OG-378: Application::_Draw's CCustomSceneManager::update root walk, its billboard-root children in the
    // root's Children order (BuildRootNodes'): CustomBillboardSceneNode::OnAnimate 0x2f800d (or a DefaultFactory
    // root's ISceneNode::OnAnimate 0x273335) on the live scene, IsVisible below the root from updateVisibility's
    // host. A visible one reads CameraManager::getInstance()->getCamera() (0x2f8058): getAbsolutePosition (vt+0xb8,
    // ISceneNode 0x273b3d: the camera's stored +0x24 translation, which the camera's own OnAnimate stores after the
    // billboard roots) and getTarget (vt+0x11c, CCameraSceneNode 0x25627d: +0x150, live).
    const auto root = cityStaticBatchesRootParent();
    const auto view = [&] {
        RetailCityScene::BillboardCamera result;
        result.position = s.cameraStored;
        result.target = camera.target;
        return result;
    };
    for (size_t i = 0; i < s.scene->billboardRootCount(); ++i)
        s.scene->animateBillboardRoot(i, tick, root, s.host, view);
    // The camera's ISceneNode::OnAnimate 0x273335 (a later root child): updateAbsolutePosition stores
    // mult34(root absolute, relative); the root's identity absolute (byte clear) keeps the translation.
    s.cameraStored = camera.position;
    return draw(visibility, *s.scene, camera, tick, vertices);
}

const CityStaticBatches::Frame& CityStaticBatches::draw(const RetailVisibilityFrame& visibility,
                                                        const RetailCityScene& scene,
                                                        const RetailVisibilityCamera& camera, uint32_t tick,
                                                        CityVertex* vertices)
{
    auto& s = *state;
    if (scene.billboardRootCount() != s.billboardRootNodes.size())
        throw std::invalid_argument("CityStaticBatches::draw: the city scene is not the one this world was exported from.");
    for (size_t i = 0; i < s.billboardRootNodes.size(); ++i)
        if (scene.billboardRootNode(i) != s.billboardRootNodes[i])
            throw std::invalid_argument("CityStaticBatches::draw: the city scene is not the one this world was exported from.");
    const auto frustum = retailVisibilityFrustum(camera);
    // OG-378: drawAll runs no OnAnimate: the scene's root walk (CCustomSceneManager::update) already ran
    // CustomBillboardSceneNode::OnAnimate on every billboard root. Count the CustomBillboardSceneNodes it showed.
    size_t animated = 0;
    for (size_t i = 0; i < scene.billboardRootCount(); ++i)
        if (const auto* billboard = scene.customBillboard(i); billboard && billboard->visible()) ++animated;
    const auto& batches = s.grid->frame(frustum, tick);
    s.frame.batches = &batches;
    s.frame.visibility = &visibility;
    s.frame.drawListDigest = retailBatchFrameDigest(batches);
    s.frame.renderableDigest = cityRenderableDigest(visibility.renderables);
    s.frame.animatedBillboards = animated;
    // OnRegisterSceneNode of the renderables after the grid node: every billboard mesh node
    // the pass returned (it set them visible) registers each buffer unless isCulled
    // (EAC_FRUSTUM_BOX: SViewFrustum::intersects with the transformed mesh box).
    s.frame.billboardDraws.clear();
    s.frame.posedVertices.clear();
    // OG-383: billboardDigest hashes, per registered billboard mesh node in registration order, the node, its
    // stored AbsoluteTransformation (16 float words), its posed vertices (when `vertices` is given) and its draws.
    uint64_t billboardDigest = 0xcbf29ce484222325ull;
    for (const auto& entry : visibility.renderables) {
        if (!entry || *entry >= s.billboardMeshOf.size() || s.billboardMeshOf[*entry] < 0) continue;
        auto& record = s.billboardMeshes[static_cast<size_t>(s.billboardMeshOf[*entry])];
        // The node's stored AbsoluteTransformation (+0x24) as the scene's walk left it
        // (getTransformedBoundingBox, render's setTransform(ETS_WORLD)).
        const auto stored = scene.exportedNode(record.node).absolute;
        if (!stored)
            throw std::logic_error("CColladaMeshSceneNode::OnRegisterSceneNode of billboard mesh node " +
                                   std::to_string(record.node) + ": its stored AbsoluteTransformation is not "
                                   "determined by the city scene model (RetailCityScene).");
        const auto& A = *stored;
        if (!record.mesh->rawBoundsCm) throw std::runtime_error("Billboard mesh without its SMesh box.");
        const auto box = retailSceneTransformBoxEx(A, *record.mesh->rawBoundsCm);
        if (!retailBatchFrustumIntersects(frustum, {box[0], box[1]})) continue;
        cityDigestBytes(billboardDigest, &record.node, sizeof record.node);
        cityDigestBytes(billboardDigest, A.data(), sizeof(float) * A.size());
        if (vertices) {
            poseCityBillboardMesh(*record.mesh, A, vertices + record.firstVertex);
            s.frame.posedVertices.push_back({record.firstVertex, static_cast<uint32_t>(record.mesh->positions.size())});
            // The words the pose writes: position, normal and reflectionNormal.
            for (size_t i = 0; i < record.mesh->positions.size(); ++i) {
                const auto& v = vertices[record.firstVertex + i];
                cityDigestBytes(billboardDigest, v.position.data(), sizeof v.position);
                cityDigestBytes(billboardDigest, v.normal.data(), sizeof v.normal);
                cityDigestBytes(billboardDigest, v.reflectionNormal.data(), sizeof v.reflectionNormal);
            }
        }
        record.renderNode->origin = {A[12], A[13], A[14]};
        for (size_t k = 0; k < record.surfaceCount; ++k) {
            const auto surface = record.firstSurface + k;
            s.frame.billboardDraws.push_back({surface, record.transparent[k]});
            const uint64_t surfaceWord = surface;
            const uint8_t transparentByte = record.transparent[k] ? 1 : 0;
            cityDigestBytes(billboardDigest, &surfaceWord, sizeof surfaceWord);
            cityDigestBytes(billboardDigest, &transparentByte, sizeof transparentByte);
        }
    }
    s.frame.billboardDigest = billboardDigest;
    return s.frame;
}
