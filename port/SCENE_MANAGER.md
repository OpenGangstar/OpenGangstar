# Scene manager render lists (OG-343)

`RetailSceneManager` (retail_scene_manager.h / .cpp) is the native owner of the game scene manager's
render lists: registration, `isCulled` and `drawAll`. The game's scene manager is a
`CCustomSceneManager` (vtable 0x4a71d0, address point +0x10):

| Slot | Function | Native |
| --- | --- | --- |
| vt+0xbc | `CCustomSceneManager::registerNodeForRendering` 0x2d7b99 | `registerNodeForRendering` |
| vt+0xc4 | `CCustomSceneManager::drawAll` 0x2d87a9 | `drawAll` |
| vt+0x174 | `CSceneManager::isCulled` 0x219d2d | `isCulled` |
| vt+0x188 | `CCustomSceneManager::OnRegisterSceneNode` 0x2d7a59 | `RetailSceneDrawAllHost::registerSceneNodes` |

OG-338 named the registration target `CSceneManager::registerNodeForRendering` 0x2196fd. vt+0xbc is in
fact the CCustomSceneManager override 0x2d7b99. While `isCompiling` (+0x3ea) is set and the pass is 3, 4
or 6, the override grabs the node and keeps it once in +0x3f0. It then always calls the base 0x2196fd.
The compile is RetailBatchGrid's load-step-4 compile (BATCH_GRID.md), so the native owner runs the base
only.

## registerNodeForRendering 0x2196fd

Every call increments `(anonymous)::Stats` 0x4b61bc [0]. A rejected call also increments [1] and
returns 0; an accepted call returns 1. The pass goes through a jump table (`cmp #6; bhi`): any other
pass is rejected.

| Pass | Case | Behaviour |
| --- | --- | --- |
| 0 camera | 0x219750 | Rejected if the node is already listed. Otherwise SUnsortedNodeEntry +0x160. |
| 1 light | 0x21978c | SDistanceNodeEntry +0x174. No ported node registers a light and drawAll never renders the list: **throws**. |
| 2 sky box | 0x2197bc | SUnsortedNodeEntry +0x19c. No isCulled. |
| 3 automatic | 0x2197d0 | isCulled. A NULL material, a NULL renderer (the driver field +0x14c, getMaterialRenderer vt+0x154 of the type) or a renderer whose isTransparent (vt+0xc) is false gives a solid entry. Otherwise a transparent entry. |
| 4 solid | 0x219832 | isCulled, then SDefaultNodeEntry +0x1b0. |
| 5 shadow | 0x21985a | isCulled, then SUnsortedNodeEntry +0x188. |
| 6 transparent | 0x219724 | isCulled, then STransparentNodeEntry +0x1c4, whatever the material. |

STransparentNodeEntry 0x217331 stores the node, the data, `retailTransparentDistance(absolute
translation, +0x230, getCameraOffset)`, `getRenderingLayer` and the material. Each `push_back` clears the
list's `is_sorted` byte. The irr::core::array ctor sets it.

`isCulled` 0x219d2d:
* returns false while culling is disabled (+0x37c; the ctor stores 1);
* returns false with no active camera;
* returns false for every `getAutomaticCulling` other than 1, 2 and 8.

OG-381: types 1, 2 and 8 test the node's transformed box (vt+0x34, `RetailSceneRenderNode::transformedBoundingBox`)
against the active camera's ViewArea (vt+0x150, `RetailSceneActiveCamera::viewFrustum`):
* 1 (0x219d7a): culled unless the box overlaps the ViewArea's box (+0x6c min, +0x78 max). The node is read first.
* 2 (0x219e28): culled unless `SViewFrustum::intersects` 0x2178cd (`retailBatchFrustumIntersects`).
* 8 (0x219df2): culled unless `SViewFrustum::intersects3` 0x219cc1 (`retailBatchFrustumIntersects3`): the box
  pre-test, then `intersectsWithoutBoxTest3` 0x2174d1 on planes 2, 3 and 0 only.

A node or camera that does not override those calls **throws**. Evidence: `og381_is_culled.py`
(port/build/reviews/OG-381) runs the original 0x219d2d with the real getAutomaticCulling, intersects, intersects3 and
intersectsWithoutBoxTest3 under unicorn, over OG-377's original camera frusta and 42 boxes each; culling off and no
camera for type 2 too. `tests/retail_scene_manager.cpp` replays its 660 rows
(`tests/retail_scene_manager_culled_original.inc`).

## drawAll 0x2d87a9

1. No video driver: return.
2. `setDepthRange(0, 0.8)`, then `setAttribute("drawn", 0)`.
3. `setOption(0x40, getAttributeAsBool("Allow_ZWrite_On_Transparent"))`. drawAll holds the string's only
   reference, so no code sets the attribute and the value is false.
4. +0x230 = (0, 0, 0). With an active camera, call its `OnRegisterSceneNode` (vt+0x10) and set +0x230 to
   its `getAbsolutePosition` (vt+0xb8).
5. `this->OnRegisterSceneNode` (vt+0x188).
6. Pass 0: render and clear the camera list.
7. Pass 4: the solid sort gate. Render, set "drawn" to the count, clear.
8. `setDepthRange(1, 1)`. Pass 2: render and clear the sky box list. `setDepthRange(0, 0.8)`.
9. Pass 5: render the shadow list. When it is not empty, `drawStencilShadow(true, ShadowColor x4)`
   (+0x23c, SColor(150, 0, 0, 0)). Clear.
10. Pass 6: the transparent sort gate. Render, clear.
11. `clearDeletionList` 0x21967c. Pass 7.

A list is read by index while it renders, so an entry registered during its pass renders too. Clearing
stores used = 0, which keeps `is_sorted`. The sort gate (`retailDrawAllSortGate`) heapsorts only when
`sWindowWidth` > 800, `is_sorted` is clear and the list holds more than one entry; it then sets
`is_sorted` (BATCH_GRID.md "drawAll list sorts"). `retailSortTransparentList` is the transparent
heapsort. RetailSceneManager::drawAll and vulkan.cpp `flushTransparent` both use it; the CityRender list
is refilled every frame, so its `is_sorted` is clear at the flush and its behaviour is unchanged.

Evidence: tests/retail_scene_manager.cpp replays og343_scene_manager.py (port/build/reviews/OG-343).
The oracle runs 0x2d7b99, 0x2196fd, 0x219d2d, 0x2d87a9 and 0x2d7a59 unmodified under unicorn, with the
real BulletTraceManager vtable in the collectAllNodes list. The scenarios cover every pass, culling, the
solid sort (getRenderVertexCount ties), the transparent sort at widths 1280 and 800, and a missing
driver. All 158 non-CAttributes rows of 170 match. The native "drawn" is a stored word, so the 12
`CAttributes` rows are checked against `drawnAttribute()` instead.

## Production: the BulletTraceManager

`RetailWorldSessionBoundary` owns the session's `RetailSceneManager` (`sceneManager()`). Its active
camera is the CameraManager node (addCameraSceneNode 0x332539 makes it active).
* `bulletManagerOnRegisterSceneNode()` runs `BulletTraceManager::OnRegisterSceneNode` 0x2f035d. With an
  active trace it saves the culling word, sets EAC_OFF, registers pass 6 (a transparent entry: identity
  transform, so translation (0, 0, 0), camera offset 0, layer 0, NULL material and data) and restores
  the word (EAC_BOX, 1).
* `bulletManagerOnAnimate()` runs `OnAnimate` 0x2f064d.
* drawAll renders the entry through `BulletTraceManager::render` 0x2f09c5 into `takeBulletTraceDraws()`.

Each of these throws before `attachBulletManager`.

## Production: the camera and the driver rows (OG-377, OG-369)

`RetailWorldSessionBoundary::cameraOnRegisterSceneNode()` is `CCameraSceneNode::OnRegisterSceneNode` 0x256fbd on the
CameraManager node. Both the drawAll's active-camera row (0x2d8832, `ActiveCamera::onRegisterSceneNode`) and the root
child's vt+0x10 reach it.
1. The +0x12c visibility word is 0: return.
2. The position is `getAbsolutePosition` (vt+0xb8): the +0x24 translation the root walk stored
   (`cameraAbsolutePosition`, which throws before load step 5 adds the camera). The up-vector adjustment, the
   lookAt (+0x1fc) and the driver's `Orientation3DViewTransform` 0x2c0d6d under `getOrientation3D` 0x2c462d
   (`retailOrientation3DViewTransform`: orientations 1 and 3 swap words 0 / 1, 4 / 5, 8 / 9, 12 / 13; then 2 and 3
   flip words 1, 5, 9, 13 and 1 and 2 flip words 0, 4, 8, 12, each by an integer add of 0x80000000) are
   `retailVisibilityFrustum(camera, orientation3D)`. An unset orientation3D **throws**. The CCommonGLDriver ctor
   COpenGLESDriver calls (0x2ca884) stores 0 at +0x4c0 (0x2ca9f2) and +0x4bc (0x2ca9ec), and Application::InitWin32's
   SetCurrentOrientation(0) stores it again, so only a boundary fixture without applyOrientation reaches the stop;
   `RetailVideoDriverOrientation` does not model the ctor's 0.
3. recalculateViewArea 0x256e3d stores the SViewFrustum (`cameraViewFrustum()`). OG-369:
   `RetailWorldSession::viewFrustum` / `visibilityBox` (getViewFrustum 0x256369, GS3DStuff::updateVisibility,
   LevelObject::isVisibleOnScreen) read this stored ViewArea, so they lag one draw as the original does: the
   update's CameraManager moves the camera after the last drawAll stored it. Before the first drawAll the original
   holds the SViewFrustum ctor's 0x25662c value (cameraPosition.Y never written); that read **throws**.
4. The scene manager's active camera is this node: `registerNodeForRendering(this, NULL, NULL, ESNRP_CAMERA)`.
   ISceneNode::OnRegisterSceneNode 0x272870 is `bx lr`: no child walk.

The camera pass renders `CCameraSceneNode::render` 0x256324: `setTransform(ETS_PROJECTION, +0x284)`, then
`setTransform(ETS_VIEW, +0x1fc)`, into `RetailVideoDriverState::transforms`. The aspect is the screen's
(`RetailWorldSessionMissionOwners::screenDimensions`; a 0 dimension **throws**). The projection's
Orientation3DProjectionTransform 0x2bfe71 returns at once for every orientation but 1 and 3 (the retail load sets
0); under 1 or 3 the registration **throws** (that atanf branch is not ported). Documented deviation: the boundary
rebuilds the projection from the node's current FOV / near / far and the current screen aspect at each registration
instead of keeping the +0x284 the last recalculateProjectionMatrix left (it does not track the orientation or aspect
of that call); the two agree while the screen size does not change and the orientation never was 1 or 3.

The `RetailSceneDrawAllHost` rows of the production host (`sceneDrawAllHost()`):
* `setDepthRange` 0x2c50d9 stores (zNear, zFar) in `RetailVideoDriverState::depthRange` and counts the call. The
  original first flushes the driver's CBatchBuffer (vt+0x1d8, CCommonGLDriver::flush 0x2c5fa1), which orders batched
  geometry before the range change; the session has no CBatchBuffer owner, so the row records the range only.
* `setOption` 0x2c5a51 writes the application's option word (`RetailWorldSessionBoundaryOwners::setDriverOption`).
* `windowWidth` is sWindowWidth 0x4b538c (`RetailWorldSessionOwners::windowWidth`).
* `drawStencilShadow` 0x2d0885 **throws** (no ported node registers a shadow).

Evidence: `og377_camera_register.py` (port/build/reviews/OG-377) runs the original SViewFrustum ctor,
recalculateProjectionMatrix, OnRegisterSceneNode (with the real lookAt, setTransformState, recalculateViewArea) and
render under unicorn, with the driver's real getOrientation3D, Orientation3DViewTransform and
Orientation3DProjectionTransform in its vtable. `tests/world_host_boundary.cpp` (`cameraRegisterOracle`) replays its
9 rows (orientations 0..4, a straight-down camera, a rolled up vector at 5:3 under orientation 3, an inactive camera,
a hidden one) through the production boundary: every ViewArea word, the camera-list registration and the render
transforms. The rows under orientations 1 and 3 check the boundary's 0x2bfe71 stop and replay
`retailVisibilityFrustum` directly.

## update 0x2d7179 (OG-358)

`Application::_Draw` 0x2d4fe1 calls the scene manager's vt+0xc8 at 0x2d5054 with (-123456.0f, false) on every drawn
frame. vt+0xc8 of the game's manager (vtable 0x4a71d0 + 0x10 + 0xc8 = 0x4a72a8) is
`CCustomSceneManager::update` 0x2d7179, which overrides `CSceneManager::update` 0x219b09. Unlike the base, it neither
rebuilds the collectAllNodes lists nor runs an OnUpdateTime pass (`RetailActorGraph::lateFrame` keeps the base's
order; `RetailActorGraph::animateRoot` is the override's walk). `RetailSceneManager::update`:

1. `timeMs == -123456.0f` (`__aeabi_fcmpeq`, literal 0xc7f12000; a NaN is not equal): Time (+0x380) =
   `ui2f(irr::os::Timer::getTime())` (0x1e088c). Otherwise Time = Time + timeMs (`__aeabi_fadd`). The CSceneManager
   ctor stores Time = 0.0f (0x21b87c).
2. `dontAnimate` (a byte test, `cmp r7, #0`) set: return.
3. The root's OnAnimate (the manager's ISceneNode subobject at +4: secondary vtable 0x4a73a0, slot +0x14 =
   `ISceneNode::OnAnimate` 0x273335, not overridden) with `__fixunssfsi(Time)` (0x401034: NaN, negative and below-one
   give 0; 2^32 and above saturate).

### The virtual timer

`os::Timer::getTime` reads irr::os::Timer's virtual timer, a set of class statics (LastVirtualTime 0x4b6148,
StartRealTime 0x4b614c, StaticTime 0x4b6150, TickCount 0x4b6154, VirtualTimerStopCounter 0x4b6144, all .bss 0, and
VirtualTimerSpeed 0x4b4de0, .data 1.0f). `RetailVirtualTimer` (retail_virtual_timer.h) owns them:

| Original | Behaviour |
| --- | --- |
| initVirtualTimer 0x1e0938 (initTimer 0x1e095c, CIrrDeviceStub ctor) | StaticTime = StartRealTime = getRealTime() |
| tick 0x1e0a00 (appRun 0x2d26cc, before Application::Update) | StaticTime = getRealTime(), ++TickCount |
| isStopped 0x1e0870 | VirtualTimerStopCounter != 0 |
| getTime 0x1e088c | stopped: LastVirtualTime; else LastVirtualTime + `__fixunssfsi(ui2f(StaticTime - StartRealTime) * speed)` |
| setTime 0x1e0968 | StaticTime = StartRealTime = getRealTime(), LastVirtualTime = time |
| setSpeed 0x1e099c | setTime(getTime()), speed = value, then 0 when value < 0 |
| stopTimer 0x1e08e0 | when running LastVirtualTime = getTime(); --counter |
| startTimer 0x1e09d0 | ++counter; when that leaves it running, setTime(LastVirtualTime) |

A start at counter 0 makes the counter 1, which also stops the timer (isStopped is `!= 0`). The real clock is
os::Timer::getRealTime 0x1e0910 (gettimeofday milliseconds). The statics are process-global, and initTimer's only
callers are the two CIrrDeviceStub ctors (0x1deda8, 0x1defac), reached once from
`Java_..._nativeInit` 0x2d144c -> appInit 0x2d2758 -> createDevice 0x2d27ce -> createDeviceEx -> CIrrDeviceWin32
0x1df7bc (stub ctor at 0x1df7e2), before appInit's Application::InitWin32 0x2d27e2 (whose Application::Init seeds
lrand48 from the same clock). So the virtual timer starts once, at device creation, and runs for the device's life
(OG-367). The native owner is the application's device: `presentImages` (vulkan.cpp) builds the one
`RetailVirtualTimer` over OG-345's device clock (`RetailWallClockTimer`; the smokes inject `RetailSimulatedClock`,
0 ms) before RetailApplication and the lrand48 seed. ApplicationWorld and its RetailWorldSession borrow it
(`RetailWorldSessionOwners::virtualTimer`; `RetailWorldSession::virtualTimer()` throws when none was passed), so a
second session continues the device's virtual time instead of restarting it at 0. `ApplicationWorld::update` ticks
it first: nothing reads the virtual timer between appRun's tick and Application::_Update.

TickCount (0x4b6154, GOT slot 0x4b4610) is also read by the batch nodes (CBatchGridSceneNode / CBatchSceneNode
OnRegisterSceneNode, addVisibleCell / addVisibleSegments, CBatchMeshBase bounding boxes). OG-381: the switch-on
drawAll's batch grid registration reads `RetailVirtualTimer::tickCount()` (the boundary owners' `tickCount`). The switch-off CityRender's millisecond
`batchTick` stand-in stays until OG-290 retires the switch. No native caller uses setTime, setSpeed, stopTimer or startTimer (the CTimer
virtuals that reach them have no ported caller); they are ported for the timer's state and the oracle.

### The root walk

`RetailWorldSessionBoundary::updateScene(time, dontAnimate, timer)` runs update on the session's manager. Its root
OnAnimate is `RetailActorGraph::animateRoot`: RetailActorGraph's root node is the manager's root, and its
`onAnimate` is ISceneNode::OnAnimate 0x273335 (visibility, option 1, animators, `updateAbsolutePosition(false)`,
children in order, then flags &= ~0x40; SCENE_GRAPH.md). Graph mutation during the walk is refused.

### The root's Children (OG-366)

The root has ONE ordered Children list: RetailActorGraph's root node's `children()`. The actor scenes the graph owns
(scene-pool actors, the Player, weapons, explosions, impacts) are in it, and so is every other root child, as a
`RetailSceneRootChild` registered with `RetailActorGraph::addRootChild` at its original addChild. irr list semantics
(og366_root_children.py runs the original ISceneNode::addChild 0x273479 / removeChild 0x2731f5): addChild appends at
the tail; adding a listed child removes it first (child->remove()) and appends it again; removeChild erases it and
returns false for a non-child; each change notifies the manager (vt+0xc0, the hierarchy-dirty byte). A root child's
owner keeps it alive (no addChild grab natively); `releaseRootChild` unlinks it at the owner's teardown.

The root children outside the actor scenes, from `GS3DStuff::load`'s step table (jump table at 0x2dfb68; steps 0..13
decoded: 0x2dfbd6, 0x2dfc06, 0x2dfc36, 0x2dfc6e, 0x2dfce2, 0x2dfe70, 0x2dff04, 0x2dffb8, 0x2e006c, 0x2e0214, 0x2e028c,
0x2e02fa, 0x2e037a, 0x2dfb72), all owned by `RetailWorldSessionBoundary` (`rootChildren()` is its view of the list):

| Step | Node | Added at | OnAnimate (vt+0x14) | collectAllNodes | OnRegisterSceneNode (vt+0x10) |
| --- | --- | --- | --- | --- | --- |
| 3 | city node, CEmptySceneNode (vtable 0x48aa80) | first loadCityVisual whose constructScene is not NULL: loadCityPart's addEmptySceneNode(NULL, -1) 0x2df2c8 (`addCityNode`) | ISceneNode 0x273335 over the live city subtree (`RetailCityScene::animateCity`, below) | 'emty' not listed; its entry stands for the subtree's entries | **throws** |
| 4 | each city light, collada::CLightSceneNode (0x49c0b0) | root addChild 0x2dfd50, getSceneNodesFromType order (`buildCityRoot`) | ISceneNode 0x273335 (`animateLight`) | 'lght' listed; its listable descendants too | CLightSceneNode 0x259335: **throws** |
| 4 | each billboard root (CustomBillboardSceneNode, or a DefaultFactory collada::CSceneNode) | OctTreeAABB::BuildRootNodes 0x2dbbc9: setVisible(false) 0x2dbd64, root addChild 0x2dbda8, CleanParents(old parent) 0x2dbdb0, in its preorder, after the lights (`buildCityRoot`) | CustomBillboardSceneNode::OnAnimate 0x2f800d (`animateBillboardRoot`: RetailCustomBillboard, then CRootSceneNode::OnAnimate 0x29c541 over its subtree; visibility from updateVisibility's K23 host) | listed with its listable descendants | **throws** |
| 5 | CameraManager camera, CCameraSceneNode (0x489040) | first CameraManager::getInstance 0x2dfee6, addCameraSceneNode 0x218a45 (NULL -> root) (`addCameraNode`) | ISceneNode 0x273335: stores +0x24 (`cameraAbsolute`), then its children: the sky-box sun (hidden) and the sun glow (stores its +0x24) | 'cam_' listed; its child (the sun glow, step 8) throws | 0x256fbd: ported (`cameraOnRegisterSceneNode`, OG-377) |
| 7 | CustomSkyBoxSceneNode (0x4aa988) | root addChild 0x2e0034 (`attachSkyBox`) | ISceneNode 0x273335: stores +0x24 | 'sky_' listed | 0x2f8495: **throws** |
| 8 | sun glow CBillboardSceneNode (0x486fd0) | addBillboardSceneNode(NULL) 0x2e00a8; removed by the camera's addChild 0x2e019e | ISceneNode 0x273335: **throws** while a root child (no walk reaches it there) | 'bill' listed | 0x2521f1: **throws** |
| 12 | BulletTraceManager (0x4a9d48) | root addChild 0x2e03a0, after its ctor's 8 impact scenes (actor scenes) | 0x2f064d (ported) | 'unkn' listed | 0x2f035d (ported) |
| 12 | Trail mesh, CMeshSceneNode (0x48b4c0) | Trail::CreateMeshSceneNode 0x348cfd | ISceneNode 0x273335: returns while hidden (0x273340); visible: stores +0x24 | 'mesh' listed | 0x259c31: returns while hidden; visible: **throws** |

Steps 0, 1, 2, 6, 9, 10, 11 and 13 add no root child outside the actor scenes (step 6's heightmap scene is not
attached; step 9's Player and step 2's pools are actor scenes). OG-373 correction: OctTreeAABB::BuildRootNodes
0x2dbbc9 (step 4) does reparent the billboard roots: after setVisible(false) (0x2dbd64) it reads getParent, the
manager's getRootSceneNode (vt+0x94), calls the root's addChild (0x2dbda8) and CleanParents(old parent) (0x2dbdb0).
Its mesh / skin / LOD branch hides the root (0x2dbca0) and sets option 1 to `getAnimators().size == 0` (0x2dbcd8)
before descending. (The OG-366 review's "no addChild" reading was wrong; VISIBILITY.md was right.)

### The city subtree (OG-373)

`RetailCityScene` (retail_visibility.h) keeps the OG-279b reconstruction live from step 3: `loadPart` is
loadCityPart 0x2df1f5 per part (constructScene, AddXRef, the city node on the first constructed part,
city->addChild(part) 0x2df2a0); `buildWorld` is step 4 (the lights' reparent and setRelativeTransformation, the
BuildRootNodes walk and effects, SetVisibility 0x2dc038); `detachCompiled` is compileBatch's CleanParents 0x2d7efd of
every registered node (the climb continues to the root: an emptied city node would leave the root,
`releaseCompiledCity`; in the retail city it keeps children). Each node keeps only definitely-known state
(stored +0x24, dirty bits, 0x40, option word, visibility); an unknown value stays unknown. The node classes and
their OnAnimate:

| Class (getType) | OnAnimate |
| --- | --- |
| CEmptySceneNode 'emty' (the city node), collada::CSceneNode 'daen', CLightSceneNode 'lght' | ISceneNode 0x273335 |
| collada::CRootSceneNode (part / xref roots) | 0x29c541: +0x1d8 is 1 (ctor 0x29d1ba), so the +0x64 ISceneNode's OnAnimate; then +0x1dc = time |
| CColladaMeshSceneNode 'daem' (and the database-path 'emty' meshes) | 0x2a2749: hidden returns; else base, then the mesh's vt+0x28 (IColladaMesh::onAnimate 0x2b2e0d, `bx lr`) |
| LODSceneNode | 0x2d29a9: +0x160 = ui2f(time) only (no LOD node stays in the retail city: AddXRef drops them) |
| CustomBillboardSceneNode | 0x2f800d: hidden stores +0x208 = time (every one below the city: the ctor hides it); visible only as a step-4 root child |
| CSkinnedMeshSceneNode | 0x2b25cd: **throws** (no skinned city mesh is reconstructed) |

No city node has an animator: constructScene(bool) 0x297d8d adds constructAnimator's only for a database with an
SAnimation or a frame-list image, and the city reader rejects both. og373_city_walk.py (port/build/reviews/OG-373)
runs 0x273335, 0x273141, 0x29c541, 0x2d29a9, 0x2a2749, 0x2f800d (hidden) and 0x2d7efd unmodified under unicorn.

OG-378: RetailCityScene is the only owner of the billboard OnAnimate state. `CityStaticBatches::draw` (drawAll's
half) runs no OnAnimate and poses the billboard mesh nodes at the stored matrices of the RetailCityScene it is
given. The switch-off CityRender has no session, so its `CityStaticBatches` builds its own step-3 / step-4
RetailCityScene and its `update` runs the billboard roots' `animateBillboardRoot` between updateVisibility and the
draw: the root parent is the never-moved manager root (identity, 0x40 clear after the load's first walk, byte clear;
tests/world_session.cpp checks the session's root has these values), and the camera position is the camera's
stored +0x24 from the previous walk (the camera follows the billboard roots in the Children list). The walk time
there is the `batchTick` stand-in above; the city node and light walks are not composed on that path.

The actor scenes are not a segment of their own: each is appended at its own addChild, so actor scenes and the
children above interleave in call order, and an actor spawned after the load follows the trail meshes. In the retail
session at step 7 the list is the city node, the 2 lights, 174 actor scenes added after step 4's collect and before the
camera (step 5 runs SpawnPoint::CreateAllSpawnInstances 0x2dfee2 before CameraManager::getInstance 0x2dfee6), the camera, the sky box, then
later actor scenes and children (tests/world_session.cpp prints this as "OG-366 root Children shape").

`RetailWorldSessionBoundary::animateSceneRoot` is `RetailActorGraph::animateRoot`: the root's OnAnimate visits every
child in list order, each child's own OnAnimate. The first child whose OnAnimate is not ported throws a
`std::logic_error` naming it; the children before it have run. OG-373: every root child the retail load adds is
ported, so the walk completes on every load update and after the switch to GS3DStuff. A visible
CustomBillboardSceneNode before load step 5 would construct the CameraManager inside the walk: that path **throws**
(updateVisibility shows none before then in the retail load).

Load step 4 runs CSceneManager::collectAllNodes() 0x2dfdf4 over the list (`buildCityRoot`: the lights first, then
OG-373: BuildRootNodes' billboard roots, then setBatchRoot 0x2dfde4, then the collect). The game's manager never collects again (its update 0x2d7179 and
OnRegisterSceneNode 0x2d7a59 do not call it), so the +0x3ac list is that snapshot. `registerSceneNodes` (drawAll's
vt+0x188) runs CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 over it: OG-381: the batch grid node (+0x3d8,
compileBatch's) registers (below), then setVisible(true), then each listed entry's own OnRegisterSceneNode in order,
then setVisible(true) again. The first listed entry is the step-3 city node: it **throws** (the city parts' collected
nodes are not live scene nodes natively), so the lights and the later entries are not reached. An actor node
**throws** (RetailActorSceneDraw registers actor nodes into its own lists).

OG-381, the batch grid node. Load step 4's compileBatch 0x2d94c5 adds a CBatchGridSceneNode to the root (addChild
0x2d957e, after the billboard roots and after the collectAllNodes snapshot, which does not list it), then
setVisible(1) and setAutomaticCulling(2). `RetailWorldSessionBoundary::attachBatchGrid` holds it as the
`batchGrid` root child (ISceneNode::OnAnimate: its +0x24 under the root). Its OnRegisterSceneNode 0x2da2e1 is
`RetailBatchGrid::onRegisterSceneNode` over the boundary's `BatchGridSceneNode`:
* isVisible, then isCullingEnabled; disabled culling (CBatchSceneNode::OnRegisterSceneNode 0x2d95cd) **throws**;
* isCulled(this): EAC 2, the mesh box against the active camera's ViewArea;
* disableCulling, the camera ViewArea's cells and segments at TickCount, registerNodeForRendering(this, NULL, NULL, 3)
  for the opaque group and (buffer material, b + 1, 3) per visible transparent batch, enableCulling.

Pass 3 asks the driver's material renderers: the boundary's scene manager is built over the session owners'
`materialRenderers` registry. The node's render (IBatchSceneNode::render 0x2b7975) records setTransform(WORLD,
+0x24), getOption(0x80), setOption(0x80, false) (the flush), one `RetailVideoDriverBatchDraw` per drawn batch
(setMaterial + drawMeshBuffer) and setOption(0x80, true) in `RetailVideoDriverState`; `takeBatchDraws()` hands
them over. No drawAll reaches it yet (the city-node stop is first).

The driver's dynamic CBatchBuffer (+0x4d8) has one owner, `RetailVideoDriverState::dynamicBatch`.
CCommonGLDriver::flush 0x2c5fa1 runs from setDepthRange 0x2c50d9 and from setOption(0x80, false). It counts each
call. It returns when nothing is batched, and **throws** when indices are held. No ported draw takes
drawVertexPrimitiveList's batch branch (0x2c9144), so nothing is held.

Evidence: `og358_scene_update.py` (port/build/reviews/OG-358) runs the original 0x2d7179 and the os::Timer functions
listed above unmodified under unicorn, over the real statics. gettimeofday and the root's vt+0x14 are captured.
`tests/retail_scene_manager.cpp` replays its 42 rows: the sentinel and additive paths, dontAnimate, a negative and a
NaN time, the 2^24 + 1 ui2f rounding, saturation, speeds 2.5 and -3, nested stop / start, the counter-1 stop,
LastVirtualTime and real-clock wraps. `tests/world_session.cpp` drives the production `updateScene` over the
retail load: OG-373: every update's root walk completes (34 updates to the GS3DStuff switch, then one after the first
GS3DStuff::update). OG-377: from update 31 each draw also runs drawAll, which stores the camera's ViewArea, (OG-381)
registers the batch grid (the first drawAll's selection is `RetailBatchGrid::frame`'s at that TickCount, one solid
grid entry) and stops at the city node; the first GS3DStuff::update's updateVisibility reads the ViewArea of the camera before CameraManager
moved it (no billboard root shown), and the row-16 pass after it shows billboard roots the next scene update walks. It also checks the boundary's root children after
step 7 (city node, the step-4 lights, the 801 billboard roots, OG-381: the grid node, the camera, the sky box).
`og366_root_children.py` (port/build/reviews/OG-366) runs the original addChild / removeChild / remove /
OnAnimate / collectAllNodes(node) / CCustomSceneManager::OnRegisterSceneNode over hand-built nodes;
`tests/retail_actor_graph.cpp` (`rootChildren`) checks the same order rules on the native list.

## Switch-on path: what is drawn

On `--retail-session`, `drawState` composes Application::_Draw's update (OG-358, above), then (OG-377) the scene
manager's drawAll on the session's `RetailSceneManager` when Application +0x68 is set, then the StateMachine draw
(OG-284b). drawAll runs setDepthRange, setOption, the camera's registration and (OG-381) the batch grid's
registration (above), then stops at the collectAllNodes snapshot's city node: the `--retail-session` smoke's draw
stop is at update 31 (the first draw after load step 13's SetDrawAll), `CCustomSceneManager::OnRegisterSceneNode
0x2d7a59 over the city parts' collected nodes (GS3DStuff::loadCityPart 0x2df1f5; CColladaMeshSceneNode::
OnRegisterSceneNode 0x2a2a09, collada::CParticleSystemSceneNode 0x2a6261, CustomBillboardSceneNode)`. Blockers:
* The switch-on smoke has no update stop: it reaches 400 updates (the GS3DStuff switch at update 34) and the
  update's root walk completes on each (OG-373, above). Its draw stop is the city node above (update 31).
* CCustomSceneManager::OnRegisterSceneNode walks the step-4 collectAllNodes snapshot of the one list; it stops at the
  city node (its first entry) and at actor entries (above). The lights (0x259335), billboard roots, sky box
  (0x2f8495), sun glow (0x2521f1), trails (0x259c31) and actor nodes come after it.
* The batch grid's render (IBatchSceneNode::render 0x2b7975) is ported into driver records but not reached (the
  solid pass follows the registrations).
* The switch-on path has no 3D Vulkan frame or pipelines (OG-286 / OG-290). `takeBulletTraceDraws()` has
  no consumer there.

Application +0x68 (the "draw the scene" flag) has one native owner, `RetailApplication::drawAllFlag`. The GS* menus
write it through `RetailApplicationGSMenus::setDrawAll`. The world load's step 13 `Application::SetDrawAll(true)`
writes it through `RetailSessionHost::setDrawAll`, over `RetailWorldSessionOwners::applicationDrawAll`
(`RetailApplication::drawAllWord()`). A session host built without an application throws on that row.

With the switch off (the default), CityRender is unchanged: `flushTransparent` keeps its gate and sort,
now through the shared helpers.
