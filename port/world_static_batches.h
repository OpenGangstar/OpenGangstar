#pragma once

// The compiled static city (the batch grid's vertices and surfaces) as the renderer draws it, and the vertex and
// surface records of every draw.

#include "bres_material.h"
#include "retail_material.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

struct CityAssets;
struct CityMesh;

struct CityVertex {
    std::array<float, 3> position;
    std::array<float, 2> uv;
    std::array<float, 4> color{1, 1, 1, 1};
    std::array<float, 3> normal{};
    std::array<float, 2> auxiliaryUv{};
    // Raw model-linear normal for original software texgen; w records float32 source availability.
    std::array<float, 4> reflectionNormal{};
};

struct CityBounds {
    std::array<float, 3> minimum, maximum;
};

struct CitySurfaceNode {
    std::array<float, 3> origin;
    int32_t renderingLayer = 0;
    float cameraOffset = 0;
};

CityMaterialMode citySurfaceMaterialMode(const CityMaterial& material, bool placedCity);

using CityCameraMatrix = std::array<std::array<float, 4>, 4>;

struct CitySurface {
    uint32_t firstIndex;
    uint32_t indexCount;
    std::string texture;
    std::array<float, 4> tintAndCutoff;
    uint32_t startMs;
    uint32_t endMs;
    bool player;
    bool vehicleInterior = false;
    bool vehicleExterior = false;
    bool vehicle = false;
    std::optional<CityBounds> bounds;
    std::optional<size_t> payphoneActor;
    CityMaterialMode materialMode = CityMaterialMode::solid;
    std::shared_ptr<CitySurfaceNode> node;
    std::vector<std::string> additionalTextures;
    std::array<CityTextureTransform, 2> textureTransforms{
        cityIdentityTextureTransform, cityIdentityTextureTransform};
    std::optional<RetailMaterialState> material; // Actual resolved mutable state; absent for independent UI/particle producers.
    bool primaryStreamPresent = false;
};

// What the renderer draws: the vertices, the indices over them and the surfaces over the indices.
struct WorldDrawData {
    std::vector<CityVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<CitySurface> surfaces;
};

// OG-185: the one triangle rule shared by city_view's appendScene and retailActorSceneDrawList
// (SKINNING.md "Zero-weight vertices"). CColladaSkinnedMesh::skin leaves a vertex whose
// influences total zero nonfinite (0 * inf), and the original GL draw shows no triangle using
// it; Vulkan's result for a nonfinite position is not relied on. Appends the triangle list
// `indices` (source vertices [firstVertex, endVertex), drawn at base + index - firstVertex) to
// `out`, leaving out every triangle with a nonfinite `position(sourceIndex)`. Returns the number
// of indices appended.
template<class Position>
uint32_t cityAppendDrawnTriangles(std::vector<uint32_t>& out, const std::vector<uint16_t>& indices, uint32_t base,
                                  size_t firstVertex, size_t endVertex, const Position& position)
{
    if (indices.size() % 3) throw std::runtime_error("Actor mesh buffer is not a triangle list.");
    const auto first = out.size();
    for (size_t triangle = 0; triangle < indices.size(); triangle += 3) {
        bool finite = true;
        for (size_t corner = triangle; corner < triangle + 3; ++corner) {
            const auto index = indices[corner];
            if (index < firstVertex || index >= endVertex)
                throw std::runtime_error("Actor mesh buffer index outside its prepared vertex range.");
            for (const float component : position(index)) finite = finite && std::isfinite(component);
        }
        if (!finite) continue;
        for (size_t corner = triangle; corner < triangle + 3; ++corner)
            out.push_back(base + static_cast<uint32_t>(indices[corner] - firstVertex));
    }
    return static_cast<uint32_t>(out.size() - first);
}

// OG-138: the original static city renderer as the production draw source.
// GS3DStuff::load step 4 compiles every collected city mesh node into one
// CBatchGridSceneNode (retail_batch_grid, BATCH_GRID.md) and each frame
// GS3DStuff::updateVisibility (retail_visibility, VISIBILITY.md) and the grid's
// OnRegisterSceneNode select what is drawn. The constructor builds both once at load
// and appends, per compiled batch, its vertices (expanded from the quantized batch
// layout: world-space float position, int16 texcoords * texScale + texBias, literal
// color0, the never-written normal slot ignored) and one CitySurface carrying the
// batch SMaterial. Indices are per frame: each registration's draws index the batch
// vertices with u16 values relative to `firstVertex`.
struct RetailBatchCityStream;
struct RetailBatchFrame;
struct RetailVisibilityCamera;
struct RetailVisibilityFrame;
struct RetailVisibilityWorld;
class RetailBatchGrid;
class RetailCityScene;
class RetailVisibilityHost;
class RetailVisibilityOctTree;

class CityStaticBatches {
public:
    // The City path: windowWidth is sWindowWidth at load step 4 (the surface width; drawAll sorts
    // above 800). It builds its own step-3 / step-4 city on a RetailCityScene it owns (OG-378: loadPart per
    // part, buildWorld, retailBatchCityStream, compileBatch's detachCompiled, RetailBatchGrid,
    // OctTreeAABB(city, 20)), the step-6 visibility arrays and a scene host (CityVisibilityHost) for update().
    // The switch-off CityRender has no RetailWorldSession, so that scene is the one owner of the city's
    // scene-node state on this path (cityScene()).
    CityStaticBatches(const CityAssets& city, WorldDrawData& draw, int32_t windowWidth);
    // OG-286: fed from the world session (RetailWorldSession::city(), visibilityWorld(), batchStream(),
    // batchGrid() and octTree(): GS3DStuff::load step 4's objects). The grid is borrowed: its
    // CBatchGridSceneNode::OnRegisterSceneNode records persist in the session's object, the world's
    // one compiled grid node. It builds no visibility pass of its own: GS3DStuff::update runs
    // GS3DStuff::updateVisibility 0x2dd7e1 (RetailWorldSession::updateVisibility over the K23 host)
    // and the frame is drawn with draw(). `world`, `stream` and `tree` must be the ones `grid` was
    // compiled with; all of them must outlive this object.
    CityStaticBatches(const CityAssets& city, const RetailVisibilityWorld& world, const RetailBatchCityStream& stream,
                      RetailBatchGrid& grid, const RetailVisibilityOctTree& tree, WorldDrawData& draw);
    ~CityStaticBatches();
    CityStaticBatches(const CityStaticBatches&) = delete;
    CityStaticBatches& operator=(const CityStaticBatches&) = delete;

    struct Batch {
        size_t surface;          // draw.surfaces index of the batch material
        uint32_t firstVertex;    // draw.vertices index of batch vertex 0
        uint32_t indexRegion;    // u16 element offset of this batch's per-frame index range
        uint32_t indexCapacity;  // retained index count (upper bound of one frame's list)
        bool opaque;             // batch index < opaqueBatchCount()
    };
    const std::vector<Batch>& batches() const;
    size_t firstSurface() const;
    size_t endSurface() const;
    uint32_t indexCapacity() const;

    struct Summary {
        size_t streamDraws = 0, registeredNodes = 0, filteredNodes = 0, filteredDraws = 0, textures = 0;
        size_t batches = 0, opaqueBatches = 0, segments = 0, vertices = 0, droppedDraws = 0;
        size_t billboardRoots = 0, customBillboards = 0, octreeNodes = 0;
        size_t reflectionBatches = 0, missingSecondCoordinates = 0;
        size_t billboardMeshNodes = 0, billboardSurfaces = 0, billboardVertices = 0;
    };
    const Summary& summary() const;

    struct Frame {
        const RetailBatchFrame* batches = nullptr;          // grid.frame registrations, original order
        const RetailVisibilityFrame* visibility = nullptr;  // updateVisibility renderables, original order
        uint64_t drawListDigest = 0;                        // retailBatchFrameDigest(*batches)
        uint64_t renderableDigest = 0;
        // OG-383: the billboard pose (draw(): per registered billboard mesh node, its stored
        // AbsoluteTransformation, posed vertices and draws). drawListDigest covers none of them.
        uint64_t billboardDigest = 0;
        size_t animatedBillboards = 0;                      // CustomBillboardSceneNodes the scene's last walk showed
        // OG-144: billboard subtrees are not compiled (BATCH_GRID.md); the visibility pass
        // returns them as renderables and their mesh nodes register after the batch grid
        // node. One entry per registered mesh buffer, registration order; `transparent`
        // entries join the transparent list.
        struct BillboardDraw { size_t surface; bool transparent; };
        std::vector<BillboardDraw> billboardDraws;
        // Vertex ranges [first, first + count) rewritten this frame (camera-facing pose).
        std::vector<std::pair<uint32_t, uint32_t>> posedVertices;
    };
    // One original frame (City path only; throws for a session-fed instance):
    //  1. GS3DStuff::update's updateVisibility over this object's pass and CityVisibilityHost (camera frustum
    //     box, elapsedMs);
    //  2. Application::_Draw's CCustomSceneManager::update root walk over the city's billboard roots (OG-378):
    //     RetailCityScene::animateBillboardRoot of each, in BuildRootNodes order, with `tick` as the walk time,
    //     the scene manager root as their parent (cityStaticBatchesRootParent) and the CameraManager camera's
    //     stored +0x24 translation (cameraStoredPosition: the value the previous walk's camera OnAnimate
    //     stored, because the camera follows the billboard roots in the root's Children) with its live target;
    //  3. the camera's own OnAnimate: its stored +0x24 translation becomes `camera.position`;
    //  4. draw() over this object's scene.
    // `tick` stands for both os::Timer::TickCount and the walk's virtual time on the switch-off path (the
    // batchTick stand-in, SCENE_MANAGER.md; OG-290 retires it). The city node and light walks are not composed
    // here: nothing on this path reads their state. `vertices` is the WorldDrawData vertex array the billboard
    // ranges live in (posed in place).
    const Frame& update(const RetailVisibilityCamera& camera, uint32_t tick, uint32_t elapsedMs,
                        CityVertex* vertices = nullptr);
    // OG-286 / OG-378: the drawAll half of the frame (GS3DStuff::draw). `visibility` is this frame's
    // GS3DStuff::updateVisibility result. `scene` is the owner of the city's scene-node state whose root walk
    // already ran CustomBillboardSceneNode::OnAnimate this frame (RetailWorldSession::cityScene() on the
    // session, cityScene() on the City path); draw() runs no OnAnimate of its own. Then the batch grid's
    // OnRegisterSceneNode / render with `tick`, then the registered billboard mesh nodes at the stored
    // AbsoluteTransformation `scene` holds for them (a node whose value the scene model cannot determine
    // throws). `scene` must be the one this object's world was exported from (its billboard roots are
    // checked). The returned frame's `visibility` points at `visibility`.
    const Frame& draw(const RetailVisibilityFrame& visibility, const RetailCityScene& scene,
                      const RetailVisibilityCamera& camera, uint32_t tick, CityVertex* vertices = nullptr);
    // The City path's live city scene (throws for a session-fed instance: the session's is
    // RetailWorldSession::cityScene()).
    const RetailCityScene& cityScene() const;
    // The CameraManager camera's stored +0x24 translation as the City path's last root walk left it (before
    // the first walk: addCameraSceneNode 0x218a45's (0,0,0)).
    const std::array<float, 3>& cameraStoredPosition() const;
    // The City path's scene host (throws for a session-fed instance).
    const RetailVisibilityHost& cityVisibilityHost() const;
    bool sessionFed() const;
    // OG-286b: the drawable billboard mesh node `node` (its graph identity) as build() appended it: the mesh, its
    // vertex range (mesh-local until posed) and its surfaces, one per mesh buffer in buffer order. nullopt for any
    // other node.
    struct BillboardMeshRange {
        const CityMesh* mesh = nullptr;
        uint32_t firstVertex = 0;
        size_t firstSurface = 0, surfaceCount = 0;
    };
    std::optional<BillboardMeshRange> billboardMesh(uint32_t node) const;

private:
    struct State;
    std::unique_ptr<State> state;
    // The batch vertices / surfaces, the billboard records and the summary (both constructors).
    void build(const CityAssets& city, const RetailVisibilityWorld& world, const RetailBatchCityStream& stream,
               const RetailVisibilityOctTree& tree, WorldDrawData& draw);
};

// OG-286b: the CitySurface of an SMaterial word image (RetailBatchMaterial, retail_batch_grid.h): the material type as
// the city material mode (an unsupported one throws), the layer-0 / layer-1 textures by name (`textureName` of the
// identity; a layer-2 / layer-3 texture throws), their texture matrices as texture transforms (a matrix beyond the
// 2D rows CityTextureTransform holds throws), the alpha-reference cutoff and the colour / flag words as its
// RetailMaterialState. The vertex streams, ranges and scene node are the caller's. CityStaticBatches' compiled batches
// and the switch-on frame's mesh draws build their surfaces through it.
struct RetailBatchMaterial;
CitySurface cityBatchMaterialSurface(const RetailBatchMaterial& material,
                                     const std::function<std::string(uint32_t)>& textureName);
// OG-286b: a billboard mesh's vertices at a stored AbsoluteTransformation (CColladaMeshSceneNode::render's
// setTransform(ETS_WORLD, +0x24)): positions, normals and reflection normals written to `vertices` (the range
// CityStaticBatches::billboardMesh names). Both frames pose their billboard mesh draws through it.
void poseCityBillboardMesh(const CityMesh& mesh, const std::array<float, 16>& absolute, CityVertex* vertices);
