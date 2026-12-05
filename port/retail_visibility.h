#pragma once

// OG-118: renderer-independent port of the original GS3DStuff visibility pass.
//   GS3DStuff::updateVisibility(unsigned)                 0x2dd7e1
//   GS3DStuff::AddRenderables(node, array&, type)          0x2dc20d
//   OctTreeAABB::OctTreeAABB / OctTreeAABBNode ctor        0x2df995 / 0x2df655
//   OctTreeAABB::calculatePolys / getPolysIter             0x2dd5a9 / 0x2dd33d
//   OctTreeAABB::BuildRootNodes / BuildSpawnPointNodes     0x2dbbc9 / 0x2db7a5
//   CCameraSceneNode::OnRegisterSceneNode/recalculate*     0x256fbd / 0x25696d / 0x256e3d
//   SViewFrustum::setFrom / recalculateBoundingBox         0x256ca5 / 0x256a79
// See VISIBILITY.md for the evidence, the original-execution comparison and the
// parts of the world graph that remain a documented reconstruction.

#include "retail_scene.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using RetailVisibilityVector = std::array<float, 3>;

// irr::core::aabbox3d<float>: MinEdge then MaxEdge.
struct RetailVisibilityBox {
    RetailVisibilityVector minimum{-1.f, -1.f, -1.f};
    RetailVisibilityVector maximum{1.f, 1.f, 1.f};
    bool operator==(const RetailVisibilityBox& other) const {
        return minimum == other.minimum && maximum == other.maximum;
    }
};

// ---------------------------------------------------------------------------
// Camera view area (Irrlicht CCameraSceneNode as built by CameraManager).
// Inputs are the camera node fields; outputs are the SViewFrustum the visibility
// pass reads through getViewFrustum(). Matrices are Irrlicht column-major M[16].
//
// OG-138: the original game camera's projection values. CameraManager::getInstance
// 0x332539 constructs CameraManager(near 50.f, far 8000.f, fov 0x3f5f66f3 = 50 degrees
// in radians); its ctor 0x3323d1 passes them to the camera's setNearValue (vslot
// 0x140), setFarValue (0x144) and setFOV (0x14c). GS3DStuff::load step 5 then sets
// the far value to 9000.f (literal 0x460ca000 at 0x2e01b8). SceneCamera::Load
// 0x334fe9 stores the record's far/fov/near words at SceneCamera+0x10..+0x18, but
// nothing reads them: SceneCamera::init/update are empty and CameraManager::enterMode
// 0x3322bd only takes the scene camera's position and target. Only FPSCamera
// (sniper/photo zoom) changes the FOV later.
inline constexpr float retailCameraNearValue = 50.f;
inline constexpr float retailCameraFarValue = 9000.f;
inline constexpr float retailCameraFovRadians = 50.f * (3.14159265358979323846f / 180.f); // 0x3f5f66f3
struct RetailVisibilityCamera {
    RetailVisibilityVector position{};         // getAbsolutePosition()
    RetailVisibilityVector target{0, 0, 100};  // node+0x150
    RetailVisibilityVector up{0, 0, 1};        // node+0x15c, CameraManager sets (0,0,1)
    float fovRadians = retailCameraFovRadians; // CameraManager(50,8000,50deg)
    float aspect = 1.5f;                       // device dependent: host supplies the real one
    float nearValue = retailCameraNearValue;
    float farValue = retailCameraFarValue;     // GS3DStuff::load step 5 setFarValue(9000)
};

struct RetailVisibilityFrustum {
    RetailVisibilityVector cameraPosition{};
    // VF_FAR, VF_NEAR, VF_LEFT, VF_RIGHT, VF_BOTTOM, VF_TOP: normal xyz, D.
    std::array<std::array<float, 4>, 6> planes{};
    RetailVisibilityBox boundingBox;
    RetailSceneMatrix view{}, projection{}, viewProjection{};
};

// recalculateProjectionMatrix (perspective branch) then OnRegisterSceneNode's
// up-vector adjustment, lookAt, ETS_VIEW product, setFrom and bounding box.
RetailVisibilityFrustum retailVisibilityFrustum(const RetailVisibilityCamera&);
// Individual original leaves, exposed for the original-execution comparison.
RetailSceneMatrix retailVisibilityPerspective(float fov, float aspect, float zNear, float zFar);
RetailSceneMatrix retailVisibilityLookAt(const RetailVisibilityVector& position,
                                         const RetailVisibilityVector& target,
                                         const RetailVisibilityVector& up);
RetailSceneMatrix retailVisibilityRowProduct(const RetailSceneMatrix& a, const RetailSceneMatrix& b);
RetailVisibilityFrustum retailVisibilityFrustumFrom(const RetailVisibilityVector& cameraPosition,
                                                    const RetailSceneMatrix& viewProjection);

// ---------------------------------------------------------------------------
// OctTreeAABB. A root is the original 36-byte RootNode: an optional scene node,
// an optional CollisionBodyDef and an optional SpawnPoint plus its box. Identities
// are host indices; -1 is the original NULL.
struct RetailVisibilityRoot {
    std::int32_t sceneNode = -1;
    std::int32_t collision = -1;
    std::int32_t spawn = -1;
    RetailVisibilityBox bounds;
};

// One getPolysIter result set, in original push order. Spawn points and scene
// nodes are NOT de-duplicated (a root stored in several leaves repeats);
// collisions are de-duplicated through CollisionBodyDef::inQueryResults.
struct RetailVisibilityQuery {
    std::vector<std::int32_t> collisions, spawns, sceneNodes;
};

class RetailVisibilityOctTree {
  public:
    // OctTreeAABB(node, 20): `limit` is the leaf root count (load step 4 passes 20).
    RetailVisibilityOctTree(std::vector<RetailVisibilityRoot> roots, unsigned limit = 20);
    ~RetailVisibilityOctTree();
    RetailVisibilityOctTree(const RetailVisibilityOctTree&) = delete;
    RetailVisibilityOctTree& operator=(const RetailVisibilityOctTree&) = delete;

    // calculatePolys: clears inQueryResults only for the collisions currently held
    // in `inOut` (the previous result), empties the three lists and queries `box`.
    void calculatePolys(const RetailVisibilityBox& box, RetailVisibilityQuery& inOut);

    const std::vector<RetailVisibilityRoot>& roots() const { return rootList; }
    int nodeCount() const { return createdNodes; }   // OctTreeAABB::nodeId after construction
    unsigned maximumDepth() const { return deepest; }
    bool empty() const { return !root; }
    const RetailVisibilityBox& bounds() const;

    // Flattened tree for comparison: preorder; each node's depth, bounds, root
    // indices (leaves) and child slot mask.
    struct NodeView {
        unsigned depth;
        RetailVisibilityBox bounds;
        std::vector<std::uint32_t> roots;
        bool leaf;
        std::uint8_t childMask;
    };
    std::vector<NodeView> flatten() const;

  private:
    struct Node;
    std::vector<RetailVisibilityRoot> rootList;
    std::vector<std::uint8_t> inQueryResults;
    std::vector<std::unique_ptr<Node>> storage;
    Node* root = nullptr;
    int createdNodes = 0;
    unsigned deepest = 0;
    Node* build(int parentDepth, std::vector<std::uint32_t> incoming, unsigned limit,
                const RetailVisibilityBox& bounds);
};

// irrlicht helpers used by the tree, exposed for comparison.
std::array<RetailVisibilityVector, 8> retailVisibilityEdges(const RetailVisibilityBox&);
void retailVisibilityAddInternalBox(RetailVisibilityBox& box, const RetailVisibilityBox& other);
bool retailVisibilityEquals(const RetailVisibilityVector& a, const RetailVisibilityVector& b, float tolerance);

// ---------------------------------------------------------------------------
// GS3DStuff::updateVisibility. The host owns the scene graph (visibility flags,
// node types, child order), the Box2D bodies and the SpawnPoint instances; this
// pass owns the five original arrays and the CollisionBodyDef active flags.
inline constexpr std::uint32_t retailVisibilityAnyType = 0x5f796e61;      // ESNT_ANY 'any_'
inline constexpr std::uint32_t retailVisibilityMeshType = 0x6d656164;     // 'daem'
inline constexpr std::uint32_t retailVisibilitySkinType = 0x73656164;     // 'daes'
inline constexpr std::uint32_t retailVisibilityLodType = 0x6e646f6c;      // 'lodn'
inline constexpr std::uint32_t retailVisibilitySkyBoxType = 0x5f796b73;   // 'sky_'
inline constexpr std::uint32_t retailVisibilityUnknownType = 0x6e6b6e75;  // 'unkn'

// Renderable list entry. A null entry is retained: the original pushes
// (sunGlow ? sunGlow+4 : NULL) unconditionally.
using RetailVisibilityEntry = std::optional<std::uint32_t>;

// One LevelObject of GameObjectManager list 0 (GetFirst(0)) in list order.
// `category` is LevelObject::s_type[getObjectType()]. Absent nodes are NULL.
struct RetailVisibilityObject {
    std::int32_t category = 0;
    std::optional<std::uint32_t> sceneNode;      // +16
    std::optional<std::uint32_t> shadowNode;     // +20
    std::optional<std::uint32_t> itemBillboard;  // +84   (category 15)
    std::optional<std::uint32_t> vehicleNode;    // +176  (category 5)
    std::optional<std::uint32_t> characterNode;  // +672  (category 3)
    std::optional<std::uint32_t> characterNode816, characterNode896;
    // weapons[k] and weapons[k]->node (+68): NULL weapon or NULL node both skip.
    std::array<std::optional<std::uint32_t>, 4> weaponNodes{};
};

// Remaining scene participants read after the static and spawn phases.
struct RetailVisibilityDynamic {
    std::optional<std::uint32_t> explosion;      // Explosion::s_explosion
    std::optional<std::uint32_t> bloodSplash;    // Character::m_bloodSplash
    std::vector<RetailVisibilityObject> objects;
    std::optional<std::uint32_t> sunGlow;        // pushed even when absent (NULL)
    std::optional<std::uint32_t> skyBox;
    std::optional<std::uint32_t> bulletManager;  // must exist: impacts are read through it
    std::optional<std::uint32_t> playerNode20, playerNode180; // PlayerTest+20 / +180
    std::optional<std::uint32_t> lockBillboard;  // Lock::getInstance()->billboard
    std::optional<std::uint32_t> explosionNode;  // Explosion::getExplosionNode()
    std::array<std::optional<std::uint32_t>, 8> impacts{};
    std::vector<std::uint32_t> lights;           // GS3DStuff::lightsNodes, pushed as-is
};

class RetailVisibilityHost {
  public:
    virtual ~RetailVisibilityHost() = default;
    virtual std::uint32_t type(std::uint32_t node) const = 0;
    virtual bool visible(std::uint32_t node) const = 0;
    virtual void setVisible(std::uint32_t node, bool) = 0;
    // Current ordered child list (re-read on every visit, as the original does).
    virtual std::vector<std::uint32_t> children(std::uint32_t node) const = 0;
    virtual void updateSpawnPoint(std::int32_t spawn, std::uint32_t elapsedMs) = 0;
    // b2World::DestroyBody for every body / CreateBody+CreateShape per definition.
    virtual void destroyCollisionBodies(std::int32_t collision) = 0;
    virtual void createCollisionBodies(std::int32_t collision) = 0;
    // Read after spawn updates and body destruction (SpawnPoint::Update may spawn).
    virtual RetailVisibilityDynamic dynamicScene() = 0;
};

// Observable effects of one pass, in original order, for comparison and hosts.
struct RetailVisibilityFrame {
    std::vector<RetailVisibilityEntry> renderables; // CCustomSceneManager renderable list
    RetailVisibilityQuery query;                     // VisibleNodes/SpawnPoint/SceneNodes
    std::vector<std::uint32_t> hidden;               // LastVisibleSceneNodes set invisible
    std::vector<std::int32_t> destroyed, created;    // collision activation changes
};

void retailVisibilityAddRenderables(RetailVisibilityHost&, std::optional<std::uint32_t> node,
                                    std::vector<RetailVisibilityEntry>& list, std::uint32_t type);

class RetailVisibilityPass {
  public:
    explicit RetailVisibilityPass(RetailVisibilityOctTree&);
    // `box` is the camera's getViewFrustum()->boundingBox. Returns this pass's
    // renderable list and streaming decisions; the arrays persist for the next pass.
    const RetailVisibilityFrame& update(RetailVisibilityHost&, const RetailVisibilityBox& box,
                                        std::uint32_t elapsedMs);
    bool active(std::int32_t collision) const;
    const RetailVisibilityFrame& frame() const { return current; }

  private:
    RetailVisibilityOctTree& tree;
    RetailVisibilityQuery visible;
    std::vector<std::int32_t> lastNodes;
    std::vector<std::uint32_t> lastSceneNodes;
    std::vector<std::uint8_t> activeFlags;
    RetailVisibilityFrame current;
};

// ---------------------------------------------------------------------------
// BuildRootNodes over a host graph (original preorder). Billboard-property nodes
// become scene-node roots and are not descended; mesh/skin/lod nodes become
// collision-only roots (sceneNode stays NULL) and are descended.
struct RetailVisibilityGraphNode {
    std::uint32_t type = 0;
    std::vector<std::uint32_t> children;
    bool billboardProperty = false;        // getProperty("billboard") && atoi == 1
    std::int32_t collision = -1;           // getGameData() CollisionBodyDef
    RetailVisibilityBox transformedBounds; // getTransformedBoundingBox()
};
// Appends BuildRootNodes(root) then the spawn-point roots (SpawnPoint list order,
// MinEdge = MaxEdge = position). Also reports nodes the original hides/reparents.
struct RetailVisibilityRootBuild {
    std::vector<RetailVisibilityRoot> roots;
    std::vector<std::uint32_t> hiddenNodes;     // setVisible(false)
    std::vector<std::uint32_t> billboardNodes;  // moved under the scene root
};
RetailVisibilityRootBuild retailVisibilityBuildRoots(const std::vector<RetailVisibilityGraphNode>&,
                                                     std::uint32_t cityRoot,
                                                     const std::vector<RetailVisibilityVector>& spawnPositions);
// CountRenderableNodes: mesh/skin/lod count, not descending below a LOD node.
int retailVisibilityCountRenderable(const std::vector<RetailVisibilityGraphNode>&, std::uint32_t node);

// GS3DStuff::getProperty 0x2db741: strstr(name) (so "lod" also matches
// "lodmax"), value from the next '=' to the next ';' (else '\n', else end).
std::optional<std::string> retailVisibilityProperty(const std::string& properties, const char* name);
// The original atoi over a getProperty value (bionic strtol, 32-bit saturating): CGameFactory /
// CCarFactory createNode's billboard test and BuildRootNodes' billboard/lod values.
int retailBionicAtoi(const std::string& value);

// ---------------------------------------------------------------------------
// Reconstruction of the loaded city graph that BuildRootNodes walks: load steps
// 3 (loadCityPart: DefaultFactory scene, AddXRef with CGameFactory libraries,
// parseSceneNodeForLOD, CreateStaticBodies marker removal) and 4 (lights moved
// to the scene root before the tree is built). This is NOT an original
// execution: VISIBILITY.md lists every rule, its source address and the parts
// whose node class is not established (reported in `assumptions`).
struct RetailVisibilityWorld {
    std::vector<RetailVisibilityGraphNode> graph; // exported reachable city nodes
    std::uint32_t cityRoot = 0;
    std::vector<std::string> uids;                // per graph node (mesh name / SNode UID)
    // OG-137: per graph node, the decoded mesh a CColladaMeshSceneNode draws (null for
    // other node classes), the scene/instance it was constructed from (material lookup)
    // and the final AbsoluteTransformation (preorder updateAbsolutePosition).
    struct MeshBinding {
        const CityMesh* mesh = nullptr;
        const CityScene* scene = nullptr;
        const CityGeometryRef* geometry = nullptr;
        RetailSceneMatrix absolute = retailSceneIdentity;
    };
    std::vector<MeshBinding> meshBindings;
    std::vector<RetailVisibilityVector> spawnPositions; // SpawnPoint::s_spawnPoints order
    std::vector<std::uint32_t> lights;            // getSceneNodesFromType(ESNT_LIGHT) order
    RetailVisibilityRootBuild roots;
    int collisionOwners = 0;                      // CollisionBodyDef instances
    int removedMarkers = 0, hiddenMarkers = 0;    // CreateStaticBodies Plane/Jump nodes
    int lodGroups = 0, replacedXRefs = 0;
    // OG-139: every billboard-property root, in graph order, with its node class
    // (CGameFactory CustomBillboardSceneNode, else DefaultFactory collada::CSceneNode)
    // and the absolute matrix its getTransformedBoundingBox used. Both classes use
    // the CEmptySceneNode box; see BILLBOARD.md.
    struct BillboardRoot {
        std::uint32_t node = 0;
        bool customBillboard = false;
        RetailSceneMatrix absolute{};
    };
    std::vector<BillboardRoot> billboardRoots;
    // OG-144: per graph node, where the node came from, for the original-execution
    // compile oracle (BATCH_GRID.md). Read-only extra output; nothing native reads it.
    struct NodeOrigin {
        std::string scenePath;  // database whose constructScene created the node ("" for the city node)
        int construct = -1;     // constructScene ordinal (district scenes and xref libraries)
        int index = -1;         // creation order inside that construction (preorder of the fresh subtree)
        bool gameFactory = false;
        bool visible = true;    // IsVisible before load step 4 (AddXRef, LOD and CreateStaticBodies)
        bool placed = false;    // AddXRef/LOD setPosition+setRotation replaced the SNode TRS
        // The TRS behind `relative` (SNode values, or the AddXRef/LOD placement; an xref root
        // keeps scale 1 because AddXRef copies only position and rotation).
        std::array<float, 3> translation{};
        std::array<float, 4> rotation{0, 0, 0, 1};
        std::array<float, 3> scale{1, 1, 1};
        RetailSceneMatrix relative = retailSceneIdentity;
    };
    std::vector<NodeOrigin> origins;
    // OG-279: every GS3DStuff::CreateStaticBodies 0x2ddf79 call that reached its body branch (a Plane or
    // Jump mesh whose mesh buffer 0 has four vertices), in the original's call order. The values are the
    // ones the original reads at that moment, before AddXRef attaches the library to its parent:
    // `current` is the marker's getAbsoluteTransformation after its updateAbsolutePosition(false) (vt+0xd0
    // on every visited node), `placement` the transform node's (FindAMesh, arg 3) after its own
    // updateAbsolutePosition(false), `placementBox` that node's getTransformedBoundingBox (vt+0x34,
    // transformBoxEx of `placement` and its SMesh+20 box; read only by the Plane branch).
    struct StaticBodyMarker {
        std::int32_t collision = -1; // the owner's CollisionBodyDef (graph `collision`)
        bool jump = false;           // UID contains "Jump" (else "Plane")
        std::string uid;
        const CityMesh* mesh = nullptr;
        RetailSceneMatrix current = retailSceneIdentity;
        RetailSceneMatrix placement = retailSceneIdentity;
        std::array<std::array<float, 3>, 2> placementBox{};
        // OG-279b: the values come from a model of every node's stored AbsoluteTransformation, its cached
        // transformed box and the updateAbsolutePosition 0x273141 dirty flags through constructScene,
        // AddXRef (entry updates, setPosition / setRotation, parseSceneNodeForLOD's LODSceneNode, addChild),
        // FindAMesh's updates and this walk. False when one of `current` / `placement` / `placementBox`
        // rests on a construction-time value the model does not reconstruct (left zero / identity).
        bool freshPlacement = true;
        bool lod = false; // AddXRef's LOD branch (the transform node is under the LODSceneNode)
    };
    std::vector<StaticBodyMarker> staticBodies;
    // Counts of nodes whose bounds/flags rest on a documented, unproven rule.
    struct Assumptions {
        int billboardNodeBounds = 0;   // always 0 since OG-139 executed the billboard box
        // OG-279b: BuildRootNodes box reads that may reuse a Plane getTransformedBoundingBox cache made by
        // CreateStaticBodies on a detached transform node (0x200 not definitely set again) when that cache
        // is unknown or differs from the box of the node's final AbsoluteTransformation.
        int staleBoundsRisk = 0;
        // OG-330: Plane getTransformedBoundingBox results CreateStaticBodies cached (one per Plane marker read,
        // 0x2de536) that are unknown or differ from the box of the node's final AbsoluteTransformation: the
        // candidates staleBoundsRisk checks against BuildRootNodes' recomputes.
        int planeBoxCachesChangedByFinalGraph = 0;
        // OG-279b: static-body markers whose values the transform model cannot determine
        // (StaticBodyMarker::freshPlacement false).
        int staleStaticBodyTransforms = 0;
    } assumptions;
};
RetailVisibilityWorld retailVisibilityCityWorld(const CityAssets&);
