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

#include "game_assets.h"
#include "retail_billboard.h"
#include "retail_scene.h"

#include <array>
#include <cstdint>
#include <functional>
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
// OG-377 / OG-382: CCameraSceneNode::OnRegisterSceneNode 0x256fbd as a whole over the projection the camera keeps
// (+0x284, the ViewArea's ETS_PROJECTION matrix as the last recalculateProjectionMatrix left it): the up-vector
// adjustment, the lookAt, the driver's Orientation3DViewTransform (vt+0x1b0, CNullDriver 0x2c0d6d) applied to the
// view matrix after the lookAt (0x2570f6), setTransformState(ETS_VIEW) (projection * view), setFrom and the bounding
// box. `orientation3D` is getOrientation3D (vt+0x1a8, CCommonGLDriver 0x2c462d: +0x4c0) at the registration; 0 leaves
// the view unchanged. OnRegisterSceneNode reads neither the FOV, the aspect, near nor far: only the stored projection.
RetailVisibilityFrustum retailCameraOnRegisterSceneNode(const RetailVisibilityVector& position,
                                                        const RetailVisibilityVector& target,
                                                        const RetailVisibilityVector& up,
                                                        const RetailSceneMatrix& projection,
                                                        std::int32_t orientation3D);
// OG-382: CCameraSceneNode::recalculateProjectionMatrix 0x25696d, perspective branch (isOrthogonal vt+0x15c false):
// buildProjectionMatrixPerspectiveFovLH into +0x284 (retailVisibilityPerspective), then, the camera having a scene
// manager (+0x118), the driver's Orientation3DProjectionTransform (vt+0x1ac, CNullDriver 0x2bfe71) under
// getOrientation3D (vt+0x1a8) at this call. The camera keeps the result until the next recalculation.
RetailSceneMatrix retailCameraProjection(float fov, float aspect, float zNear, float zFar, std::int32_t orientation3D);
// CNullDriver::Orientation3DProjectionTransform 0x2bfe71 over a CMatrix4's words. Every orientation but 1 and 3
// returns at once (0x2bfe76..0x2bfe84). For 1 and 3, with m0 / m5 the incoming words 0 / 5:
//   a = atanf(1 / m5); a = (a + a) * 0.5;  b = atanf((tanf(a) * m0) / m5); b = (b + b) * 0.5;
//   f = (float)(1.0 / tan((double)b));  word 5 = f;  word 0 = f / (m5 / m0).
void retailOrientation3DProjectionTransform(RetailSceneMatrix& matrix, std::int32_t orientation3D);
// CNullDriver::Orientation3DViewTransform 0x2c0d6d over a CMatrix4's words: 1 and 3 swap words 0/1, 4/5, 8/9
// and 12/13; then 2 and 3 flip the sign bit of words 1, 5, 9, 13; then 1 and 2 flip words 0, 4, 8, 12 (an
// integer add of 0x80000000). 0 and any other value leave the matrix unchanged.
void retailOrientation3DViewTransform(RetailSceneMatrix& matrix, std::int32_t orientation3D);
// Individual original leaves, exposed for the original-execution comparison.
RetailSceneMatrix retailVisibilityPerspective(float fov, float aspect, float zNear, float zFar);
RetailSceneMatrix retailVisibilityLookAt(const RetailVisibilityVector& position,
                                         const RetailVisibilityVector& target,
                                         const RetailVisibilityVector& up);
RetailSceneMatrix retailVisibilityRowProduct(const RetailSceneMatrix& a, const RetailSceneMatrix& b);
RetailVisibilityFrustum retailVisibilityFrustumFrom(const RetailVisibilityVector& cameraPosition,
                                                    const RetailSceneMatrix& viewProjection);
// OG-449: CSceneCollisionManager::getRayFromScreenCoordinates 0x282681, perspective branch (isOrthogonal vt+0x15c
// false), over the camera's SViewFrustum (vt+0x150). farLeftUp, farRightUp and farLeftDown are the far plane's
// getIntersectionWithPlanes 0x2558a9 with (top, left), (top, right) and (left, bottom); dx = (float)x / (float)width
// and dy = (float)y / (float)height of the driver's viewport (vt+0xa4: LR - UL). The line is
// {cameraPosition, (farLeftUp + leftToRight * dx) + upToDown * dy}, each axis in that order.
std::array<RetailVisibilityVector, 2> retailVisibilityRayFromScreen(const RetailVisibilityFrustum& frustum,
                                                                    std::int32_t x, std::int32_t y,
                                                                    std::int32_t width, std::int32_t height);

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
// RetailVisibilityWorld::graph's other node tags (the city graph's node classes).
inline constexpr std::uint32_t retailVisibilityRootType = 0x72656164;      // 'daer' collada::CRootSceneNode
inline constexpr std::uint32_t retailVisibilityContainerType = 0x6e656164; // 'daen' collada::CSceneNode
inline constexpr std::uint32_t retailVisibilityLightType = 0x7468676c;     // 'lght' collada::CLightSceneNode
inline constexpr std::uint32_t retailVisibilityEmptyType = 0x79746d65;     // 'emty' CEmptySceneNode (city)
inline constexpr std::uint32_t retailVisibilityBillboardType = 0x6c6c6962; // native tag: CustomBillboardSceneNode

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

// ---------------------------------------------------------------------------
// OG-373: the live city scene nodes. The reconstruction above (load steps 3 and 4) kept as the
// city's ISceneNode state across the session, so that the scene manager root walk
// (CCustomSceneManager::update 0x2d7179 -> ISceneNode::OnAnimate 0x273335) can run on the city
// node (load step 3), the step-4 city lights and the step-4 billboard roots. retailVisibilityCityWorld
// is RetailCityScene's loadPart for every part followed by buildWorld (the same world).
//
// Node classes (vtable slot +0x14 of each, libsanangeles.so):
//   city node        CEmptySceneNode 0x48aa80          ISceneNode::OnAnimate 0x273335
//   part / xref root irr::collada::CRootSceneNode      CRootSceneNode::OnAnimate 0x29c541: +0x1d8 (1 from the
//                    0x49aa78                          ctor 0x29d1ba) selects ISceneNode::OnAnimate on the +0x64
//                                                      ISceneNode; then the time is stored at +0x1dc
//   SNode container  irr::collada::CSceneNode 0x4a06a8  ISceneNode::OnAnimate 0x273335
//   billboard        CustomBillboardSceneNode 0x4aa228 OnAnimate 0x2f800d (RetailCustomBillboard), then
//                                                      CRootSceneNode::OnAnimate 0x29c541
//   mesh             CColladaMeshSceneNode             OnAnimate 0x2a2749: visible (+0x12c): base OnAnimate,
//                                                      then the mesh's vt+0x28 (IColladaMesh::onAnimate
//                                                      0x2b2e0d, `bx lr`, for the plain city meshes)
//   LOD              LODSceneNode 0x4a5e80             OnAnimate 0x2d29a9: +0x160 = ui2f(time), nothing else
//   light            irr::collada::CLightSceneNode     ISceneNode::OnAnimate 0x273335
//                    0x49c0b0
// Every one keeps ISceneNode::updateAbsolutePosition 0x273141 (vt+0xd0). No city node has an animator:
// constructScene(true) 0x297d8d adds constructAnimator's only when the database has an SAnimation or a
// frame-list image, which the city reader rejects (hasSceneAnimations / rejectCityImageFileList).
//
// Transform state is the reconstruction's model (every value definitely known, otherwise unknown): a
// stored AbsoluteTransformation (+0x24) whose value the model cannot determine stays unknown, and so
// does every later recompute from it. Nothing native reads a city node's absolute matrix after load
// step 4 (the batch grid baked the compiled nodes; the step-4 octree boxes are load-time values).
struct RetailLightSceneNodeState; // retail_scene_manager.h (OG-396)

class RetailCityScene {
  public:
    explicit RetailCityScene(const CityAssets &);
    ~RetailCityScene();
    RetailCityScene(const RetailCityScene &) = delete;
    RetailCityScene &operator=(const RetailCityScene &) = delete;

    // GS3DStuff::loadCityPart 0x2df1f5 on district `part` (in cityparts.array order): constructScene
    // (DefaultFactory) 0x2df226 (NULL for a part without a scene: nothing else runs), AddXRef 0x2df25e,
    // then, when GS3DStuff::city is NULL, addEmptySceneNode(NULL, -1) 0x2df2c8 (the city node, a scene
    // root child), and city->addChild(part) 0x2df2a0. Returns true when this call created the city node.
    bool loadPart(std::size_t part);
    bool hasCityNode() const;

    // The root node a city root child (the city node, a step-4 light, a step-4 billboard root) is a
    // child of: its stored absolute matrix and whether its flags have 0x40 (the manager's root).
    struct RootParent {
        RetailSceneMatrix absolute = retailSceneIdentity;
        bool changed = false;
        // The absolute matrix's definitelyIdentity byte (+0x24 + 0x40): CMatrix4::mult34 0x272c0d then
        // copies the child's relative instead of multiplying (RetailActorSceneNode::absoluteIdentityHint).
        bool identity = false;
    };
    // Load step 4 (0x2dfce2): the lights' root addChild 0x2dfd50 + CleanParents 0x2dfd58 +
    // setRelativeTransformation(getAbsoluteTransformation()) 0x2dfd6e, OctTreeAABB(city, 20)'s
    // BuildRootNodes 0x2dbbc9 (updateAbsolutePosition per visited node; billboard roots hidden and moved
    // to the root 0x2dbda8 with CleanParents 0x2dbdb0; mesh / skin / LOD roots hidden 0x2dbca0 and
    // SetOption(1, no animators) 0x2dbcd8), SetVisibility(city, true) 0x2dfddc. Returns the exported
    // world (the reconstruction's graph, exported before the moves: VISIBILITY.md).
    RetailVisibilityWorld buildWorld(const RootParent &root = {});
    // The step-4 compile drawAll's CleanParents of every registered CColladaMeshSceneNode
    // (RetailBatchCityStream::registeredNodes, exported indices, in registration order).
    void detachCompiled(const std::vector<std::uint32_t> &registeredNodes);

    std::size_t lightCount() const;
    std::size_t billboardRootCount() const;
    // The exported graph index of billboard root `i` (world.roots.billboardNodes[i]).
    std::uint32_t billboardRootNode(std::size_t i) const;
    // collectAllNodes 0x219535 over a light / billboard root: whether its subtree lists a node
    // (getType not 'emty' / 'dmmy' / 'daen' / 'smgr'). No city node has animators.
    bool lightListsNodes(std::size_t i) const;
    bool billboardListsNodes(std::size_t i) const;

    // ISceneNode::OnAnimate 0x273335 on the city node (a root child).
    void animateCity(std::uint32_t timeMs, const RootParent &root);
    // ISceneNode::OnAnimate 0x273335 on load step 4's light `i` (a root child).
    void animateLight(std::size_t i, std::uint32_t timeMs, const RootParent &root);
    // The OnAnimate of billboard root `i` (a root child since BuildRootNodes): CustomBillboardSceneNode
    // 0x2f800d, or ISceneNode 0x273335 for a DefaultFactory collada::CSceneNode root. After load step 4
    // the billboard subtrees' visibility is GS3DStuff::updateVisibility's (`visibility`, exported
    // indices: the K23 host). `camera` is read only when a CustomBillboardSceneNode is visible
    // (CameraManager::getInstance()->getCamera() getAbsolutePosition / getTarget).
    struct BillboardCamera {
        RetailBillboardPoint position{}, target{};
    };
    void animateBillboardRoot(std::size_t i, std::uint32_t timeMs, const RootParent &root,
                              const RetailVisibilityHost &visibility,
                              const std::function<BillboardCamera()> &camera);

    // ---- state views (exported indices; NULL / nullopt when not established)
    struct NodeState {
        std::uint32_t type = 0;
        bool visible = true;             // the node's own flag (the live model's; see animateBillboardRoot)
        std::uint32_t options = 0;       // ISceneNode +0x124
        std::optional<RetailSceneMatrix> absolute; // +0x24, when definitely known
        bool changed = false;            // flags 0x40 definitely set
        std::optional<float> lodTime;    // LODSceneNode +0x160
        std::optional<std::uint32_t> rootTime; // CRootSceneNode +0x1dc
        bool attached = false;           // still in the city subtree, or a root child
    };
    NodeState exportedNode(std::uint32_t node) const;
    NodeState lightNode(std::size_t i) const;
    // OG-396: load step 4's light `i` as collada::CLightSceneNode's node words (retailColladaLightSceneNode over its
    // SLight row: the ctor 0x2a00f1's LightData, BBox and culling; then whatever OnRegisterSceneNode 0x259335 wrote).
    // The one owner of the light's state. Throws before load step 4.
    RetailLightSceneNodeState &lightState(std::size_t i);
    const RetailLightSceneNodeState &lightState(std::size_t i) const;
    const RetailCustomBillboard *customBillboard(std::size_t i) const; // NULL for a DefaultFactory root
    // The city node's state (before buildWorld its internal identity).
    NodeState cityNode() const;
    // Every node the last animateCity visited, in OnAnimate order (exported indices once built; before
    // that internal identities), for comparison.
    const std::vector<std::uint32_t> &lastWalk() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
