# Owned mutable DefaultFactory actor scene

`RetailActorScene` implements the bounded live graph/cache prerequisite for the
original Player models. Decoded source nodes are immutable data. Every root,
container, generated mesh node, mesh resource, joint pointer array and mutable
matrix cache has a separate stable native owner/identity. This is not a complete
`RetailActorAnimationSceneHost`, renderer, Character controller or scene engine.

## Source and factory bridge

PlayerTest::switchContext at 0x301a75 constructs `./char_pthug.bdae` or
`./char_pthug_jail.bdae` with **DefaultFactory** at 0x301cc8, using GOT+0x4940.
Character::bindAnimation at 0x2f23fd also uses DefaultFactory for its separate
animation library. Generic LevelObject/CGameFactory callers are a different path.

The shared `RetailActorSceneSource` owns `CityScene` and existing decoded skins.
`loadRetailActorSceneSource` reuses `loadCityScene` and the public
`loadCityActorSkins` wrapper over the existing authoritative skin reader. There
is no second production BRES parser. Trailing decoder metadata retains exact
SController+4 UID/source index, joint scope strings and SNode+4 display name.
Existing `CityNode::name` remains SNode+0 UID; `jointName` remains SNode+8 scope.

Both supplied models have 32 authored SNodes, one ordinary shadow instance and
one skin instance with 22 joints. Each produces **36 live nodes**: root, active
visual container, 32 source containers, skin child and shadow child. Their light
reference has no matching local SLight (table count zero), so original lookup
returns NULL and creates no light. A light reference is not evidence of a live
light node. The controller UIDs are `pthug-mesh-skin` and
`pthug_jail-mesh-skin`, distinct from their base geometry UIDs.

Factory/identity evidence:

| Original operation | Address and preserved behavior |
| --- | --- |
| Default createScene/root constructor | 0x29d215 / 0x29d135, independent identity root |
| constructVisualScene/constructNode | 0x296cf1 / 0x29692d, ordered active visuals, generated instances before authored children |
| Default createNode/CSceneNode | 0x29d25d / 0x2aee4d, unchanged source TRS and UID/scope/display distinctions |
| createMeshNode/createSkinNode | 0x29d3b1 / 0x29d4a5, NULL-SNode generated identity children |
| ordinary/skinned node tags | 0x2a27b1 / 0x2b255d; ordinary filename predicate versus fixed skinned tag |
| skin controller runtime UID | CColladaSkinnedMesh 0x2b17e9 copies SController+4 |
| UID/scope lookup | 0x273021 / 0x2735b9, self-first exact strcmp then ordered depth-first, first duplicate wins |

Root tag is 0x72656164, source/visual container 0x6e656164, ordinary mesh
0x6d656164 (or filename-special empty tag 0x79746d65), skin 0x73656164. Runtime
tags are not source instance kinds or game-object categories. Root UID is the
resource filename. Visual containers have empty UID/scope and their display name.
Generated skin UID is its controller UID; ordinary UID is its geometry UID.
Lookups are case-sensitive and retain C-string first-NUL behavior.

Each ordinary factory construction owns a separate mutable geometry resource.
Each skin construction owns a separate skin resource and ordinary base resource,
including repeated instances of the same controller or different controllers
using the same geometry. Decoded geometry/controller data is shared;
buffer state, matrix cache and dirty state never use a UID resource cache.
DefaultFactory createGeometry0x29d2a5 and createSkin0x29d061 allocate on every
call; constructGeometry0x2924b5 and constructSkin0x2924d5 do not look up an
existing runtime resource. A second live root also has separate mutable
resources/pointers. Source indices never replace these live identities, and
native pointers are never narrowed into 32-bit integers.

## Local TRS and cached transforms

Position/rotation/scale setters copy values and set flags 0x20/0x10/0x08,
respectively (0x2736b9, 0x272a05, 0x272ae5). They do not refresh any absolute
matrix. `absolute()` returns the actual cached matrix, including stale values.
`updateAbsolutePosition(false)` does not update ancestors or descendants.

The relative cache follows literal 0x2738b1: inspect low mask 0x3f; if mask0x1b
is nonzero rebuild the original quaternion/scale/TRS matrix; otherwise replace
only cached translation. Clear only 0x38 afterward. Persistent animation masks
are position/position-Z=4, quaternion=2 and scale=1, separate from setter bits.
Raw animated position mask4 alone takes the translation-only branch and retains
the old basis. Raw animated scale mask1 rebuilds the basis through mask0x1b.
Replacing these borrowed-reference writes with ordinary setters would change
the original flag behavior.

The actual `ISceneNodeAnimator::forceBind` (0x2b3615) selects raw local
references through position0x272a2d, rotation0x272a01 and scale0x2729fd, then
sets the typed animation flag through `setIsAnimated` (0x2728a5). Its branches
use literal masks4/2/1 at 0x2b3b90/0x2b3b50/0x2b3b10, respectively. Position
and position-Z both select mask4. The ordinary const getters only return their
actual local storage; the binding operation establishes the persistent flag.

Absolute update 0x273141 recomputes if parent's flag0x40 or own mask0xbf is set,
using the parent's current cached matrix and the current relative cache. It sets
0x240 and clears0x80. Recursive=true then visits children in order. Native code
reuses verified `retailSceneRelative`/`retailSceneMultiply`; no renderer skeleton
sampler, normalization, epsilon for dirty detection or implicit ancestor refresh
is substituted. The returning quaternion matrix convention differs from the
output-argument engine overload and is preserved by the shared helper.

Actual default constructors initialize the cached matrices with false identity
hints, including numerically identity matrices, and the exposed setter/update
path retains that hint behavior. Literal generated identity-child multiplication
is preserved, including signed-zero additions. This claim does not extend to
unported external renderer/box operations that can change original matrix hints.

## Frame, visibility and animator ownership

Local visibility, inherited visibility and effective visibility are distinct.
Base setVisible0x27305d and notifyVisibilityChanged0x2730d1 propagate effective
changes in child order while preserving each child's local choice. A locally
visible child remains effectively hidden under a hidden parent.

Mesh overrides **both** operations (0x2a2771, 0x2a2b8d). When their incoming bool
is false they write buffer byte9=0, including repeated explicit hides and
inherited false notifications. Buffer bookkeeping is owned per live resource,
not written into shared decoded CityMesh. Full ordinary/ref/proxy constructor
scans show byte8 initialized but no byte9 initialization; native byte9 begins
explicitly unknown (`optional`) until a renderer establishes it or a hide sets
zero. This does not pretend that process buffers or rendering have been ported.

Base OnAnimate0x273335 returns for an invisible node or option1. Otherwise it
dispatches ordinary animators in live list order, updates this node(false), visits
children in order, then clears flag0x40. Appending an ordinary animator during a
callback can execute it in that same frame. Erasing an active animator list or
recursive same-node dispatch is outside the supported safe iterator domain and
is rejected explicitly; target/TRS/visibility/option mutations remain live.
Removing independent bound-list retention during ordinary dispatch is supported
and invalidates the affected targets before dropping that retention.

Ordinary and skin mesh node overrides (0x2a2749, 0x2b25cd) gate effective visibility,
call base OnAnimate, then call the underlying mesh even if base returned for
option1. The plain CColladaMesh vtable resolves to IColladaMesh::onAnimate0x2b2e0d,
literally `bx lr`. Skin onAnimate0x2b0de9 calls that base then sets its real matrix
cache dirty. No empty invented host is used for this proved empty operation.

Ordinary `addAnimator`0x274111 retains each entry (duplicates allowed), then calls
onBind. `firstAnimator()` (OG-235) is `*getAnimators().begin()` (getAnimators 0x272915: list
word 0, the entry's +8 element), the first ordinary animator in insertion order. Callers that
test the list's size word (+8) first (`CustomBillboardSceneNode::setLength` 0x2f7a60,
`Vehicle::getTimeline` 0x3097fe) test `animatorCount()`; the callers without it
(`Vehicle::grabSceneNode` 0x3106c4, `Vehicle::Update` 0x313b3a, `Vehicle::UpdatePhysic`
0x30ea78) read the empty list's sentinel, which throws natively. Its `getTimelineCtrl` (vt+0x44)
is `retailFirstAnimatorTimeline` (retail_collada_animator.h): a `RetailColladaAnimator` first
animator's timeline (NULL when detached); any other first animator throws. Bound `addBindedAnimator`0x273511 deduplicates and retains once per node,
and does not add frame dispatch. The typed animation TRS accessors retain in the
bound list and set persistent mask1/2/4. Both single removal APIs call onUnbind
before dropping retention (0x2732c5/0x273265). Masks are not silently cleared.

The animator interface requires real animate/onBind/onUnbind operations. It is a
lifetime/dispatch seam, not an implemented full Collada animator. Native shared
ownership implements list retention; it does not expose original allocator or
reference-count object layouts. Targets are borrowed references into this scene.
Owner teardown invalidates retained targets while **every** node/matrix still
exists, then releases resources and nodes. Callback target invalidation is
mandatory and noexcept. Callbacks must not mutate lists during unbinding. All
body/contact/renderer borrowers must release their node pointers before owner
destruction. This safe owner policy does not claim exact ARM unload order.

## Actual skin joint pointers and matrix cache

Default root postLoad updates the graph before attachSkin. Original attach
0x2b1ba1/prepareSkeletonMtxPtrCache0x2b1b09 resolves each original joint by **scope**
from the actual root, storing a pointer to that live node's cached absolute
matrix. Native caches own stable joint node/pointer arrays. Missing joints reject
construction instead of retaining original NULL pointers for later dereference.

prepareSkeletonMtxCache0x2b1bb9 computes jointAbsolute * inverseBind, followed by
bindShape only when the original constructor's isIdentity result is false, then
clears dirty. GOT+0x468c is collada wrapper0x2b12e9; GOT+0x498 resolves its literal
rowMatrixProduct34 at0x2b0e15. Its affine arithmetic matches the shared multiply
helper; it is not a justification to use a guessed full4x4/renderer product.
Bind identity uses original isIdentity0x243bb5: near-one diagonal comparisons
and off-diagonal abs<=1e-6, not exact byte equality. Boundary cases are compared
against execution of that original function. Default skin-enabled state is proved
by actual IColladaSkinnedMesh base constructor0x2a3521 (+37=1).

Updating a joint absolute matrix alone does not dirty a previously computed skin
cache. A visible skin frame marks dirty; explicit `skinMatrices()` refresh then
reads current cached joint matrices. It never refreshes those nodes implicitly.
Per-instance dirty state and matrix values do not leak between repeated
instances in one root or between shared-source roots.

Original FindAMesh0x2dc175 updates each visited node(false), accepts the two mesh
tags except case-sensitive `Plane`/`Jump` UID substrings, and otherwise recurses
in order. **It has no visibility predicate.** Its earlier research description as
a visible-mesh search was too broad; native code follows the actual instructions.

## Validation and current boundaries

Original ELF SHA256:
`b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`.

Native tests cover both supplied models, every22-joint mapping, two live roots
sharing immutable geometry, exact UID/scope/display distinctions, duplicate/case/
NUL lookup, stale/nonrecursive cache semantics, signed-zero/nonunit TRS, inherited
visibility, option1 skin behavior, matrix staleness/refresh, list retention and
safe target invalidation. Independent original execution compares 720 supplied
and80 synthetic node snapshots,44 final skin matrices, the second instances'
separate pointers/unchanged caches,21 bind-identity cutoff cases and4 raw
animation-mask cases. Actual original list/buffer/constructor controls verify
retention callbacks, same-frame append and both hide overrides. Persistent
repeated-instance regressions cover ordinary geometry, the same skin controller,
different controllers sharing a base geometry, independent buffer state and
separate lazy cache refresh against the same genuine live joint. A direct
original geometry factory probe independently verifies fresh resources from the
same database/root/source; the node oracle retains separate intercepted resource
instances instead of imposing a per-UID cache.

Reference tooling supplies zero-buffer CPU geometry for constructor/material
isolation and explicit raw source records/import/math/allocation boundaries. It
executes actual default root/container/ordinary-mesh-node/skinned-mesh-node
constructors, addChild, getters, setters, lookup, update/frame traversal,
attachment and matrix-cache bodies. Every ordinary resource in the revised node
oracle is constructed by the original geometry factory/full zero-buffer mesh
constructor. Skin resource records in that oracle are supplied separately per
construction, with their actual original methods. A separate factory probe
executes repeated actual skin allocations, constructor/base-geometry creation
and root registration, intercepting only the CPU skin-buffer preparation stage.
It establishes separate skin/base identities but does not validate that omitted
buffer stage. Neither probe executes the full resource/material pipeline,
original allocator teardown, CPU vertex/normal skinning or rendering. These
boundaries are explicit in ignored `port/build/OG-049-revised-*.py` and logs;
no ARM or Python runtime dependency ships with this owner.

Supported construction is the local unoptimized DefaultFactory path. The
metadata-only constructor still rejects morph resources and a present global
animation library. The explicit loaded constructor consumes a genuine
`RetailActorLoadedResource` and supports the 21 supplied nested vehicle
resources as well as both Players. Every ordinary construction retains the
exact loaded current-stream alias; every morph construction owns its actual
ordinary base, ordered targets and one canonical runtime state. Mutable
material/cache/resource identities remain distinct while source arrays from
the same physical load are shared. See ACTOR_DEFORMATION.md.

The loaded domain permits unattached global animation definitions: the original
constant scene constructor does not attach that library. All 23 actual completed
factories have empty ordinary and bound animator lists. Loaded construction
explicitly accepts only authored instance kinds 2/3/4/9/10 (OG-231 adds the
emitter and force kinds and constructs resolved lights, see below). Alternate
SNode selectors, external references, duplicate unsupported identities and other
instance kinds remain errors. This does not accept actual attached scene animators. The
metadata-only legacy ignored-kind behavior remains unchanged. The skin decoder
supports all 83 supplied controllers, including car_limo's empty-influence rows;
decoder coverage alone does not extend the bounded actor factory.

Current source geometry exposes the genuine raw bind-pose box. OG055/077 add the
real dynamic skin box, shared palette/box dirty state and enabled transitions;
OG062 binds actual retained animation targets. OG068 supplies global actor and
independent shadow ownership, manager attachment, layer and late-frame ordering.
OG078 supports fixed empty-node local cubes and ordinary transformed-box caches
with the distinct original transformBoxEx algorithm; see ACTOR_BOUNDS.md.
The loaded process owner is documented in ACTOR_DEFORMATION.md; live material
ownership/recursive mutation uses the separate verified material owner.
Renderer upload, complete pool/streaming/context switching and full outer actor
host composition remain separate work. The existing clock/catalogue/verified
pose components compose through real live references and original body/frame
ordering; this owner does not duplicate them or claim a complete scene host.

## CarFactory skin-node variant

The composing factory's createSkinNode fixes each skin node's class. Default
0x29d4a5 builds CSkinnedMeshSceneNode; CCarFactory 0x309359 builds
CustomSkinnedMeshSceneNode, which overrides only two getters. The Scene and
every skin node carry `RetailActorSkinNodeVariant`; it starts
`colladaSkinned` and becomes `carCustomSkinned` only when
`RetailActorDeformationPipeline::create(scene, carFactory)` succeeds as the
Scene's first composition. It is permanent. The composition is rejected,
recording nothing, if a Default skin-node getter result was already observed.

- `boundingBox()` (0x307b01) reads node+332 skin, skin+108 immediate source,
  and calls its getBoundingBox. An ordinary source returns its +0x2c box; the
  morph's 0x2a557d forwards to entries[0]. Natively this returns the same
  terminal ordinary resource box reference. It never calls the skin's lazy
  palette getter, so the shared skin dirty flag and cached skin box stay
  unchanged.
- `transformedBoundingBox()` (0x307fc5) calls that virtual local getter,
  copies the box into the node's transformed storage (node+212), then calls
  transformBoxEx 0x243cad in place with the cached absolute matrix (node+36).
  The Ex routine copies its input before writing, so the in-place call is the
  ordinary Ex result. Unlike 0x272b05 it neither tests nor clears flag0x200 and
  recomputes on every call, so overwritten storage is replaced. Like 0x272b05
  it never updates relative/absolute transforms, so stale TRS stays visible.

Original execution of these getters on all 42 skin nodes of the 21 CarFactory
vehicles matches native bit for bit; see ACTOR_DEFORMATION.md. Default scenes,
including both Players, keep the mesh-aliasing CSkinnedMeshSceneNode getters.

Release/Debug builds, full CTest and retail audit results are recorded in the
submission report. No manual gameplay or mission progression was used.

## Particle, force, light and billboard nodes (OG-231)

`RetailActorScene(resource, RetailActorNodeFactory)` records the composing factory's
createNode. The old constructors are `colladaDefault`. Evidence (disassembly dumps, `scan.py`,
`vt.py`) is in ignored `port/build/reviews/OG-231/tools/`. The instance fields come from
`loadCityScene`: CityNodeInstance `materials` / `renderingLayer` / `forceUrls` / raw-URL `target`
for kinds 9 and 10, plus `CityScene::forces` and `animationChannels`. The assets test compares
them with raw record reads for every retail scene.

`CColladaDatabase::constructNode` 0x29692d dispatches each instance through the jump table
at 0x40ea90. The kinds are 0 skip, 1 camera, 2 controller, 3 geometry, 4 light, 5..8 skip,
9 emitter, 10 force and 11 modular skin. The native constructor ports kinds 9, 10 and the
resolved kind 4 as follows.

| Node (tag) | Original | Native |
| --- | --- | --- |
| `CustomBillboardSceneNode` (`daer`) | factory vt+0x20: `CGameFactory::createNode` 0x2dbf59 and `CCarFactory::createNode` 0x30a6a1 call `GS3DStuff::getProperty(SNode+0x48, "billboard")` then `atoi == 1`. DefaultFactory 0x29d25d never selects it. The ctor 0x2f7bf1 ends in `setParent(NULL)`. `getUID` is `CRootSceneNode::getUID` 0x29c2f9, which returns the database UID. | The container is replaced by a `daer` node with UID = scene path, an empty scope and display name SNode+4. It is hidden (`setVisible(false)`) and carries a `RetailCustomBillboard` (retail_billboard.h). The SNode TRS and children follow as for a container. |
| `collada::CParticleSystemSceneNode` (`daep`) | Kind 9 calls `constructEmitter(SInstanceEmitter*)` 0x29634d, which does getEmitter(url+1). `createParticleSystem` 0x29cfe5 runs ctor 0x2a7f15 and initParticleSystem 0x2acb41 (vt+0x124). The node is appended to the root particle list. Each bind_material (+0xc/+0x10, 20-byte rows, getMaterial(+8)) is pushed onto +0x170. `setRenderingLayer(+0x14)` (vt+0xec) and `prepareMaterial` 0x2ac8f5 (vt+0x110) follow, then addChild. | A child of the container with UID = SEmitter name. Its `RetailActorParticleSystem` holds `cityParticleSystem(model)` (retailParticleSettings and the DiffuseColorTrack hook). prepareMaterial is modelled as follows. The root library material is found by UID (hasLibraryMaterial), else created (addLibraryMaterial); only a created one has its type converted (`cityParticleMaterialMode`, 14/16/17/26 to 25, dirty \|= 1). `setFlag(2, false)` is then applied. The node owns that one `RetailActorMaterial` as its material 0. |
| `particle_system::CForceSceneNode` (`daef`) | Kind 10 calls `constructForce` 0x296445, then getForce(url+1) over SCollada+100/104 (16-byte rows). SForce+8 selects 0 gravity, 1 wind or 2 deflector (factory vt+0x48/0x4c/0x50); other types return NULL. | A child of the container. It has an empty UID and holds `RetailActorForce` (name, type, row). |
| `collada::CLightSceneNode` (`lght`) | Kind 4 with a resolved SLight calls `createLight` 0x29d375 (ctor 0x2a00f1) and appends it to the root light list (0x293eee). | A child of the container with UID = SLight name. `RetailActorScene::lights()` lists it. |

`onPostLoad` 0x293da9 runs `attachSkin`, `attachCameras` and `attachParticleSystems`
0x292469. For each particle system, `attach` 0x2a7c31 looks up each SInstanceEmitter+0x18
UID (+1) with getSceneNodeFromUID from the root. It then binds every child of that node
whose tag is `daef` (vt+0x108). The native `boundForces()` records these bindings.

OG-247: `RetailActorScene::constructNode(resource, factory, uid)` is
`CColladaDatabase::constructNode(const char*) const` 0x2970d0 / `constructNode(SNode*) const`
0x296e6c. It runs the same per-node construction for one SNode subtree (found depth-first in
library visual scene 0) directly under a fresh root, with no visual-scene container and none of
the onPostLoad statements: particle systems stay unattached to their forces, absolute matrices
are not updated, and `postLoaded()` (+0x1d4) stays false. A skin controller in such a subtree
throws (its unattached state is unported). WORLD_LOAD.md "CColladaDatabase::constructNode (OG-247)".

Runtime behaviour:

* **Particle OnAnimate** (0x2a7189). `ISceneNode::OnAnimate` runs first. Then, unconditionally,
  +0x15c = time and `IParticleSystem::update(ms / 1000)` runs, with the world matrix set to the
  node's absolute. A hidden particle node therefore keeps updating. Below a hidden ancestor it
  is never reached. A bound force throws, because `PForcesModel::applyPForces` is not ported.
* **Billboard OnAnimate** (0x2f800d). This is `RetailCustomBillboard::onAnimate`, with the
  node's hierarchical visibility, the camera bound by `RetailActorScene::setBillboardCamera`
  (CameraManager) and the borrowed parent's `position()`. The result goes through
  `setRotation`/`setPosition`. `CRootSceneNode::OnAnimate` 0x29c541 then runs. Its +0x1d8 is 1
  from the ctor 0x29d1ba, so it is `ISceneNode::OnAnimate` at the billboard's time. A visible
  billboard without a camera throws. Invisible: only the last time is stored.
* **Billboard setters.** `setBillboardParent` applies setParent 0x2f79e5 through this node's
  `setVisible`. The others are `setBillboardLength`, `setBillboardParentOffsetZ` and
  `activateBillboardAnimation`.
* **Bounding boxes.** Particle and force nodes return the function-static (-1)..(1) boxes
  (0x2a72e9, 0x29cc0d). A light box throws: an actor scene's light keeps its SLight row index, not the node words
  (`retailColladaLightSceneNode`, OG-396) the box is.
* **Subtree extraction** of any of these nodes throws.

### Lights have no effect (OG-733)

The original never lights anything with a CLightSceneNode, so the port draws the same picture without one. From the
ARM code (listings in port/build/reviews/OG-743/arm):

* `OnRegisterSceneNode` 0x259335 puts the node into the scene manager's light list (+0x174). `CCustomSceneManager::drawAll`
  0x2d87a9 renders the lists +0x160, +0x1b0, +0x188 and +0x1c4 and never reads +0x174, so `render` 0x2596e1, which would give the
  light to the driver (`addDynamicLight` 0x2c87c9), never runs.
* Lighting is off in the driver as well. `CCommonGLDriver::setBasicRenderStates` 0x2c6661 answers a change of a material's
  lighting flag with `glDisable(GL_LIGHTING)` for both values (0x2c6730..0x2c6734). The driver's only two `glEnable(GL_LIGHTING)`
  (0x2d0a42 and 0x2d0cd0) restore what `glIsEnabled` answered before a stencil shadow.
* `blood_puddle.bdae` is the only actor scene of the data with a light. Its puddle hangs below a character, and
  `GS3DStuff::updateVisibility` collects a character's subtree by the types skin and mesh only (0x2dc20c), so the retail session
  never registers that node: the throw above stands for data that does not exist.

The session's two city lights do register, as in the original, and nothing reads the list.

Retail coverage (`retail_actor_scene_particles_assets`):

* 351 of 359 `.bdae` load with each of the three factories.
* The six `p_*` scenes have one emitter node each. `p_sand_00` and `p_sand_01` also have one
  gravity force each, which is bound.
* `blood_puddle` has one light node.
* The 11 `billboard=1` SNodes of the 10 CGameFactory libraries each become a
  CustomBillboardSceneNode under the Game and Car factories, and none does under Default.

The eight scenes that still fail are beverly_hills, downtown, harbor, hollywood, prison,
santa_monica, santa_monica_lite and suburbs. They are district/city-part scenes whose SNodes
carry external instance references (a library path in the instance record; the xref
libraries, AddXRef/BATCH_GRID.md). They
are rejected by the existing "External loaded actor instance requires its genuine resource
factory" check, and they are drawn through the batch grid, not as actor scenes.

Unresolved (explicit, documented):

* **PForce application.** Gravity, wind and deflector forces are not applied in
  RetailParticleSystem, so a particle node with a bound force throws when animated. Play cannot reach
  it: only `p_sand_00` and `p_sand_01` have a force, and nothing names them (PARTICLES.md "OG-732").
* **CLightSceneNode.** OG-391 ports `doLightRecalc` 0x259150 and OnRegisterSceneNode 0x259335
  (`retailDoLightRecalc`, `retailLightOnRegisterSceneNode`, SCENE_MANAGER.md). OG-396 decodes the
  SLight rows (`CityLight`) and ports the ctor's conversion 0x2a00f1 and `setLightData`
  (`retailColladaLightSceneNode`); the session's city lights use them. An actor scene's light node
  keeps only its row index (`RetailActorLight::sourceIndex` into `CityScene::lights`), so its
  registration still throws, which play cannot reach. render 0x2596e1 is not ported and needs not be: see
  "Lights have no effect" below.
* **Several emitters or several bound materials** throw. The per-material DiffuseColorTrack
  selection is not established.
* **TextureTransformTrack.** prepareMaterial's `getAnimation(effect, 0x100, 0xff)` sets +0x1ac,
  after which render 0x2ab2a4 sets dirty \|= 0x10 and an identity layer-0 texture matrix on
  getMaterial(0), and PColorModel animates the UVs. That is not ported: construction throws when
  any decoded SAnimation+0x18 channel has type bit 0x100. The material effect name is not
  decoded, so the check is wider than getAnimation's target match. No retail scene has such a
  channel.
* **Emitter parameter animations.** The scene animator that animates BirthRate and the other
  emitter parameters is unattached, as for every loaded scene. The authored SEmitter values
  apply until a host sets `system().settings`.
* **Unmodelled CRootSceneNode state.** The CustomBillboardSceneNode's own CRootSceneNode
  lists and its +0x1d8 writers are not modelled.
  Its collada::CSceneNode +0x16c SNode word is modelled (OG-344): the ctor 0x2f7bf1 stores its SNode
  argument at +0x1d0 (the +0x64 CSceneNode subobject's +0x16c), natively the billboard's authored
  source index, which `CSceneNode::resetTransform` 0x2aed95 reads (world_host_vehicle_scene.h).
