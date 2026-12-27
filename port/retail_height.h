#pragma once

#include "navigation_loader.h"
#include "retail_physics.h"

#include <array>
#include <memory>
#include <vector>

class RetailJumpController;

using RetailHeightPoint = std::array<float, 3>;

// Original PhysicAttributes::SegmentsIntersect 0x3196fd (the XY segment test the height core and
// IntersectSegmentWithHeightMap 0x31b9a9 share). Collinearity does not test projected overlap.
bool retailHeightSegmentsIntersect(const RetailHeightPoint& a, const RetailHeightPoint& b,
                                   const RetailHeightPoint& c, const RetailHeightPoint& d);

// A native host view, not an ARM scene-node layout. type is the actual runtime
// node tag; the two original mesh tags are 0x6d656164 and 0x73656164. Other types
// traverse children without inspecting mesh/bounds. A recognized type needs mesh.
// Supply the node's raw bbox and actual absolute translation, not a transformed
// bbox or a guessed scene-matrix conversion. Query Z does not rank candidates.
// Nodes, child pointers and meshes outlive their terrain/controllers. Type, mesh
// and child topology stay fixed; bounds and absolute translation may be updated
// by the host between serial queries, and are read afresh at original query sites.
// The complete view is read-only during each query.
struct RetailHeightSceneNode {
    std::uint32_t type = 0;
    const CityMesh* mesh = nullptr;
    std::array<RetailHeightPoint, 2> boundsCm{};
    RetailHeightPoint absoluteTranslationCm{};
    std::vector<const RetailHeightSceneNode*> children;
};

struct RetailHeightState {
    CityNavigation::TriangleRef triangle{UINT16_MAX, UINT16_MAX};
    bool hasHeightmap = false;
    std::array<RetailHeightPoint, 3> vertices{};
    RetailHeightPoint normal{};
    bool changed = false;
    RetailHeightPoint cached{0, 0, 999999.f};
    bool onGround = true;
    bool wasOnGround = true;
    const RetailHeightSceneNode* selectedNode = nullptr;
    // Original PhysicInfo Reset's random-edge cursor; independent of the live
    // selected height triangle and lane-7 query visitation words.
    struct RandomEdge {
        std::uint16_t edge = UINT16_MAX;
        CityNavigation::TriangleRef triangle{UINT16_MAX, UINT16_MAX};
        std::uint16_t laneOrdinal = 1;
        bool intersectionSeen = false;
    } randomEdge;
};

// Immutable decoded mesh/navigation inputs outlive this shared terrain context.
// Native node views are borrowed with the live-property contract above. Visitation
// words are copied from lane 7; neither asset bytes nor roadFlags are mutated.
// Queries are serial, as in the original shared terrain generation protocol.
// The caller must use exactly one shared terrain context per native world and
// keep its controllers in that world. Group indices are unique within this
// context only; separate contexts in the same world would duplicate groups.
class RetailHeightTerrain {
  public:
    RetailHeightTerrain(const CityMesh&, const CityNavigation&, RetailHeightPoint translation = {});
    // The global heightmap is the genuine first recognized mesh node selected
    // by original CreateNeighborTris. It may itself have ordered children.
    RetailHeightTerrain(const RetailHeightSceneNode& globalHeightmap, const CityNavigation&);
    RetailHeightTerrain(const RetailHeightTerrain&) = delete;
    RetailHeightTerrain& operator=(const RetailHeightTerrain&) = delete;
    std::uint16_t generation() const { return currentUsed; }
    const std::vector<std::vector<std::uint16_t>>& visitWords() const { return visits; }
    const RetailHeightSceneNode& heightmapNode() const { return *globalNode; }

  private:
    friend class RetailHeightController;
    friend class RetailRandomPosition;
    // OG-271: PhysicAttributes::IntersectSegmentWithHeightMap 0x31da29 walks this context's
    // triangles, lane-7 visitation words and generation (retail_raycast.h).
    friend class RetailHeightRaycast;
    const CityMesh& mesh;
    const CityNavigation& navigation;
    RetailHeightSceneNode defaultNode;
    const RetailHeightSceneNode* globalNode = nullptr;
    std::vector<std::vector<std::uint16_t>> visits;
    std::vector<bool> pool = std::vector<bool>(50); // s_PoolID; grows past 50 (OG-760)
    std::uint16_t currentUsed = 0;
    void validate(CityNavigation::TriangleRef) const;
    std::array<std::uint16_t, 3> indices(CityNavigation::TriangleRef) const;
    std::array<RetailHeightPoint, 3> vertices(CityNavigation::TriangleRef) const;
    std::array<RetailHeightPoint, 3> vertices(const CityMesh&, CityNavigation::TriangleRef,
                                           const RetailHeightPoint&) const;
    void loadGeometry(RetailHeightState&, bool normalAndMarker, const CityMesh&,
                      const RetailHeightPoint&) const;
    void validateScene(const RetailHeightSceneNode&) const;
    bool firstSeedNode(RetailHeightState&, const RetailHeightPoint&, const RetailHeightSceneNode&) const;
    bool firstSeed(RetailHeightState&, const RetailHeightPoint&) const;
};

// Original terrain query with optional typed jump composition. Steering, actor
// clock and VM binding remain outside this component. A null jump pointer is
// ordinary-only; a host that dispatches jump surfaces through its contact filter
// must pass that same actor's live jump controller here. Attachment does not
// construct a jump controller or reset its owner's current jump state.
// World and terrain must outlive this object; destroy outside world.Step.
// suppliedBody is exactly the constructor-supplied PhysicAttributes body. A
// later actor body is not implicitly substituted. Its lifetime is the caller's.
// OG-760, deliberate deviations where the original loses memory or reads what it never wrote:
// - The pool index. When all 50 are taken the original constructor 0x31b29c leaves the index unwritten
//   (0x31b34c..0x31b362). Here the pool grows, so each controller keeps a group index of its own.
// - A slot's cliff bodies. AddCollisionShapes 0x31e284 creates a body past the twelfth, finds no free place
//   for it and loses it: it stays in the world for good. Here it is destroyed with the slot's others. The
//   duplicate test sees the first twelve alone, as in the original.
// - A cliff outside the world's range. The original's Release Box2D makes a shape without a proxy, which
//   nothing can touch; Debug builds of Box2D assert. Here the body is made without a shape. Bounds use the
//   real native polygon OBB and the world's own predicate.
// Each writes one line to the log the first time. World callbacks must not throw. Metadata remains alive
// through native DestroyBody callbacks.
class RetailHeightController {
  public:
    static constexpr float noHeight = 999999.f;
    static constexpr std::size_t trackedCliffBodies = 12; // PhysicInfo +0x58
    RetailHeightController(RetailHeightTerrain&, b2World&, std::size_t slots = 1,
                           b2Body* suppliedBody = nullptr, RetailJumpController* jump = nullptr);
    ~RetailHeightController();
    RetailHeightController(const RetailHeightController&) = delete;
    RetailHeightController& operator=(const RetailHeightController&) = delete;
    // Explicit selected-triangle initialization; this is not a full actor Init. It is init's
    // selection (selectTriangle) on any slot, plus the selected-triangle marker (changed, +0x3c)
    // that the node and overlap helpers' loadGeometry(normalAndMarker) writes; init does not.
    void initializeSelected(std::size_t slot, CityNavigation::TriangleRef, const RetailHeightPoint&);
    // Exact node-taking helper: commits the last successful sibling and does not
    // refresh local cliff bodies. Explicit invocation is required; height() does
    // not lazily select a scene when the selected-node record is absent.
    void initializeFromScene(std::size_t slot, const RetailHeightPoint&);
    // An additional start node is exclusively borrowed with the same lifetime
    // and immutable topology contract. It need not be the global heightmap.
    void initializeFromNode(std::size_t slot, const RetailHeightSceneNode&, const RetailHeightPoint&);
    // Distinct original point overload. Reads the full overlap list, can accept
    // extrapolation, preserves cache and may leave partial identity on failure.
    // Repeated recursive states throw explicitly instead of an invented height.
    float setHeightAttributesFromPoint(std::size_t slot, const RetailHeightPoint&);
    // Original GetHeightFrom0x320041. Copy only the evidenced selected geometry,
    // cache and three random identities when the source node is nonnull, then
    // perform the existing detailed query. Keep point as a live const reference:
    // it may alias target vertices/cache overwritten by this partial transfer.
    float heightFrom(std::size_t source, const RetailHeightPoint&, std::size_t target);
    float height(const RetailHeightPoint&, std::size_t slot = 0, bool detailed = true);
    // OG-173: original PhysicAttributes::SetPhysicInfo0x31eb15(info, slot), in its store order:
    // the PhysicInfo vertices (+0x0c..+0x2c), the selected node (+0x04), the triangle buffer
    // (+0x00) and index offset (+0x08), the normal (+0x30..+0x38), changed (+0x3c) = 1 and the
    // cached position (+0x40..+0x48); then UpdateEdgesCollisions(slot). The ground flags, the
    // random-edge cursor and the bodies are not copied.
    void setPhysicInfo(const RetailHeightState& info, std::size_t slot);
    void setGroundState(std::size_t slot, bool value);
    // OG-196: the PhysicInfo +84 byte (RandomEdge::intersectionSeen) of a slot as Vehicle::
    // _processAIFlags stores it (strb; the reader is state(slot).randomEdge.intersectionSeen).
    void setIntersectionSeen(std::size_t slot, bool value) { states.at(slot).randomEdge.intersectionSeen = value; }
    // UpdateEdgesCollisions 0x31e99d. OG-738, a deliberate deviation: inside b2World::Step (a contact callback) the
    // original's DestroyBody 0x3ffe75 does nothing and its CreateBody 0x3ffd3d returns NULL, which AddCollisionShapes
    // 0x31e85c uses unchecked: a crash. Here the slot keeps its bodies, and the next updateEdges outside the step
    // (the next height query of the slot makes one) builds the new ones.
    void updateEdges(std::size_t slot);
    bool edgesPending(std::size_t slot) const { return owned.at(slot).pending; } // OG-738
    // OG-197: original PhysicAttributes::Init0x3200f9(material, triangle, position) on PhysicInfo[0]:
    // node (+0x04) = s_heightmap (the global heightmap node), buffer (+0x00) = material, index
    // offset (+0x08) = triangle, the vertices of that s_heightmap triangle plus the node's absolute
    // translation (+0x0c..+0x2c), the normalized (v2 - v1) x (v0 - v1) normal (+0x30..+0x38), the
    // cached position (+0x40..+0x48), then UpdateEdgesCollisions(0). changed (+0x3c), the ground
    // flags, the random-edge cursor and +0x52 / +0x54 are not written.
    void init(std::uint16_t material, std::uint16_t triangle, const RetailHeightPoint& position);
    // OG-197: PhysicAttributes::s_neighborsWrongWay[info.buffer][info.indexOffset / 3] of a slot's
    // selected triangle (Vehicle::setSpeed0x30bccd reads PhysicInfo[0]'s; the original is unchecked).
    std::uint8_t wrongWay(std::size_t slot) const;
    // OG-197: the PhysicInfo part of Vehicle::setSpeed0x30bccd (0x30bd8c..0x30bf24) on a slot: the
    // lane edge of the selected s_heightmap triangle (wrong-way bits 4..5 when nonzero, else bits
    // 0..1 + 1, modulo 3), its normalized direction, the projection of position minus the edge's
    // start vertex minus the s_heightmap translation, /500 + 1 converted as __fixunssfsi to the u16
    // +0x52 lane ordinal, which is then clamped to [1, lane count] (count = wrong-way bits 6..7, 0
    // counting as 1).
    void setLaneOrdinalFromPosition(std::size_t slot, const RetailHeightPoint& position);
    void reset();
    const RetailHeightState& state(std::size_t slot) const { return states.at(slot); }
    const std::vector<b2Body*>& bodies(std::size_t slot) const { return owned.at(slot).bodies; }
    int groupIndex() const { return poolIndex + 1; }
    // OG-173: the shared terrain context and world this controller queries, so another
    // PhysicAttributes of the same world (the FollowCamera's) is built in the same context.
    RetailHeightTerrain& terrainContext() const { return terrain; }
    b2World& physicsWorld() const { return world; }

  private:
    friend class RetailRandomPosition;
    struct Owned {
        std::vector<std::unique_ptr<RetailPhysicsBodyData>> metadata;
        std::vector<b2Body*> bodies;
        bool pending = false; // OG-738: updateEdges was asked for inside b2World::Step
    };
    RetailHeightTerrain& terrain;
    b2World& world;
    b2Body* const suppliedBody;
    // Optional original jump composition; it must outlive this controller.
    RetailJumpController* const jump;
    std::vector<RetailHeightState> states;
    std::vector<Owned> owned;
    int poolIndex = -1;
    float core(std::size_t, const RetailHeightPoint&, bool crossing, bool detailed);
    void destroy(std::size_t);
    // The one triangle selection of init / initializeSelected: node = s_heightmap, the triangle,
    // its translated vertices and normal, the cached point, then UpdateEdgesCollisions(slot);
    // markChanged also sets changed (+0x3c) before the edges.
    void selectTriangle(std::size_t slot, CityNavigation::TriangleRef, const RetailHeightPoint&, bool markChanged);
};
