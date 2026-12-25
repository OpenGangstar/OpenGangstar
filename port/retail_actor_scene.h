#pragma once

#include "retail_scene.h"
#include "retail_skin_bounds.h"
#include "retail_actor_material.h"
#include "retail_billboard.h"
#include "retail_particles.h"

#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <string_view>

class RetailActorScene;
class RetailActorSceneNode;
class RetailActorGraph;
class RetailActorSubtree;
class RetailActorPose;
class RetailActorLoadedResource;
class RetailActorDeformationPipeline;
class RetailMorphState;
struct RetailSkinningOutput;
struct RetailActorGraphState;
class RetailSceneRootChild;

// Original skin-node class built by the composing factory's createSkinNode.
// DefaultFactory 0x29d4a5 builds CSkinnedMeshSceneNode; CCarFactory 0x309359
// builds CustomSkinnedMeshSceneNode, which overrides only the two box getters.
enum class RetailActorSkinNodeVariant : std::uint8_t {
  colladaSkinned,
  carCustomSkinned,
};

// OG-231: getType tags of the non-mesh runtime nodes constructNode 0x29692d builds.
inline constexpr std::uint32_t retailActorRootType = 0x72656164;      // 'daer' CRootSceneNode 0x29c319 (also CustomBillboardSceneNode)
inline constexpr std::uint32_t retailActorContainerType = 0x6e656164; // 'daen' collada::CSceneNode 0x2aed7d
inline constexpr std::uint32_t retailActorParticleType = 0x70656164;  // 'daep' collada::CParticleSystemSceneNode 0x2a6255
inline constexpr std::uint32_t retailActorForceType = 0x66656164;     // 'daef' particle_system::CForceSceneNode 0x29c325
inline constexpr std::uint32_t retailActorLightType = 0x7468676c;     // 'lght' scene::CLightSceneNode 0x258c3d

// The composing factory's createNode (factory vt+0x20), fixed at construction. DefaultFactory
// (CColladaFactory::createNode 0x29d25d) always builds collada::CSceneNode. CGameFactory::createNode
// 0x2dbf59 and CCarFactory::createNode 0x30a6a1 build CustomBillboardSceneNode for an SNode whose
// `billboard` property (GS3DStuff::getProperty 0x2db741) atoi's to 1. The three never differ in
// createParticleSystem / createLight / the force creators (all inherit CColladaFactory's).
enum class RetailActorNodeFactory : std::uint8_t {
  colladaDefault,
  gameFactory,
  carFactory,
};

// CameraManager's camera as CustomBillboardSceneNode::OnAnimate 0x2f800d reads it:
// getAbsolutePosition() and getTarget().
struct RetailActorBillboardCamera {
  RetailBillboardPoint position{}, target{};
};

// collada::CParticleSystemSceneNode (CColladaFactory::createParticleSystem 0x29cfe5, 0x1bc bytes)
// over the existing irr::ps port (retail_particles.h / city_particles.h, PARTICLES.md).
class RetailActorParticleSystem {
public:
  RetailActorParticleSystem(const RetailActorParticleSystem &) = delete;
  RetailActorParticleSystem &operator=(const RetailActorParticleSystem &) = delete;
  // getUID 0x2a6291: the SEmitter name (+0x164 -> +0). Index into source().model.particleEmitters.
  const std::string &emitterName() const { return name; }
  std::size_t emitterIndex() const { return emitter; }
  RetailParticleSystem &system() { return particles; }
  const RetailParticleSystem &system() const { return particles; }
  // getMaterialCount 0x2a7c05 / getMaterial 0x2a7c0d are the node's materialCount/materialOwner:
  // the CMaterial array (+0x184) prepareMaterial filled from the SInstanceEmitter bind_material
  // list (root library materials, shared by UID).
  // SInstanceEmitter+0x18 force-node UIDs (kept with their leading '#', as authored), and the
  // force nodes CParticleSystemSceneNode::attach 0x2a7c31 bound (root onPostLoad 0x293da9).
  const std::vector<std::string> &forceNames() const { return forces; }
  const std::vector<RetailActorSceneNode *> &boundForces() const { return bound; }
  // OnAnimate 0x2a7189 stores its time argument at +0x15c.
  std::uint32_t lastAnimateTime() const { return lastTime; }

private:
  friend class RetailActorScene;
  friend class RetailActorSceneNode;
  explicit RetailActorParticleSystem(RetailParticleSystem system) : particles(std::move(system)) {}
  void animate(const RetailSceneMatrix &absolute, std::uint32_t timeMs);
  std::string name;
  std::size_t emitter = 0;
  RetailParticleSystem particles;
  std::vector<std::string> forces;
  std::vector<RetailActorSceneNode *> bound;
  std::uint32_t lastTime = 0;
};

// particle_system::CForceSceneNode (createParticleSystemGravity/Wind/DeflectorForce, SForce+8 0/1/2).
struct RetailActorForce {
  std::string name;       // SForce+0 (the node's own getUID is ISceneNode's, empty here)
  std::uint32_t type = 0; // SForce+8: 0 gravity, 1 wind, 2 deflector
  std::size_t sourceIndex = 0; // SCollada+100 table row
};

// collada::CLightSceneNode (CColladaFactory::createLight 0x29d375, ctor 0x2a00f1).
struct RetailActorLight {
  std::string name;            // getUID 0x2a00e5: SLight+0
  std::size_t sourceIndex = 0; // SCollada+44 table row
};

// Ordinary frame dispatch and target-retention are separate original lists.
// onUnbind must invalidate this node's target references before they can die.
// Callbacks may write TRS/visibility/options. Erasing animator lists during
// their dispatch/unbind is outside the original safe iterator domain and is
// rejected.
class RetailActorSceneAnimator {
public:
  virtual ~RetailActorSceneAnimator() = default;
  virtual void onBind(RetailActorSceneNode &) = 0;
  virtual void onUnbind(RetailActorSceneNode &) noexcept = 0;
  virtual void animateNode(RetailActorSceneNode &, std::uint32_t timeMs) = 0;
};

// Share these decoded immutable resources across live instances. Source node
// indices and controller indices are catalogue metadata, never runtime handles.
struct RetailActorSceneSource {
  CityScene model;
  std::vector<CitySkin> skins;
};
std::shared_ptr<const RetailActorSceneSource>
loadRetailActorSceneSource(FileSystemBase &, const std::string &path);

// Every original factory construction owns a separate mutable resource, even
// for the same source UID. Only geometry()/skin() refer to shared decoded data.
class RetailActorSceneMesh {
public:
  RetailActorSceneMesh(const RetailActorSceneMesh &) = delete;
  RetailActorSceneMesh &operator=(const RetailActorSceneMesh &) = delete;
  const std::string &uid() const { return identity; }
  const CityMesh &geometry() const { return *sourceMesh; }
  const CitySkin *skin() const { return sourceSkin; }
  const std::shared_ptr<RetailMorphState>& morphRuntime() const { return morphState; }
  const std::vector<RetailActorSceneMesh*>& morphTargets() const { return targetMeshes; }
  // Only ordinary loaded resources have this physical-load alias. It is never
  // substituted for a deferred morph/skin current output descriptor.
  const std::shared_ptr<RetailSkinningOutput>& loadedSourceStreams() const { return loadedStreams; }
  RetailActorSceneMesh &baseMesh() { return base ? *base : *this; }
  const RetailActorSceneMesh &baseMesh() const { return base ? *base : *this; }
  const std::vector<RetailActorSceneNode *> &joints() const {
    return jointNodes;
  }
  const std::vector<const RetailSceneMatrix *> &jointMatrices() const {
    return jointPointers;
  }
  const std::vector<RetailSceneMatrix> &skinMatrices();
  // Original embedded CColladaMeshBuffer material; skin proxies borrow the
  // same base-buffer object. This is separate from prepared node materials.
  RetailMaterialState &sourceMaterial(std::size_t index) {
    return base ? base->sourceMaterial(index) : sourceMaterials.at(index);
  }
  const RetailMaterialState &sourceMaterial(std::size_t index) const {
    return base ? static_cast<const RetailActorSceneMesh &>(*base).sourceMaterial(index)
                : sourceMaterials.at(index);
  }
  // Shares the original skin dirty flag with skinMatrices(). Explicit compute
  // forces genuine cache preparation even clean; palette-first can leave an
  // older cached box visible. Ordinary meshes retain their actual raw box.
  const RetailSkinBoundingBox &boundingBox();
  // Proxy setReferences borrows skin+64 directly, without invoking its lazy getter.
  const RetailSkinBoundingBox &cachedBoundingBox() const noexcept {
    return morphState ? base->cachedBoundingBox() : cachedBox;
  }
  void computeBoundingBox();
  bool skinCacheDirty() const { return dirty; }
  bool skinningEnabled() const { return enabled; }
  // OG-402: the CColladaSkinnedMesh's byte +0x26, the ctor's isIdentity 0x243bb5 of IdentityMatrix * bindShape
  // (0x2b18f4), read by CSkinnedMeshSceneNode::render 0x2b27d8.
  bool bindShapeIdentity() const { return bindIdentity; }
  // Original byte37/40 state only. The process owner separately handles its
  // byte36-dependent current-stream restoration/clear after this operation.
  void setSkinningEnabled(bool);
  // Original buffer byte9 is not initialized by the mesh-buffer constructors.
  // A renderer may establish its actual byte. Hiding a mesh writes zero even
  // on repeated hide. Unknown is explicit; do not invent an initial value.
  const std::vector<std::optional<std::uint8_t>> &bufferByte9() const {
    return bufferState;
  }
  void setBufferByte9(std::size_t index, std::uint8_t value) {
    bufferState.at(index) = value;
  }

private:
  friend class RetailActorScene;
  friend class RetailActorSceneNode;
  friend class RetailActorSubtree;
  RetailActorSceneMesh() = default;
  void prepareSkinMatrices();
  std::string identity;
  const CityMesh *sourceMesh = nullptr;
  const CitySkin *sourceSkin = nullptr;
  std::shared_ptr<RetailMorphState> morphState;
  std::shared_ptr<RetailSkinningOutput> loadedStreams;
  RetailActorSceneMesh *base = nullptr;
  std::vector<RetailActorSceneMesh*> targetMeshes;
  std::vector<RetailActorSceneNode *> jointNodes;
  std::vector<const RetailSceneMatrix *> jointPointers;
  std::vector<RetailSceneMatrix> matrices;
  std::vector<std::optional<std::uint8_t>> bufferState;
  std::vector<RetailMaterialState> sourceMaterials;
  // Required raw source geometry seeds this once during construction.
  RetailSkinBoundingBox cachedBox{};
  bool dirty = true, bindIdentity = false, enabled = true;
};

class RetailActorSceneNode {
public:
  RetailActorSceneNode(const RetailActorSceneNode &) = delete;
  RetailActorSceneNode &operator=(const RetailActorSceneNode &) = delete;
  const std::string &uid() const { return identity; }
  const std::string &scope() const { return scopeIdentity; }
  const std::string &name() const { return displayName; }
  std::uint32_t type() const { return runtimeType; }
  std::size_t index() const { return liveIndex; }
  std::optional<std::size_t> sourceIndex() const { return authoredIndex; }
  RetailActorSceneNode *parent() const { return parentNode; }
  const std::vector<RetailActorSceneNode *> &children() const {
    return childNodes;
  }
  RetailActorSceneMesh *mesh() const { return runtimeMesh; }
  std::size_t materialCount() const { return materials.size(); }
  const std::shared_ptr<RetailActorMaterial> &materialOwner(std::size_t index) const {
    return materials.at(index);
  }
  // OG-234: CColladaMeshSceneNode's +0x155 / +0x174 material pass cache (mesh and skin nodes;
  // retail_actor_material.h). The material type setters and registration own its writes.
  RetailActorMaterialPasses &materialPasses() { return passes; }
  const RetailActorMaterialPasses &materialPasses() const { return passes; }
  const std::array<float, 3> &position() const { return localPosition; }
  const RetailSceneQuaternion &rotation() const { return localRotation; }
  const std::array<float, 3> &scale() const { return localScale; }
  const RetailSceneMatrix &absolute() const { return cachedAbsolute; }
  // The absolute matrix's definitelyIdentity byte (+0x24 + 0x40). The original constructor runs
  // update with dirty0x38, clearing it; only CMatrix4::mult34 0x272c0d's identity fast paths and the
  // parentless memcpy of updateAbsolutePosition 0x273141 carry a set relative byte (OG-282:
  // setRelativeTransformation of a flagged identity) into it. Never numeric matrix equality.
  bool absoluteIdentityHint() const { return absoluteIdentity; }
  // The relative matrix's definitelyIdentity byte (+0x68 + 0x40): set only by a flagged
  // setRelativeTransformation, cleared by every getRelativeTransformation 0x2738b1 recomposition.
  bool relativeIdentityHint() const { return relativeIdentity; }
  // CarFactory skin nodes (0x307b01) return the skin's immediate source mesh
  // box (ordinary raw box, or the morph's entries[0] box), never the lazy
  // palette box, and leave the skin dirty flag untouched.
  const RetailSkinBoundingBox &boundingBox();
  // Original skin-node getter aliases its mesh box. Ordinary/container getters
  // use the distinct cached-absolute transformBoxEx and dirty0x200 contract.
  // CarFactory skin nodes (0x307fc5) copy their local box into this node's
  // transformed storage and transform it by the current cached absolute
  // matrix on every call, without consulting or clearing flag0x200.
  const RetailSkinBoundingBox &transformedBoundingBox();
  RetailActorSkinNodeVariant skinNodeVariant() const { return skinVariant; }
  // Original CSceneNode helper, including its literal return/merge behavior.
  // Calls current child getters; does not update absolute transforms.
  bool computeBoundingBox(RetailSkinBoundingBox &) const;
  const RetailSceneMatrix &relative();
  std::uint32_t transformFlags() const { return flags; }
  void setPosition(const std::array<float, 3> &);
  void setRotation(const RetailSceneQuaternion &);
  void setScale(const std::array<float, 3> &);
  // ISceneNode::setRelativeTransformation 0x274185 (vt+0x44): setPosition(m translation), setRotation(
  // quaternion(m), 0x1c8db1), setScale(m.getScale(), 0x2583d5), then the +0x68 relative matrix = m
  // (memcpy 0x41) and flags &= ~0x38: the cached relative is m itself, not recomposed from TRS.
  // `definitelyIdentity` is m's byte +0x40, copied with it (OG-282: LevelObject::showHighlight's
  // identity stack matrix sets it).
  void setRelativeTransformation(const RetailSceneMatrix &, bool definitelyIdentity = false);
  void updateAbsolutePosition(bool recursive);
  void setOption(std::uint32_t mask, bool);
  bool option(std::uint32_t mask) const { return (options & mask) != 0; }
  bool visible() const { return effectiveVisible; }
  bool locallyVisible() const { return localVisible; }
  bool parentVisible() const { return inheritedVisible; }
  void setVisible(bool);
  RetailActorGraph *sceneManager() const;
  std::int32_t renderingLayer() const { return layer; }
  void setRenderingLayer(std::int32_t value) { layer = value; }
  // ISceneNode::setAutomaticCulling 0x272a31 / getAutomaticCulling 0x272a39: the +0x120 word.
  // OG-390: mesh, skin and particle nodes start at their construction value (geometry mesh and particle 1, the
  // ISceneNode ctor's; controller mesh / skin 2, constructNode 0x296c60). Every other class: nullopt until a store
  // (its construction value is not modelled; no reader needs it yet).
  void setAutomaticCulling(std::int32_t type) { culling = type; }
  std::optional<std::int32_t> automaticCulling() const { return culling; }
  void onAnimate(std::uint32_t timeMs);
  RetailActorSceneNode *findUid(std::string_view);
  RetailActorSceneNode *findScope(std::string_view);
  RetailActorSceneNode *findMesh(); // Original FindAMesh: no visibility filter.
  // OG-244: whether this node's parent edge holds an addChild grab (a whole scene / subtree root).
  bool edgeGrabbed() const { return edgeActor || edgeSubtree; }
  void addAnimator(std::shared_ptr<RetailActorSceneAnimator>);
  void addBoundAnimator(std::shared_ptr<RetailActorSceneAnimator>);
  void removeAnimator(RetailActorSceneAnimator &);
  void removeAnimators(); // Ordinary list only; original always notifies a live manager.
  void removeBoundAnimator(RetailActorSceneAnimator &);
  std::size_t animatorCount() const { return animators.size(); }
  std::size_t boundAnimatorCount() const { return boundAnimators.size(); }
  // OG-235: `*getAnimators().begin()` (ISceneNode::getAnimators 0x272915, list word 0 then the
  // entry's +8 element), the ordinary list's first animator in insertion order. Callers that
  // test the list size first (+8: CustomBillboardSceneNode::setLength 0x2f7a60,
  // Vehicle::getTimeline 0x3097fe) use animatorCount(); the callers without that test
  // (Vehicle::grabSceneNode 0x3106c4, Vehicle::Update 0x313b3a) read the empty list's sentinel,
  // which throws here.
  RetailActorSceneAnimator &firstAnimator() const;
  // Original forceBind retains once in the bound list and sets persistent
  // animation mask1/2/4. Returned references are live local TRS, never source.
  std::array<float, 3> &
      animationPosition(std::shared_ptr<RetailActorSceneAnimator>);
  RetailSceneQuaternion &
      animationRotation(std::shared_ptr<RetailActorSceneAnimator>);
  std::array<float, 3> &
      animationScale(std::shared_ptr<RetailActorSceneAnimator>);

  // OG-246: the scene whose CRootSceneNode this node is (the IRootSceneNode a CSceneNodeAnimator's
  // forceBind 0x2b363e reaches by casting its bound node); NULL for every other node.
  RetailActorScene *rootScene() const { return rootOwner; }
  // OG-366: the non-actor root child this root entry stands for (RetailActorGraph::addRootChild); NULL otherwise.
  RetailSceneRootChild *rootChild() const { return rootChildOwner; }

  // OG-231 node-kind state; each is null for every other kind.
  RetailActorParticleSystem *particleSystem() const { return particleState.get(); }
  const RetailActorForce *force() const { return forceState.get(); }
  const RetailActorLight *light() const { return lightState.get(); }
  // CustomBillboardSceneNode game state (+0x1f8..+0x20c). Its visibility is this node's.
  const RetailCustomBillboard *customBillboard() const {
    return billboardState ? &billboardState->state : nullptr;
  }
  // CustomBillboardSceneNode::setParent 0x2f79e5 (ISceneNode::setVisible through this node).
  // The parent is borrowed; OnAnimate reads its getPosition() while it stays set. With `life`, the parent's scene, an
  // OnAnimate after that scene's end throws.
  void setBillboardParent(RetailActorSceneNode *, const std::shared_ptr<RetailActorScene> &life = nullptr);
  RetailActorSceneNode *billboardParent() const { return billboardState ? billboardState->parent : nullptr; }
  // setLength 0x2f7a55 (clipLength: the first animator's timeline clip, see RetailCustomBillboard).
  void setBillboardLength(std::uint32_t length, std::optional<std::uint32_t> clipLength = std::nullopt);
  void setBillboardParentOffsetZ(int offset);
  void activateBillboardAnimation();

private:
  friend class RetailActorScene;
  friend class RetailActorGraph;
  friend class RetailActorSubtree;
  struct BillboardState {
    RetailCustomBillboard state;
    RetailActorSceneNode *parent = nullptr;
    std::optional<std::weak_ptr<RetailActorScene>> parentLife;
    const std::function<RetailActorBillboardCamera()> *camera = nullptr; // Scene-owned.
  };
  RetailActorSceneNode() = default;
  RetailCustomBillboard &billboard();
  void animateBase(std::uint32_t timeMs);
  void animateBillboard(std::uint32_t timeMs);
  void notifyVisibilityChanged(bool);
  void detachAnimators() noexcept;
  void clearOrdinaryAnimators(bool destroying);
  std::string identity, scopeIdentity, displayName;
  std::uint32_t runtimeType = 0, flags = 0x240, options = 0;
  std::size_t liveIndex = 0;
  std::optional<std::size_t> authoredIndex;
  RetailActorSceneNode *parentNode = nullptr;
  std::vector<RetailActorSceneNode *> childNodes;
  // OG-244: the reference ISceneNode::addChild 0x273479 grabbed for this node's entry in its
  // parent's Children list (any parent: the global root or a node of another scene). Only a whole
  // scene root or a moved subtree root carries one; removeChild 0x2731f5 / removeAll 0x273b4d drop
  // it. Authored nodes have none: their scene's vectors own them. See SCENE_GRAPH.md.
  std::shared_ptr<RetailActorScene> edgeActor;
  std::shared_ptr<RetailActorSubtree> edgeSubtree;
  RetailActorSceneMesh *runtimeMesh = nullptr;
  RetailActorScene *rootOwner = nullptr;
  // OG-366: the non-actor scene-manager root child this entry of the root's Children list stands for
  // (RetailActorGraph::addRootChild); NULL for every actor node.
  RetailSceneRootChild *rootChildOwner = nullptr;
  std::vector<std::shared_ptr<RetailActorMaterial>> materials;
  RetailActorMaterialPasses passes;
  RetailActorGraph *manager = nullptr;
  std::weak_ptr<RetailActorGraphState> managerState;
  std::int32_t layer = 0;
  std::optional<std::int32_t> culling;
  std::array<float, 3> localPosition{}, localScale{1, 1, 1};
  RetailSceneQuaternion localRotation{0, 0, 0, 1};
  RetailSceneMatrix cachedRelative = retailSceneIdentity,
                    cachedAbsolute = retailSceneIdentity;
  bool relativeIdentity = false, absoluteIdentity = false;
  RetailSkinBoundingBox emptyNodeBox{{{-1, -1, -1}, {1, 1, 1}}}, transformedBox{};
  bool effectiveVisible = true, localVisible = true, inheritedVisible = true;
  bool dispatching = false, detaching = false;
  RetailActorSkinNodeVariant skinVariant = RetailActorSkinNodeVariant::colladaSkinned;
  // A Default skin-node getter result was already observable; this Scene can
  // no longer be presented as having been built by CarFactory.
  bool defaultSkinBoundsObserved = false;
  std::list<std::shared_ptr<RetailActorSceneAnimator>> animators,
      boundAnimators;
  std::unique_ptr<RetailActorParticleSystem> particleState;
  std::unique_ptr<RetailActorForce> forceState;
  std::unique_ptr<RetailActorLight> lightState;
  std::unique_ptr<BillboardState> billboardState;
};

// Owns stable mutable records/resources. Source stays shared and immutable.
// Every borrower (body/contact metadata, pose binder, renderer) must release
// its pointers before scene destruction. Destroying the owner invalidates
// retained animator targets while every node/matrix still exists, before
// freeing records.
class RetailActorScene {
public:
  explicit RetailActorScene(std::shared_ptr<const RetailActorSceneSource>);
  // Supply the actual physical load once. Instances share its stream bank,
  // while each construction owns fresh resources/materials/weights/palettes.
  explicit RetailActorScene(std::shared_ptr<RetailActorLoadedResource>);
  // OG-231: the same construction composed by `factory`'s createNode (billboard selection).
  RetailActorScene(std::shared_ptr<const RetailActorSceneSource>, RetailActorNodeFactory factory);
  RetailActorScene(std::shared_ptr<RetailActorLoadedResource>, RetailActorNodeFactory factory);
  // OG-247: CColladaDatabase::constructNode(const char*) const 0x2970d0 over the loaded resource,
  // composed by `factory`. getNode 0x297084 searches library visual scene 0 (getVisualScene(int)
  // 0x294e20) depth-first, preorder, for the first SNode whose +0 UID equals `nodeUid`
  // (getNode(name, SNode&) 0x297030); NULL (nullptr) when the library has no visual scene or no
  // such node. constructNode(SNode*) const 0x296e6c then builds a fresh CRootSceneNode (factory
  // createScene vt+0x38, 0x29d215), constructNode(SNode*, root) 0x29692d for that one subtree
  // (the same per-node construction as constructScene: createNode, TRS, instances, materials),
  // root addChild (vt+0x6c, 0x273479) and the subtree reference's drop: the node is a direct
  // child of the root (no visual-scene container) and the root's construction reference is the
  // returned one. Unlike constructScene() const 0x296dc0 it never runs CRootSceneNode::onPostLoad
  // 0x293da9: no updateAbsolutePosition(true), no +0x1e0 box, no attachSkin / attachCameras /
  // attachParticleSystems, and the +0x1d4 byte stays clear (postLoaded()).
  static std::shared_ptr<RetailActorScene> constructNode(std::shared_ptr<RetailActorLoadedResource>,
                                                         RetailActorNodeFactory factory,
                                                         std::string_view nodeUid);
  ~RetailActorScene();
  RetailActorScene(const RetailActorScene &) = delete;
  RetailActorScene &operator=(const RetailActorScene &) = delete;
  RetailActorSceneNode &root() const { return *rootNode; }
  const RetailActorSceneSource &source() const { return *decoded; }
  const std::shared_ptr<RetailActorLoadedResource>& loadedResource() const { return loaded; }
  bool isDeformationSource(const RetailActorSceneMesh&) const;
  // Separate CRootSceneNode+480 finalizer cache, not the root's public cube.
  const RetailSkinBoundingBox &postLoadBoundingBox() const { return postLoadBox; }
  // Recorded by the CarFactory composition; every skin node uses it.
  RetailActorSkinNodeVariant skinNodeVariant() const { return skinVariant; }
  // CRootSceneNode +0x1d4: set by onPostLoad 0x293de4 (constructScene); a constructNode root
  // keeps it clear. addSkinnedMesh 0x29e2e0 attaches a later skin immediately only when set.
  bool postLoaded() const { return postLoadedFlag; }
  const std::vector<std::unique_ptr<RetailActorSceneNode>> &nodes() const {
    return liveNodes;
  }
  const std::vector<std::unique_ptr<RetailActorSceneMesh>> &meshes() const {
    return liveMeshes;
  }
  const std::vector<std::shared_ptr<RetailActorMaterial>> &materialLibrary() const {
    return materials;
  }
  RetailActorNodeFactory nodeFactory() const { return factoryKind; }
  // The root's particle-system list (CParticleSystemSceneNode ctor appends to root+0x10, which
  // attachParticleSystems 0x292469 walks) and light list (constructLight 0x293ec5, root+0x58).
  const std::vector<RetailActorSceneNode *> &particleSystems() const { return particleNodes; }
  const std::vector<RetailActorSceneNode *> &lights() const { return lightNodes; }
  // OG-246: native liveness of this scene's material and particle records, expiring when the scene is
  // destroyed. Animator slots bound to them (material colour / CFloat emitter tracks) hold it, because the
  // original's raw SMaterial / parameter pointers are invalidated by no unbind.
  std::weak_ptr<const void> recordLifetime() const { return liveness; }
  // OG-197 continuation: the live deformation composition (RetailActorDeformationPipeline::create's
  // weak association; empty when none was made or it was released), the process owner a skin
  // toggle (CColladaSkinnedMesh::setIsSkinningEnabled 0x2b1111) routes through.
  std::shared_ptr<RetailActorDeformationPipeline> deformation() const { return activeDeformation.lock(); }
  // Binds the CameraManager camera every CustomBillboardSceneNode of this scene reads in
  // OnAnimate; animating a visible billboard without it throws.
  void setBillboardCamera(std::function<RetailActorBillboardCamera()>);
  // CGameBillboardFactory::createScene 0x2fc25d: the scene root is a CustomBillboardSceneNode (hidden by its ctor's
  // setParent(NULL)). Returns its game state (OG-754 review).
  RetailCustomBillboard &makeRootBillboard();

private:
  friend class RetailActorGraph;
  friend class RetailActorDeformationPipeline;
  std::unique_ptr<RetailActorSubtree> extractOrdinarySubtree(RetailActorSceneNode &,
                                                           RetailActorPose *allowedPose = nullptr);
  RetailActorSceneNode &add(std::uint32_t, RetailActorSceneNode *,
                            std::string uid = {}, std::string scope = {},
                            std::string name = {});
  RetailActorSceneMesh &ordinaryMesh(const std::string &);
  RetailActorSceneMesh &ordinaryMesh(std::size_t geometryIndex);
  RetailActorSceneMesh &morphMesh(std::size_t controllerIndex);
  RetailActorSceneMesh &skinMesh(const std::string &);
  struct SubtreeTag {};
  RetailActorScene(std::shared_ptr<RetailActorLoadedResource>, RetailActorNodeFactory, std::size_t subtreeNode,
                   SubtreeTag);
  // Whole scene (constructScene() const 0x296dc0), or one SNode subtree (constructNode(SNode*) const
  // 0x296e6c) when `subtree` names its decoded preorder index.
  void construct(std::optional<std::size_t> subtree = std::nullopt);
  // Root finalizer aggregation skips skin nodes, so only getters differ.
  void requireUnobservedSkinNodes() const;
  void useCarSkinNodes() noexcept;
  void bindMaterials(RetailActorSceneNode &, const CityGeometryRef &, uint32_t instanceKind);
  RetailActorSceneNode *constructEmitter(RetailActorSceneNode &container, const CityNodeInstance &instance);
  RetailActorSceneNode *constructForce(RetailActorSceneNode &container, const CityNodeInstance &instance);
  void attachParticleSystems();
  std::shared_ptr<const RetailActorSceneSource> decoded;
  RetailActorNodeFactory factoryKind = RetailActorNodeFactory::colladaDefault;
  std::vector<RetailActorSceneNode *> particleNodes, lightNodes;
  std::shared_ptr<const void> liveness = std::make_shared<const int>(0);
  std::function<RetailActorBillboardCamera()> billboardCamera;
  std::shared_ptr<RetailActorLoadedResource> loaded;
  std::weak_ptr<RetailActorDeformationPipeline> activeDeformation;
  std::vector<std::unique_ptr<RetailActorSceneNode>> liveNodes;
  std::vector<std::unique_ptr<RetailActorSceneMesh>> liveMeshes;
  std::vector<std::shared_ptr<RetailActorMaterial>> materials;
  RetailSkinBoundingBox postLoadBox{{{-1, -1, -1}, {1, 1, 1}}};
  RetailActorSkinNodeVariant skinVariant = RetailActorSkinNodeVariant::colladaSkinned;
  RetailActorSceneNode *rootNode = nullptr;
  bool postLoadedFlag = false;
};
