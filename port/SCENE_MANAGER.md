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
| 1 light | 0x21978c | No isCulled. SDistanceNodeEntry 0x2173d1 (`retailDistanceNodeEntryDistance`: the node's absolute translation (vt+0x38) against +0x230, plus -0.5 times the squared extent of its getBoundingBox (vt+0x30), in double) pushed to +0x174 (`lightList()`). The original's drawAll never reads or clears +0x174, so there the list grows by one entry of 16 bytes per light and frame for the life of the scene manager (OG-391). Deviation of the port (OG-743): drawAll empties the list before the frame's registration. Nothing reads the entries, so nothing else changes. |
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
   flip words 1, 5, 9, 13 and 1 and 2 flip words 0, 4, 8, 12, each by an integer add of 0x80000000), over the
   projection the camera keeps (below), are `retailCameraOnRegisterSceneNode`. OG-382: `getOrientation3D` reads
   `RetailVideoDriverOrientation::orientation3D`, which starts at the driver ctor's 0: the CCommonGLDriver ctor
   COpenGLESDriver calls (C2 0x2ca884, `bl` at 0x2d0786) stores 0 at +0x4bc (0x2ca9ec) and +0x4c0 (0x2ca9f2); C1
   0x2ca388 does the same at 0x2ca510 / 0x2ca516. Application::InitWin32's SetCurrentOrientation(0) stores 0 again.
3. recalculateViewArea 0x256e3d stores the SViewFrustum (`cameraViewFrustum()`). OG-369:
   `RetailWorldSession::viewFrustum` / `visibilityBox` (getViewFrustum 0x256369, GS3DStuff::updateVisibility,
   LevelObject::isVisibleOnScreen) read this stored ViewArea, so they lag one draw as the original does: the
   update's CameraManager moves the camera after the last drawAll stored it. Before the first drawAll that read
   **throws**. (The original's onChangedSceneManager at load step 5 also runs recalculateViewArea, see below; no
   ported reader runs between load step 5 and the first drawAll.)
4. The scene manager's active camera is this node: `registerNodeForRendering(this, NULL, NULL, ESNRP_CAMERA)`.
   ISceneNode::OnRegisterSceneNode 0x272870 is `bx lr`: no child walk.

The camera pass renders `CCameraSceneNode::render` 0x256324: `setTransform(ETS_PROJECTION, +0x284)`, then
`setTransform(ETS_VIEW, +0x1fc)`, into `RetailVideoDriverState::transforms`.

**The kept projection (OG-382).** +0x284 is the ViewArea's ETS_PROJECTION matrix. Only
`CCameraSceneNode::recalculateProjectionMatrix` 0x25696d writes it; OnRegisterSceneNode and render read it as it is
(`cameraProjection()`). recalculateProjectionMatrix's perspective branch (isOrthogonal vt+0x15c: the ICameraSceneNode
ctor's 0) builds it from +0x168 FOV, +0x16c aspect, +0x170 near and +0x174 far (`retailVisibilityPerspective`), then,
the camera having a scene manager, runs the driver's `Orientation3DProjectionTransform` 0x2bfe71 (vt+0x1ac) under the
getOrientation3D of that call (`retailCameraProjection`). Its calls on the CameraManager camera:
* the ctor 0x257270 (0x25746a: FOV 0x3fa0d97c, aspect 4/3, near 1, far 3000, no scene manager yet), overwritten by:
* `onChangedSceneManager` 0x257169, reached from the root addChild 0x218a7e (setParent 0x273414 ->
  setSceneManager 0x2727c9 -> vt+0x104): +0x16c = (float)width / (float)height of the driver's
  `getCurrentRenderTargetSize` (vt+0xf4, CCommonGLDriver 0x2c45f5: the screen size while no render target is bound),
  then vt+0x164 and recalculateViewArea. `addCameraNode` (load step 5) does this with the session's screen
  dimensions (a missing owner or a 0 dimension **throws**) and keeps that aspect;
* `setNearValue` 0x2562ad, `setFarValue` 0x2562c5 and `setFOV` 0x2562f5: the store, then vt+0x164. CameraManager's
  ctor 0x3323d1 calls the three in the same getInstance (the values `RetailCameraNode` starts with), load step 5
  calls setFarValue(9000), and CameraManager::setFOV 0x331d8d (FPSCamera zoom / exit) calls setFOV.
  `RetailCameraNode::setNearValue` / `setFarValue` / `setFov` store and call the node's
  `recalculateProjectionMatrix`, which `addCameraNode` installs and the boundary's destructor removes.

`retailOrientation3DProjectionTransform` is 0x2bfe71: every orientation but 1 and 3 returns at once
(0x2bfe76..0x2bfe84). For 1 and 3, with m0 / m5 the incoming words 0 / 5: `a = atanf(1 / m5)`, `a = (a + a) * 0.5`,
`b = atanf((tanf(a) * m0) / m5)`, `b = (b + b) * 0.5`, `f = (float)(1.0 / tan((double)b))`; word 5 = f, word 0 =
f / (m5 / m0). A later setOrientation3D or screen-size change does not reach +0x284 until the next recalculation.
Precision: atanf, tanf and tan are the host CRT's (ucrtbase), as the oracle binds them. Against the NDK r4b
android-8 bionic libm (msun) run under unicorn (OG-382 review), each differs by at most 1 ulp on 4..14% of sampled
inputs (atanf in [0, 4], tanf and tan in [0, 1.5]), and 98 of 598 (FOV 6..50 degrees by 13 screen aspects) 0x2bfe71 results differ in word 0 or 5 by 1 or 2
ulp. Only orientations 1 and 3 reach this; the retail load sets 0.

The `RetailSceneDrawAllHost` rows of the production host (`sceneDrawAllHost()`):
* `setDepthRange` 0x2c50d9 stores (zNear, zFar) in `RetailVideoDriverState::depthRange` and counts the call. The
  original first flushes the driver's CBatchBuffer (vt+0x1d8, CCommonGLDriver::flush 0x2c5fa1), which orders batched
  geometry before the range change; the session has no CBatchBuffer owner, so the row records the range only.
* `setOption` 0x2c5a51 writes the application's option word (`RetailWorldSessionBoundaryOwners::setDriverOption`).
* `windowWidth` is sWindowWidth 0x4b538c (`RetailWorldSessionOwners::windowWidth`).
* `drawStencilShadow` 0x2d0885 **throws** (no ported node registers a shadow).

Evidence: `og382_camera_register.py` (port/build/reviews/OG-382, extending OG-377's `og377_camera_register.py`) runs
the original SViewFrustum ctor, recalculateProjectionMatrix, OnRegisterSceneNode (with the real lookAt,
setTransformState, recalculateViewArea) and render under unicorn, with the driver's real getOrientation3D,
Orientation3DViewTransform and Orientation3DProjectionTransform in its vtable (tan, tanf and atanf are the host
ucrtbase functions). Its 21 rows: OG-377's 9 (orientations 0..4, a straight-down camera, a rolled up vector at 5:3
under orientation 3, an inactive camera, a hidden one; recalculated under orientation 0), and OG-382's 12: the
projection recalculated under 1 and 3 (0x2bfe71's atanf branch) and registered under the same or another orientation,
under 2 and 4 (0x2bfe71 returns at once),
the zoom FOVs 6 and 22 degrees, a straight-down camera, and two rows whose FOV and aspect words change after the
recalculation without one. `tests/world_host_boundary.cpp` (`cameraRegisterOracle`) replays every visible row through
the production boundary: addCameraNode and the node's setters under the row's recalculation orientation (the kept
+0x284 words), then a plain FOV store and a screen change, then OnRegisterSceneNode under the row's orientation
(every ViewArea word), the camera-list registration and the render transforms. `storedProjection` covers the owner's
lifetime and the recalculations of setFarValue and CameraManager::setFOV across an orientation change.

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
| 4 | each city light, collada::CLightSceneNode (0x49c0b0) | root addChild 0x2dfd50, getSceneNodesFromType order (`buildCityRoot`) | ISceneNode 0x273335 (`animateLight`) | 'lght' listed; its listable descendants too | CLightSceneNode 0x259335 (`retailLightOnRegisterSceneNode`, OG-391) over `RetailCityScene::lightState` (OG-396: the ctor 0x2a00f1's LightData from the SLight row): registers pass 1 |
| 4 | each billboard root (CustomBillboardSceneNode, or a DefaultFactory collada::CSceneNode) | OctTreeAABB::BuildRootNodes 0x2dbbc9: setVisible(false) 0x2dbd64, root addChild 0x2dbda8, CleanParents(old parent) 0x2dbdb0, in its preorder, after the lights (`buildCityRoot`) | CustomBillboardSceneNode::OnAnimate 0x2f800d (`animateBillboardRoot`: RetailCustomBillboard, then CRootSceneNode::OnAnimate 0x29c541 over its subtree; visibility from updateVisibility's K23 host) | listed with its listable descendants | **throws** |
| 5 | CameraManager camera, CCameraSceneNode (0x489040) | first CameraManager::getInstance 0x2dfee6, addCameraSceneNode 0x218a45 (NULL -> root) (`addCameraNode`) | ISceneNode 0x273335: stores +0x24 (`cameraAbsolute`), then its children: the sky-box sun (hidden) and the sun glow (stores its +0x24) | 'cam_' listed; its child (the sun glow, step 8) throws | 0x256fbd: ported (`cameraOnRegisterSceneNode`, OG-377) |
| 7 | CustomSkyBoxSceneNode (0x4aa988) | root addChild 0x2e0034 (`attachSkyBox`) | ISceneNode 0x273335: stores +0x24 | 'sky_' listed | 0x2f8495 (ported, OG-387); render 0x2f9591 ported (OG-391) |
| 8 | sun glow CBillboardSceneNode (0x486fd0) | addBillboardSceneNode(NULL) 0x2e00a8; removed by the camera's addChild 0x2e019e | ISceneNode 0x273335: **throws** while a root child (no walk reaches it there) | 'bill' listed | 0x2521f1 and render 0x252759 ported (OG-391) |
| 12 | BulletTraceManager (0x4a9d48) | root addChild 0x2e03a0, after its ctor's 8 impact scenes (actor scenes) | 0x2f064d (ported) | 'unkn' listed | 0x2f035d (ported) |
| 12 | Trail mesh, CMeshSceneNode (0x48b4c0) | Trail::CreateMeshSceneNode 0x348cfd | ISceneNode 0x273335: returns while hidden (0x273340); visible: stores +0x24 | 'mesh' listed | 0x259c31: returns while hidden; visible: registers pass 6 (ported, OG-651) |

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
OnRegisterSceneNode 0x2d7a59 do not call it). OG-387: the snapshot does not survive the step. After the collect,
step 4 runs enableCulling, compileBatch 0x2dfe04 (which frees the 969 collected city nodes, OG-144; collectAllNodes
0x219535 pushes raw pointers without grab), toggleCullBatch 0x2dfe0a (+0x3e9 ^= 1), then getRenderableNodeList
0x2d6de8 (this + 0x3ac) and sets its used count to 0 (0x2dfe18). From then on GS3DStuff::updateVisibility 0x2dd7e0
clears +0x3ac (0x2dd818) and refills it each pass through AddRenderables 0x2dc20c: natively
`RetailVisibilityPass::frame().renderables`. The city node's subtree is never registered after the load.
`RetailWorldSessionBoundary::clearRenderableList` (world_session's load step 4, after attachBatchGrid) is that
toggle and clear; the boundary owners lend `renderableNodes` (the pass's list) and `visibilityNodes` (the visibility
host, which classifies each entry: `RetailWorldVisibilityHost::nodeClass`).

`registerSceneNodes` (drawAll's vt+0x188) runs CCustomSceneManager::OnRegisterSceneNode 0x2d7a59: OG-381: the batch
grid node (+0x3d8, compileBatch's) registers (below), then setVisible(!compiling), then each +0x3ac entry's own
OnRegisterSceneNode (vt+0x10) in order, the count re-read each iteration, then setVisible(true). Every registration
goes through `registerNode` (registerNodeForRendering 0x2d7b99) and is recorded in `registrations()` (node,
identity, pass, data, material, accepted) for the drawAll in progress. Per entry (the list's push order: visible
billboard subtrees, explosion / bloodSplash, objects, sunGlow, skyBox, bulletManager, player nodes, the lock
billboard, impacts, then the lights):
* a city root ('daer'), billboard root, container ('daen') and CEmptySceneNode ('emty'): CRootSceneNode::
  OnRegisterSceneNode 0x29c495 returns (+0x1d8 is 1 on every city root); collada::CSceneNode's and CEmptySceneNode's
  vt+0x10 is ISceneNode's 0x272871 (no child recursion);
* a city mesh ('daem', and an 'emty' mesh node: getType 0x2a27b1's database-path answer, same class): OG-399:
  CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 through `retailColladaMeshOnRegisterSceneNode`, the one owner
  actors use too (the boundary's `CityMeshNode`, `cityMeshRenderNode`); skin and LOD entries **throw**;
* the lights (the pass's last `city->lightCount()` entries): CLightSceneNode::OnRegisterSceneNode 0x259335
  (`retailLightOnRegisterSceneNode` / `retailDoLightRecalc`, OG-391) over the light's node words
  (`RetailCityScene::lightState`, OG-396: collada::CLightSceneNode ctor 0x2a00f1 over its decoded SLight row), the
  light's +0x24 and IsVisible (RetailCityScene's node); a visible light registers pass 1 (`cityLightRenderNode(i)`:
  vt+0x38 its +0x24 translation, vt+0x30 its BBox), recorded as `RenderNode::cityLight`. santa_monica.bdae's lights
  in getSceneNodesFromType order: 0 ambient-environment-light (kind 0: Type 3, the +0x194 copy only; BBox +-0.5 from
  the base ctor's doLightRecalc, EAC_BOX), 1 Direct01-light (kind 3: Type 2, Direction from the matrix, BBox 0,
  EAC_OFF);
* the sky box: CustomSkyBoxSceneNode::OnRegisterSceneNode 0x2f8495 registers (this, NULL, NULL, 2) when visible; its
  render 0x2f9591 (OG-391) runs `RetailSkyBox::render`, the one sky model, and records the driver calls below;
* the sun glow: hidden, CBillboardSceneNode::OnRegisterSceneNode 0x2521f1 returns (0x2521fe); visible, it registers
  (OG-391) its ISceneNode (`sunGlowRenderNode()`) with its SMaterial image (`sunGlowMaterial()`, type 13), data 1,
  pass 3: isCulled on EAC_BOX with getTransformedBoundingBox 0x272b05, then a transparent entry at layer -1;
* the bullet manager: BulletTraceManager's (below); a hidden trail returns (0x259c31), a visible one registers (OG-651);
* an actor node (OG-390): its own vt+0x10 through `retailActorOnRegisterSceneNode` (retail_actor_scene_draw.h), the
  ONE owner of actor registration, onto the session's scene manager (`ActorRegistrationHost`: getVideoDriver,
  isCulled, registerNodeForRendering 0x2d7b99, the node's scene's deformation pipeline). Per class:
  CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 for mesh and skin nodes (IsVisible, mesh, +0x155 refresh,
  driver, isCulled(this) on the node's +0x120 — culled: byte9 = 0 from buffer 1; otherwise +0x120 = 0 while each
  buffer registers CMaterial::get's SMaterial with data i + 1 in pass +0x174[i] ? 6 : 4 on a step-0 result of 4 or
  16, result 5 **throws** (mesh vt+0xc), then +0x120 restored); collada::CParticleSystemSceneNode 0x2a6261
  (getMaterial(0), data 0, pass 6, no visibility test); CRootSceneNode 0x29c495 with +0x1d8 == 1, collada::CSceneNode,
  CForceSceneNode and CEmptySceneNode return (0x272871; no recursion); an actor scene's light **throws** (0x259335:
  RetailActorScene keeps the light's SLight row index, not its node words). Each actor node
  is a `RetailActorSceneRenderNode` the boundary keeps (`actorRenderNode`) while a scene manager list names it
  (registerSceneNodes drops the others first; the wrapper holds only the node pointer it is keyed by, so it stands
  for that pointer as the original's entry node word does); its entries carry the CMaterial
  (`actorMaterial`). Its render: an ordinary 'daem' (or 'emty' over a mesh) node runs the one
  CColladaMeshSceneNode::render 0x2a2f5d (`retailColladaMeshRender`, OG-397) into the application driver's
  `RetailVideoDriverMeshDraw` records; a 'daes' skin node runs CSkinnedMeshSceneNode::render 0x2b26c9
  (`retailSkinnedMeshRender`, OG-402) into the same records (`actorSkin`); CParticleSystemSceneNode::render
  0x2ab179 runs into the same records too (`actorParticles`, OG-663), and drawAll's
  sorts **throw** when they would compare a CMaterial SMaterial (SDefaultNodeEntry::operator< 0x29f205 / the
  STransparentNodeEntry heapsort 0x29f149: no native SMaterial word image). The +0x120 construction values are
  modelled: geometry mesh 1 (ISceneNode ctor 0x274338), controller mesh / skin 2 (constructNode 0x296c60), particle 1.
  The switch-off `retailActorSceneDrawList` registers through the same function onto its own RetailSceneManager (no
  active camera: nothing culled) and renders that manager's solid list, then its transparent list; it keeps no
  registration lists of its own.

Stale entries: a drawAll that stops inside the walk leaves the entries registered before the stop in the scene
manager's lists until a drawAll completes. The load's drawAlls now complete (+0x3ac is empty until the first
GS3DStuff::update), so none are left at the switch; the stopped post-switch draws keep theirs.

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
them over. OG-387: the load's drawAlls (updates 31 to 33) reach it; the first records 6 batch draws.

The driver's dynamic CBatchBuffer (+0x4d8) has one owner, `RetailVideoDriverState::dynamicBatch`.
CCommonGLDriver::flush 0x2c5fa1 runs from setDepthRange 0x2c50d9 and from setOption(0x80, false). It counts each
call. It returns when nothing is batched, and **throws** when indices are held. No ported draw models
drawVertexPrimitiveList's batch branch (0x2c9144), so nothing is held. OG-391 review: that is a recorded gap, not
the original's state. CCommonGLDriver::drawVertexPrimitiveList 0x2c90f5 takes the branch when getOption(0x80) is set
(0x2c9118), `vertexEnd - vertexStart < +0x4e0` (0x2c9128; genericDriverInit stores 256 at 0x2c7dc6, setCurrentMaterial
rewrites it at 0x2c8058), the primitive type is not 0, 10, 3 or 1 and the indices are 16-bit. The world load sets
option 0x80 at step 1 and the batch grid's render restores it, so the bullet traces' (`RetailBulletTraceDraw`), the
sky box's and the sun glow's (`RetailVideoDriverVertexDraw`) EPT_TRIANGLES draws would normally be appended to
+0x4d8 and submitted by a later flush (the sky box's own flush at 0x2f96c6 for the sky; the next flush for the glow).
Those records stand for the call's arguments only; a consumer has to place them by that rule (+0x4e0 is not ported).

Evidence: `og358_scene_update.py` (port/build/reviews/OG-358) runs the original 0x2d7179 and the os::Timer functions
listed above unmodified under unicorn, over the real statics. gettimeofday and the root's vt+0x14 are captured.
`tests/retail_scene_manager.cpp` replays its 42 rows: the sentinel and additive paths, dontAnimate, a negative and a
NaN time, the 2^24 + 1 ui2f rounding, saturation, speeds 2.5 and -3, nested stop / start, the counter-1 stop,
LastVirtualTime and real-clock wraps. `tests/world_session.cpp` drives the production `updateScene` over the
retail load: OG-373: every update's root walk completes (34 updates to the GS3DStuff switch, then one after the first
GS3DStuff::update). OG-377: from update 31 each draw also runs drawAll, which stores the camera's ViewArea, (OG-381)
registers the batch grid (the first drawAll's selection is `RetailBatchGrid::frame`'s at that TickCount, one solid
grid entry) and, OG-387, completes over the empty +0x3ac; after the first GS3DStuff::update the list holds 18 entries
(13 actor, the bullet manager, 2 lights, the sky box, the sun glow); OG-390 / OG-391: the drawAll registers the actor
entries, the visible sun glow (pass 3, data 1, type 13) and the sky box and stops at the pthug skin entry (5); lent
lists check that a city root returns and (OG-396) that the trailing lightCount() entries run 0x259335 and register
pass 1 (one +0x174 entry each, the ambient light Type 3 / EAC_BOX, Direct01 Type 2 / EAC_OFF); row 16's drawAll
stops exactly at the load loop's last list's first light entry (OG-390 review: the K23 dynamicScene check, which restarts the
host's dynamic identities, runs after the rows, so the walked list never names an identity the host no longer binds);
the first GS3DStuff::update's updateVisibility reads the ViewArea of the camera before CameraManager
moved it (no billboard root shown), and the row-16 pass after it shows billboard roots the next scene update walks. It also checks the boundary's root children after
step 7 (city node, the step-4 lights, the 801 billboard roots, OG-381: the grid node, the camera, the sky box).
`og366_root_children.py` (port/build/reviews/OG-366) runs the original addChild / removeChild / remove /
OnAnimate / collectAllNodes(node) / CCustomSceneManager::OnRegisterSceneNode over hand-built nodes;
`tests/retail_actor_graph.cpp` (`rootChildren`) checks the same order rules on the native list.

## Switch-on path: what is drawn

On `--retail-session`, `drawState` composes Application::_Draw's update (OG-358, above), then (OG-377) the scene
manager's drawAll on the session's `RetailSceneManager` when Application +0x68 is set, then the StateMachine draw
(OG-284b). drawAll runs setDepthRange, setOption, the camera's registration and (OG-381) the batch grid's
registration (above), then (OG-387) walks +0x3ac. The load's draws (updates 31 to 33) complete: grid only, one
solid entry, its render's batch draws. Before OG-396 the `--retail-session` smoke's draw stop was at update 36 (the second draw after
the GS3DStuff switch at update 34; the first GS3DStuff::update's pass filled +0x3ac). OG-390 / OG-391: entries 0 to 15
(2 actor nodes, the sun glow, the sky box, the bullet manager, 11 actor nodes) register through their own vt+0x10, and
entry 16, the first light, stopped at doLightRecalc (no LightData).
OG-396: the lights register too (pass 1), so update 36's drawAll completes (registered and accepted: the grid, the sky
box, the sun glow and both lights; the 13 actor entries make no registerNodeForRendering call in the smoke and the
bullet manager has no trace). OG-396 review (temporary instrumented build, reverted): of the 13 actor entries, 9
(Plane02-mesh and 8 beretta_flash-mesh) are hidden (+0x12c clear: 0x2a2a1a returns before isCulled) and 4 are culled
by the smoke camera (+0x24 translation (-50752.25, -32711.8828, 1002.01172), ViewArea box x -60688.2..-49560.0):
collectible_glow-mesh, armor_vest-mesh and shadow-mesh (EAC_BOX: their boxes lie at x > -3100) and pthug-mesh-skin
(EAC_FRUSTUM_BOX: every corner in front of five of the six planes). tests/retail_scene_manager.cpp `og396SmokeCulled`
replays those boxes and that ViewArea through isCulled against an independent computation. The draw stop moves to update 37: `irr::scene::CColladaMeshSceneNode::
OnRegisterSceneNode 0x2a2a09 on billboard mesh node 598 (renderable entry 1): its per-buffer registration (CMaterial::
get 0x2a2625 SMaterials, the mesh's vt+0x2c buffer kind, the +0x174 pass bytes) has no native RetailSceneRenderNode on
the session's scene manager.` (a city billboard subtree's mesh, listed by updateVisibility). OG-399: city mesh nodes
register (below), so update 37's walk completes and its drawAll stops in the solid pass at the first registered
city mesh's render: `irr::scene::CColladaMeshSceneNode::render 0x2a2f5d (CCustomSceneManager::drawAll 0x2d87a9,
render vt+0x1c) on city mesh node 492 (mesh buffer 0): its setTransform(WORLD) / setMaterial / drawMeshBuffer have
no native video driver record on the session's scene manager.` OG-397: that render records driver rows (below), so
update 37's drawAll completes (11 city mesh draws, 50 batch draws and 4 vertex draws recorded by then) and the draw
stop is the frame's missing consumer: `CCustomSceneManager::drawAll 0x2d87a9 (Application::_Draw 0x2d5058): its 11
CColladaMeshSceneNode::render 0x2a2f5d mesh draws (and 50 batch / 4 vertex draws) on the session's video driver have
no Vulkan consumer on the switch-on path; their owner is the switch-on 3D frame (OG-286 / OG-290).` (vulkan.cpp
drawState; with that check removed, a diagnostic run draws all 400 updates with no other stop.) OG-286b: the
switch-on 3D frame consumes the records (below) and the check is gone: the smoke has no draw stop. Blockers:
* The switch-on smoke has no update stop: it reaches 400 updates (the GS3DStuff switch at update 34) and the
  update's root walk completes on each (OG-373, above). OG-286b: it has no draw stop either; 369 frames draw a 3D
  frame (updates 31 to 400 except the switch update 34).
* OG-391 review: a CGameFactory skin node that is not culled stops the walk. Its CColladaMeshSceneNode::
  OnRegisterSceneNode 0x2a2ad6 reads the mesh's onPrepareBufferForRendering (vt+0x2c), whose native owner is the
  scene's `RetailActorDeformationPipeline`, and production composed one for CCarFactory scenes only
  (world_session.cpp `RetailColladaSceneFactory`). The smoke's camera (+0x24 at (-50752.6, -32711.9, 1002.01)) culls
  the three actor nodes near the origin; the test rigs' first post-switch walk (camera +0x24 at (0, 450, 150)) does
  not, and stopped at renderable entry 5 of 18, `pthug-mesh-skin`. OG-402: CGameFactory and the player's scenes
  compose the DefaultFactory pipeline (below), so the walk and the drawAll complete.
* After the walk, drawAll's solid pass renders the actor entries first: an ordinary mesh node records its
  CColladaMeshSceneNode::render 0x2a2f5d draw (OG-397), a skin node its 0x2b26c9 draw (OG-402); the particle render
  (0x2ab179) stopped there until OG-663 gave it a driver record, before the sky box and the sun glow render. An actor entry also makes the
  sorts throw (0x29f205 / 0x29f149 compare its CMaterial SMaterial, which has no word image) once the window is wider
  than 800; the smoke's lists hold no actor entry, so its order does not depend on them.
* OG-286b: the batch grid's, the city mesh nodes' and the OG-391 sky box / sun glow records are drawn by the
  switch-on 3D frame (below). An actor mesh record and a bullet trace record (`takeBulletTraceDraws()`) throw there,
  naming their next owner (OG-286c); the smoke records neither. OG-286c: both are drawn (below).

Application +0x68 (the "draw the scene" flag) has one native owner, `RetailApplication::drawAllFlag`. The GS* menus
write it through `RetailApplicationGSMenus::setDrawAll`. The world load's step 13 `Application::SetDrawAll(true)`
writes it through `RetailSessionHost::setDrawAll`, over `RetailWorldSessionOwners::applicationDrawAll`
(`RetailApplication::drawAllWord()`). A session host built without an application throws on that row.

With the switch off (the default), CityRender is unchanged: `flushTransparent` keeps its gate and sort,
now through the shared helpers.

## OG-286b: the switch-on 3D frame

With an application world session (`--retail-session` / OPENGANGSTAR_RETAIL_SESSION=1), vulkan.cpp drawState
renders what each Application::_Draw's drawAll recorded on the session's video driver, in the frame that recorded it,
before StateMachine::draw and the 2D overlays paint on the same frame. The owner is `SessionFrameRenderer`
(vulkan.cpp); the default Play path, the opening smoke and `--smoke-test` never build one.

* **Call order.** `RetailVideoDriverState::callOrder` (`takeDriverCalls()`) lists the driver calls across the record
  lists in the order they were made: each draw names its list (batch, vertex, mesh, bullet trace) and its index since
  that list's last take; `setDepthRange` carries its range; CCameraSceneNode::render 0x256324's
  setTransform(ETS_PROJECTION) and setTransform(ETS_VIEW) carry their matrices. The renderer takes every list and
  the order in the same frame, checks that the order names each record once, and submits in that order. A draw before
  any camera transform throws.
* **One material renderer.** `CityMaterialPipelines` holds what both frames use to draw the original's materials: the
  render pass and targets, the city.vert / city.frag pipelines per material type (plus the sky and the sun glow
  pipelines), the BRES material textures with their descriptors, the texture-matrix bindings and the samplers.
  CityRender (switch off) derives from it. So does SessionFrameRenderer, whose pipelines use a dynamic viewport so
  that glDepthRangef becomes the viewport's depth range. The shared steps are `reserveCityMaterial`,
  `loadCityMaterialTexture`, `prepareCityMaterialTextures`, `prepareCityTargets`, `prepareCityPipeline`
  (`CityPipelineOptions`), `cityMaterialDescriptor`, `citySkyFragment` and `cityReflectionView`.
* **Render pass compatibility (OG-445).** A pipeline may only draw inside a render pass compatible with the one it
  was created against, and compatibility requires identical subpass dependencies (VUID-vkCmdDraw-renderPass-02684).
  `citySubpassDependencies(finalLayout)` is the one definition: one incoming dependency (external to subpass 0, color
  output and early fragment tests), plus an outgoing one to the transfer stage when the color target ends in
  TRANSFER_SRC_OPTIMAL (the session frame's readback). `prepareCityTargets` builds its pass from it and records the
  layout in `CityMaterialPipelines::targetLayout`. The opening smoke's material pixel proof
  (`verifyCityMaterialPixels`) draws with the swapchain pass's pipelines into its own offscreen pass; before OG-445
  that pass had no dependencies, so every proof draw (64 per opening-smoke run, every matrix checkpoint included)
  raised 02684. It now takes the swapchain pass's dependencies (`city.targetLayout`) and keeps its explicit barrier
  before the readback copy. Since the OG-445 review that barrier also does the transition to TRANSFER_SRC_OPTIMAL
  (the proof pass ends in COLOR_ATTACHMENT_OPTIMAL; attachment layouts do not affect compatibility): a final layout
  transition runs in the pass's implicit outgoing dependency (BOTTOM_OF_PIPE), which the barrier's
  COLOR_ATTACHMENT_OUTPUT scope does not chain with, and synchronization validation reported a
  SYNC-HAZARD-READ-AFTER-WRITE on each of the 52 readback copies. Dependencies only order work, so rendering is
  unchanged: the 52 proof pixel checks, the
  opening digest 0x51cf5fe1673f877f, the retail-session pins and every matrix checkpoint log are byte-identical before
  and after. With VK_LAYER_KHRONOS_validation (SDK 1.4.363, message limit off) `--smoke-test`, the opening smoke,
  `--retail-session` and checkpoints 18..37 now log no validation error or warning, synchronization validation
  included. CTest
  `vulkan_validation_smoke-test` and `vulkan_validation_opening-smoke-test` (tests/vulkan_validation.cmake, defined
  when OPENGANGSTAR_RETAIL_ASSETS is set) run those smokes under the layer and fail on any `Validation Error`; they
  are skipped when the layer is not installed (the layer neither announces nor creates its log file).
* **Geometry.** The batch vertices and the billboard mesh ranges come from the session-fed `CityStaticBatches` over the
  step-4 objects (one CityDrawData per renderer). A batch draw is drawn with its recorded u16 indices over the batch's
  compiled vertices; the grid node's +0x24 must be the identity (the compiled vertices are world space). A city mesh
  draw poses its billboard mesh range at the record's world matrix (`poseCityBillboardMesh`, the same posing the
  switch-off frame uses) and draws the range's surface with the record's SMaterial (`cityBatchMaterialSurface`, the
  same conversion the compiled batches use). Sky box and sun glow draws are drawn from the record's S3DVertex vertices
  under its world matrix.
* **Camera.** The camera rows are projection * view as CCommonGLDriver composes them (`retailVisibilityRowProduct`),
  with the y axis flipped for Vulkan, as cityCameraMatrix does on the switch-off path.
* **Sun glow submission point.** The glow's drawVertexPrimitiveList appends to the driver's CBatchBuffer while option
  0x80 is set; the batch is submitted at the next flush (setDepthRange, setOption(0x80, false) before the batch grid's
  renderBatch, the sky box's own flush, or endScene 0x2c5308's flush, vt+0x1d8, checked with llvm-objdump; OG-286b
  review: also setTransform 0x2c7688's ETS_VIEW / ETS_PROJECTION cases, 0x2c771a / 0x2c7764, which flush before
  storing the matrix, while ETS_WORLD's 0x2c773e does not). The renderer submits a pending glow at those points. In
  the smoke the glow is the frame's last draw (depthRange, PROJECTION, VIEW, batch draws, mesh draws, depthRange(1, 1),
  sky, depthRange(0, 0.8), glow), so it reaches endScene's flush; the earlier flush points are not exercised there.
  OG-286c: a drawMeshBuffer submits the pending draws first (below), where OG-286b threw.
* **Output.** The frame is rendered offscreen at the surface's size (OG-740, below), cleared as _Draw clears (black, depth 1), read back
  into the frame with alpha forced opaque (the EGL surface has no alpha), and the 2D layers paint over it.
  OPENGANGSTAR_FRAME_DUMP writes the latest one as `menu_session_3d.bmp`.
  **Known limitation (OG-286b review):** the readback is a synchronous CPU round trip on every switch-on frame (one
  submission, `vkQueueWaitIdle`, a picture-sized copy into host-cached memory, then the CPU 2D layers and the usual
  frame upload). It matches the switch-on path's CPU-composed 2D frame (`present` uploads the CPU image each frame) and
  costs little at the 480 x 320 screen (the whole SessionFrameRenderer::render, command build included, measured median
  0.57 ms, p95 0.74 ms over the smoke's 369 frames, Release), but it is a stand-in: composing the 2D layers on the GPU over
  the 3D target (no readback) is the target design once the switch-on 2D layers draw through Vulkan. The switch-off
  CityRender path is unaffected (it renders straight into the swapchain).
* **Size (OG-740).** The original draws the scene and every 2D layer on the whole surface: `nativeResize` 0x2d1420 and
  `CCommonGLDriver::setViewPort` 0x2c636d set `glViewport` to sWindowWidth x sWindowHeight (854 x 480). The device
  screen (569 x 320) is only the size the 2D projection is made from (beginScene2D 0x2c9400), so the original itself
  magnifies all of its 2D by 1.5, with GL_LINEAR texels at the surface's resolution. The port does the same:
  `sessionPictureSize` (vulkan.cpp) is the size of the 3D picture and of the CPU picture the layers are painted on, and
  `RetailVideoDriver2D::beginScene2D` takes the device screen as the projection's size. Every 2D coordinate, touch region
  and the camera's aspect stay the device screen's. `OPENGANGSTAR_OG740_DEVICE_SIZE=1` (diagnostic only) draws at
  569 x 320 as before.
* **Depth range (OG-286b review).** The camera's depth row is remapped from GL ES 1.1's clip volume (-w..w) to
  Vulkan's (0..w), z' = (z + w) / 2, so the viewport's (minDepth, maxDepth) = the recorded glDepthRangef(n, f) gives
  exactly GL's window depth n + (f - n) * (z / w + 1) / 2 and GL's near clip.
* **Digest.** Each frame has an FNV-1a digest over its commands: the kind, recorded indices and world matrices and
  the posed and S3DVertex vertices as the call order produces them, then each command as it is submitted (the
  viewport depth range, camera rows, fragment constants, vertex / index streams and index range; OG-286b review: so
  a change of submission order, depth range or camera changes the digest). The
  retail-session smoke prints it per frame and checks the update-37 frame, the last frame and the frame count. The
  smoke's session runs on the simulated device clock, advanced 33 ms per update, so its frames are reproducible
  (the application keeps the steady_clock).
* **Open items (OG-286c).** Actor mesh draws (`RetailVideoDriverMeshDraw::Source::actorMesh`: the deformed vertex
  streams and `RetailActorMaterial`), the skin / particle renders (they stop in drawAll first, OG-402) and the bullet
  traces throw in the renderer, naming the next owner. Scene brightness is 1 (the switch-off frame's fade and mission
  cover terms have no switch-on owner yet). OG-286c closes these (below) except the particle render, which OG-663
  closes.

## OG-286c: the switch-on 3D frame's actor, skin and bullet trace records

`SessionFrameRenderer` (vulkan.cpp) now consumes every record kind the session's video driver makes:

* **Actor mesh and skin draws.** A `RetailVideoDriverMeshDraw` with `Source::actorMesh` (CColladaMeshSceneNode::render
  0x2a2f5d) or `Source::actorSkin` (CSkinnedMeshSceneNode::render 0x2b26c9, the deformed `skinBuffer`) is converted by
  the switch-off actor list's own conversion, now public: `retailActorDrawListMesh` / `retailActorDrawListSkin`
  (retail_actor_scene_draw.h) run the same `Builder::ordinary` / `Builder::skinned` the switch-off `SwitchOffDraw`
  driver runs (world-space CityVertex streams, the shared nonfinite-triangle rule, the registry's material selection).
  The frame draws the surface with the node's CMaterial through the material pipelines (`materialPipelines[type][0]`,
  no culling, as CityRender's actor surfaces), `cityFragment` and `cityMaterialDescriptor`. The actor vertices follow
  the frame's S3DVertex vertices in the dynamic buffer and their u32 indices follow the u16 ones. An actor material's
  texture-matrix binding is made at its first draw (`SessionFrameRenderer::actorBinding`, through
  `writeCityMaterialBinding`, the step `prepareCityMaterialTextures` now uses for the reserved bindings), because the
  actor materials are live words the frame cannot reserve when it is built. OG-286c review: the actor textures and
  bindings a session draws are open-ended (every actor scene it loads), so the frame counts the sets it allocates
  after construction (`reserveDriverSet`): when the 256 extra sets of the texture pool are used, it adds a pool of 256
  more (a Vulkan 1.0 pool asked past its size is undefined behaviour, not a reliable error). The bindings are kept per
  key for the session's frame renderer, which a new session or frame size replaces.
* **The skin rows' call order.** OG-402 recorded the skin draw without its `RetailVideoDriverCall`, so a consumer could
  not place it (world_host_boundary.cpp `ActorMeshDriver::drawSkinMeshBuffer` now pushes it like the ordinary node's).
* **Submission order of a drawMeshBuffer (llvm-objdump).** CCommonGLDriver::drawMeshBuffer 0x2c58f1, with +0x544 (the
  compile recorder) NULL: getBufferLink (vt+0x1fc, CNullDriver 0x2bf9b9) is NULL, because isHardwareBufferRecommend
  0x2bf8e1 reads the buffer's mapping hints (vt+0x6c / vt+0x70) and a CColladaMeshBuffer's are the ctor's EHM_NEVER
  (0x2a1b69 stores r5 = 0 at +0x108 / +0x10c, 0x2a1c44..0x2a1c4e; CMeshBufferProxy 0x2a20c1 / 0x2a20d1 forward to its
  source; the game never calls setHardwareMappingHint). So it calls drawVertexPrimitiveList vt+0xa8 = 0x2c90f5 with
  the buffer's arrays. There, with option 0x80 set, a batchable draw (vEnd - vStart below +0x4e0, a primitive type other
  than 0, 1, 3, 10, 16-bit indices) is appended after the pending ones (setCurrentMaterial 0x2c7ff1 flushes first on a
  material mismatch), and any other draw flushes first (0x2c9280: option 0x100 is clear, the word is the CNullDriver
  ctor's 0x12 plus the world load's 0x80) before drawing (0x2c8c49). Either way the pending draws reach the screen
  before it, under their own camera and depth range, so the frame submits the pending batch at a mesh draw instead of
  throwing (OG-286b's stop; it is reached as soon as a transparent actor entry renders after the sun glow).
* **Bullet traces.** BulletTraceManager::render 0x2f09c5's records (`RetailBulletTraceDraw`) are drawVertexPrimitiveList
  calls (EPT_TRIANGLES, EIT_16BIT, at most 24 vertices) under the ctor's SMaterial and setTransform(ETS_WORLD,
  identity). They are batched like the glow (option 0x80 is set while drawAll renders the transparent list) and join
  the same pending list (`pendingBatch`, submitted in call order at the next flush). The SMaterial is type 13 with
  flags 2, 256, 512 and 1024 off over the ctor's 0x387: depth test on, depth mask off, culling off, the state the type-13
  material pipeline has; another type or any other flags word than 0x85 throws (OG-286c review: the check was the
  three bits only). The vertices go through the sky / glow S3DVertex conversion (`citySkyVertex`). The ctor's colours
  (0x2f1092..0x2f1128) are SColor 0xffaaaaaa and, for every third vertex, 0xff007777; convertVertexType 0x2c65a9
  copies the word unchanged (0x2c65fa..0x2c6600) and setupArrays passes it to glColorPointer as bytes, so byte 0 is
  red (`retailMaterialRgba`, as glColor4ub(+0x54..+0x57) reads the material colour): (0x77, 0x77, 0x00).
* **Scene brightness: the owner is ScriptManager::draw.** The switch-off frame multiplies its fragment brightness by the
  startup, cinematic-track, next-mission, return-to-LC, arrival, payphone-reveal and script-19 fades and by the Mission
  cover (`missionCover`). None of these is a 3D term in the original: Application::_Draw's ScriptManager::draw
  0x33fe71 paints them after the scene as screen rectangles, drawFade 0x33d2f5 (draw2DRectangle(SColor(s_fadeIntensity,
  0, 0, 0), screen)) for the script fades and Mission::draw 0x33620d's rectangle for the mission cover. On the switch-on
  path both already run in `RetailWorldScriptManagerDraw` (OG-354) over the frame the 3D renderer returns, so the 3D
  frame keeps brightness 1 and the switch-off approximation needs no switch-on twin.
* **Counts.** `Result` and the smoke's per-frame line split the mesh records by source: batch, city mesh, actor mesh,
  actor skin, vertex and bullet trace draws (before, "mesh" counted skin rows with the city meshes).
* **Coverage.** The retail-session smoke culls every actor and fires no shot, so its digests are unchanged (369 frames,
  update 37 0x19f2e91478d27796, update 400 0x34cf3e141d84bb0e). tests/world_session.cpp's post-switch rig (camera at
  (0, 450, 150), which sees pthug) checks that the drawAll's call order names every mesh record (the skin row included)
  and converts its 4 actor records (1 skin) through the shared conversion into 466 vertices and 1707 indices, pinned as
  digest 0x107fdbb4c450e480. A temporary instrumented build (reverted; port/build/reviews/OG-286c/scripts/og286c_diag.patch) with actor culling off
  and a bullet trace every 20 updates from update 100 drew 13 actor mesh + 3 skin draws at update 36, 1 + 1 per frame
  after, and bullet traces in 18 frames through Vulkan, with no draw stop and no validation-layer message.
  OG-286c review: the retail-session smoke now ends with an actor probe frame. After the 400 pinned updates, update
  401 and its _Draw run with `RetailWorldSessionBoundary::setActorCullingProbe` set (actor registration answers
  isCulled false; diagnostic only, cleared again), so the switch-on frame draws the player's actor mesh and skin
  records through Vulkan: 19 batch, 8 city mesh, 1 actor mesh, 1 actor skin and 2 vertex draws, digest
  0xd8bcb33fbba38a3c, required by the smoke. Bullet traces have no such probe (they need a shot). OG-405: the
  culling is the original's, and the smoke then runs to update 481, its first natural actor frame (below). OG-407:
  the probe is retired (the smoke's natural frames now draw actor mesh and skin records, below) and
  `setActorCullingProbe` is removed; actor registration always answers CSceneManager::isCulled.
* **Still open.** The readback (above) is still a CPU round trip. (OG-663: CParticleSystemSceneNode::render 0x2ab179 is
  drawn, NPC.md "OG-663".) (OG-515: the drawAll sorts with an actor entry are ported, HUD.md
  "OG-515".)

## OG-405: the smoke's actor culling is the original's

The OG-286c review asked why the `--retail-session` smoke culls every actor node, the Player's included. The answer is
the opening cinematic: the original culls them too.

* **Where the actors are.** The Player (pthug-mesh-skin, EAC_FRUSTUM_BOX, and its shadow-mesh, EAC_BOX) stays at
  (0, 0, 94.24) through the 400 pinned updates. Load step 9's `new PlayerTest` sets no position, the startup script 94
  never moves it, and script 17's command 6, MoveTo(Marker_C2M0_P, Player), runs only at update 685 (CAMERA.md
  "When the Player is placed"). The pooled pickups (collectible_glow, armor_vest) sit within about 3.4 km of the origin.
* **Where the camera looks.** Script 94's CamSets put the camera on SceneCamera_C2M0_08 and pan it to
  SceneCamera_C2M0_07 over 20 s, (-50728, -32708, 1002) at update 37 to (-46240, -32009, 1072) at update 400, looking
  away from the origin (about 45 to 50 km away). Every actor box near the origin lies outside the ViewArea box
  (EAC_BOX) and wholly in front of a frustum plane (EAC_FRUSTUM_BOX).
* **Original execution.** `og405_actor_culling.py` (port/build/reviews/OG-405) runs the original CSceneManager::
  isCulled 0x219d2d, and for ordinary actor mesh nodes ISceneNode::getTransformedBoundingBox 0x272b05 (transformBoxEx
  0x243cad on +0x24), under unicorn over the smoke's own isCulled calls, recorded by a temporary instrumented build
  (reverted): each node's +0x120, local box, absolute matrix, +0x128 flags and transformed box, and the camera's
  SViewFrustum. 36 rows at updates 37, 400, 481, 685 and 686: all 36 original results equal the port's, and every
  recorded transformed box equals the original getter's recomputed box. tests/retail_scene_manager.cpp
  `og405SmokeActorCulling` replays them (`retail_scene_manager_og405_original.inc`): the Player's skin is culled at
  37, 400 and 481 and kept at 685 and 686.
* **The +0x120 words** are the ones OG-390 established (geometry mesh 1, controller skin 2, from the ISceneNode ctor
  and constructNode 0x296c60); the frustum is OG-377's / OG-382's camera.
* **The natural actor frame.** At update 481 the cinematic pan reaches a SpawnPoint car: its four wheels and its
  shadow pass isCulled and render (5 actor mesh draws through the switch-on frame; its CSkinnedMeshSceneNode body
  stays culled, EAC_FRUSTUM_BOX). The smoke requires update 481 to be the first frame with actor draws: 17 batch,
  4 city mesh, 5 actor mesh, 0 actor skin, 2 vertex, digest 0xefc4d7260c38a8e7 (the same digest with and without
  OG-286c's probe frame, so the probe left no state behind).
* **The natural skin frames (OG-407).** The first natural actor skin draws come later: the car body at update 665 and
  the Player after its MoveTo (update 685: 4 actor mesh and 2 actor skin draws, then 11 and 2). OG-405 found them
  behind two HUD draw stops at script 94's handoff to script 17 (update 587): Cash::drawCash 0x327a71's
  StringManager::formatAmount 0x34b3c5 and the switch-on HUD's Map::draw 0x328c49. OG-407 removed both (HUD.md,
  MINIMAP.md "Switch-on draw (OG-407)"), so the smoke now reaches them on its own; see "OG-407" below.
* **Still open.** At update 685 the Player's shadow-mesh is still culled: its +0x24 absolute matrix is still the
  origin's (its +0x128 has no 0x200, so 0x272b05 returns the cache, as in the original). The shadow's local position is
  set by Character::updatePosition (ACTOR_SHADOW.md), which ran in update 685 before the script pass's MoveTo, so the
  update-685 walk has nothing new to apply; update 686's updatePosition moves it, and at 686 it renders.

## OG-407: the retail-session smoke to update 686

With the HUD's two stops at update 587 gone (the application's StringManager bound to the session, MiniMap::draw2d's
Map::draw rasterised through the HUD's RetailVideoDriver2D; HUD.md, MINIMAP.md), the `--retail-session` smoke runs its
400 pinned updates and then updates 401 to 686 with no draw or update stop, culling as always:

* **Pinned frames.** 369 frames to update 400 (update 37 0x19f2e91478d27796, update 400 0x34cf3e141d84bb0e), unchanged;
  then, required in order:
  * update 481, the first frame with actor draws: 17 batch, 4 city mesh, 5 actor mesh, 0 actor skin, 2 vertex,
    0xefc4d7260c38a8e7 (unchanged without the probe frame);
  * update 665, the first frame with an actor skin draw (the SpawnPoint car's car_body-mesh-morpher-skin): 18 batch,
    7 city mesh, 10 actor mesh, 1 actor skin, 2 vertex, 0x94f1407db1f14e7f;
  * update 685, script 17's MoveTo(Marker_C2M0_P, Player) and CamSet(SceneCamera_C2M0_06): the Player's
    pthug-mesh-skin and char_juan render (2 skin draws) while the Player's shadow-mesh keeps the origin's absolute
    matrix and is culled: 18 batch, 8 city mesh, 4 actor mesh, 2 actor skin, 2 vertex, 0xec63681a3579b393;
  * update 686, the Player's shadow and nodes render too: 19 batch, 8 city mesh, 11 actor mesh, 2 actor skin,
    2 vertex, 0x151ca60e0b765c32;
  * the HUD: the only switch-on HUD frame with the MiniMap in updates 401 to 686 is update 587's (script 94's
    UnlockScript(17) frame, under script 17's FadeOut on screen): 18 HUD draw commands (the RetailHudDrawList
    ApplicationWorld::lastHudDraw rasterised, FNV-1a over every command field) 0x2510b75b690d3d5a. The HUD layer's
    pixels sit over the GPU's 3D readback, so the smoke pins its draw list and tests/retail_video_rect.cpp pins its
    rasterisation.
* **The probe is retired.** These natural frames draw actor mesh and skin records through the switch-on frame, so
  OG-286c's actor probe frame (update 401 with `setActorCullingProbe`) and the probe itself are removed.
* **OG-405's rows from a real run.** The oracle's isCulled rows (37, 400, 481, 685, 686) were recorded again from this
  smoke with OG-405's diagnostics only (no HUD bypass, no OG405_UPDATES; port/build/reviews/OG-407/scripts/
  og407_diag_run.sh) and run through og405_actor_culling.py: 36 rows, 0 original/native mismatches, and the regenerated
  tests/retail_scene_manager_og405_original.inc is identical to OG-405's.

## OG-399: city mesh node registration

From the ARM disassembly (`og399_city_mesh_registration.py`, port/build/reviews/OG-399, runs the original
CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 with the original onMaterialChanged 0x2a2dd9 (node vt+0xf4) and
IColladaMesh::onPrepareBufferForRendering 0x2b2e11 (mesh vt+0x2c) under unicorn; `tests/retail_actor_scene_draw.cpp`
`cityMeshRegistrationOracle` replays its 8 rows; the OG-399 review added row 8 and +0x120 2):

* **One function.** `retailColladaMeshOnRegisterSceneNode` (retail_actor_scene_draw.h) is 0x2a2a09 over a
  `RetailColladaMeshRegistration`: IsVisible +0x12c and mesh +0x14c return; +0x155 set runs onMaterialChanged
  (`retailColladaMeshOnMaterialChanged`: per material CMaterial::get, getMaterialRenderer vt+0x154, isTransparent
  vt+0xc; a NULL renderer counts solid) and clears it; getVideoDriver; isCulled over +0x120: culled writes byte9 = 0
  from buffer 1 only; otherwise +0x120 = 0 while every buffer sets byte9 = 1 and registers CMaterial::get's SMaterial,
  data i + 1, pass +0x174[i] ? 6 : 4 on a step-0 result of 4 or 16 (5 **throws**, mesh vt+0xc), then +0x120 is
  restored. The actor path (`meshOnRegisterSceneNode`) and the session's city mesh nodes both call it.
* **City mesh nodes.** `RetailWorldSessionBoundary::cityMeshOnRegisterSceneNode` keeps one `CityMeshNode` per graph
  node (its binding's mesh, the +0x174 / +0x155 cache, +0x120 = 2: loadCityPart 0x2df1f5's SetCulling 0x2dc079
  (node, EAC_FRUSTUM_BOX) at 0x2df28c over the whole part, over the ISceneNode ctor's 1; and one SMaterial image per
  buffer) and a `CityMeshRenderNode` (getTransformedBoundingBox 0x272b05: the node's +0x24 over the mesh box;
  rendering layer 0, camera offset 0). The images come from the city's one material owner: `resolveCityMaterial`
  through `retailCityMeshMaterialWords` (retail_batch_grid.h), the block compileBatch's material words already used
  (loadCityPart's SetMaterialFlag 2 / 4 / 16, SetMaterialTypeCondition, CMaterial::get's texture copy and dirty bit 1).
  ITexture pointers are the compile stream's texture identities (`retailBatchCityTextureIdentity`).
* **'emty' mesh nodes.** getType 0x2a27b1 answers 'emty' for a mesh whose database path names car_light,
  light_park, light_street, stage_light or sign; the class keeps vt+0x10 0x2a2a09, so such nodes register like
  'daem'. render 0x2a2f5d strstr's the same five strings and returns before getVideoDriver, so they draw nothing.
  `retailActorColladaMeshClass` (retail_actor_material.h) now accepts them for the +0x155 notify and refresh (before
  OG-399 only 'daem' / 'daes' did), and the switch-off draw list and the session actor render return for them.
* **Byte 9** belongs to the mesh buffer, shared by every node over the same mesh (the last write stays): the
  boundary keeps it per mesh (`cityMeshBufferByte9`).
* **Not modelled:** a CMaterial shared between nodes of the same root library (each node / buffer owns an image);
  ReadOnlyMaterials (+0x154, the ctor's 0) and a buffer without a node material **throw**; with a NULL driver the
  original's onMaterialChanged dereferences NULL (the session always has one). The city mesh render 0x2a2f5d (its
  setTransform / setMaterial / drawMeshBuffer driver records) is the new stop (OG-397: ported, below).

## OG-402: CSkinnedMeshSceneNode::render and the CGameFactory deformation composition

From the ARM disassembly (`og402_skinned_mesh_render.py`, port/build/reviews/OG-402, runs the original
irr::collada::CSkinnedMeshSceneNode::render 0x2b26c9 and operator*(CMatrix4, SMatrix) 0x2b12e9 under unicorn with the
driver / mesh / buffer vtables and CMaterial::get recorded; `tests/retail_actor_scene_draw.cpp`
`skinnedMeshRenderOracle` replays its 13 rows):

* **The function.** SceneManager (+0x118) vt+0x1c getVideoDriver, then +0x14c: NULL mesh or NULL driver returns.
  Skin byte +0x25 (skinning) or +0x24 (process buffers) set: setTransform(ETS_WORLD, IdentityMatrix) (0x2b270a);
  else getType (vt+0x24) != 2 or byte +0x26 (the ctor's isIdentity of IdentityMatrix * bindShape, 0x2b18f4) set:
  setTransform(ETS_WORLD, +0x24) (0x2b27ca); else setTransform(ETS_WORLD, +0x24 * SSkin(+0x70)+4) (0x2b27ee).
  getMeshBuffer(data - 1) (CColladaSkinnedMesh 0x2b0e0d: unchecked; NULL returns); +0x25 set and +0x24 clear:
  onPrepareBufferForRendering(1, driver, data - 1) & 4 marks the release; the material as 0x2a2f5d (+0x154);
  setMaterial (vt+0x44), drawMeshBuffer (vt+0xe4), then the marked releaseProcessBuffer (mesh vt+0x30).
* **One owner.** `retailSkinnedMeshRender` over a `RetailSkinnedMeshRender` (retail_actor_scene_draw.h). The actor
  adapter (`retailActorSceneNodeRender`, used by the session's actor render nodes and the switch-off list) takes the
  skin's `RetailDeformationMesh` process from the node's scene composition: `prepareBuffer` is its
  `prepare(1, buffer)`, `releaseProcessBuffer` its `release`, and the draw passes the proxy buffer's current
  `RetailDeformationView` to `RetailActorMeshDriver::drawSkinMeshBuffer`. The switch-off list's skinned CityVertex
  build no longer prepares or releases on its own.
* **Records.** The session's skin draw is a `RetailVideoDriverMeshDraw` with `Source::actorSkin`: the original's
  driver calls are the same three (setTransform, setMaterial, drawMeshBuffer), so no new record kind. Its `mesh` is
  the view's geometry, `world` the setTransform matrix (identity for a software-skinned buffer), `actorMaterial` the
  node's CMaterial, and `skinBuffer` the `RetailDeformationView` (the skinned positions / normals at the draw).
* **The composition (the gap).** CGameFactory's vtable 0x4a8ae8 overrides only the destructors and createNode
  0x2dbf59; createSkin / createSkinNode 0x29d061 and createMorph 0x29d27d are CColladaFactory's (vtable 0x4999d0),
  so a CGameFactory scene's skins are the DefaultFactory deferred composition. PlayerTest::switchContext 0x301cc0
  passes CColladaDatabase::DefaultFactory. Both `RetailColladaSceneFactory` (CGameFactory) and
  `RetailWorldPlayerContext::constructContextScene` now create a DefaultFactory `RetailActorDeformationPipeline`
  whose ownership the returned scene reference shares (CCarFactory's is unchanged and still the only registered
  one). The boundary's actor driver finds it through `retailActorNodeDeformation` (the nearest scene root above the
  node: `rootScene()` answers only on a root).
* **Rigs.** tests/world_session.cpp row 16's drawAll completes over 18 entries (1 sun glow, 5 mesh draws, 1 actor
  skin draw); the post-switch walk registers the pthug skin node and renders it in drawAll order with no stop
  (OG-387 block); tests/retail_script_manager_draw.cpp requires the pthug actorSkin draw.
* **Still throws (reachability).** CParticleSystemSceneNode::render 0x2ab179 was in this list; a burning or exploding
  car and blood do register particle entries on the session paths, and OG-663 draws them. (OG-515: the drawAll
  sorts 0x29f205 / 0x29f149 / 0x29f005 over actor entries no longer throw: RetailSceneDrawAllHost::actorMaterialWords,
  HUD.md "OG-515".) ReadOnlyMaterials (+0x154): no caller of setReadOnlyMaterials 0x2a2699.
* **Review.** The session's actor driver (a boundary member) holds a skin's scene composition for that render only,
  so no scene outlives its owner's release (SceneNodeManager::tearDown 0x3221ad) through the driver. A proxy buffer
  with no current position stream (a disabled skin over a deferred, unprepared source) stops the session record as it
  stops the switch-off list. The switch-off list's skinned output is bit-identical to the pre-OG-402 build (48
  draw lists, 46 of them over the actual assets; 90 skin registrations); the opening smoke never builds one (vulkan.cpp
  `retailActors` has no production owner), so its digests do not cover skins. Tests added: the 0x2b27ca branch on the
  switch-off list (transformed proxy stream), byte +0x26 from a near-identity bind shape (WORLD = +0x24 bit for bit),
  a second mesh buffer's material, the pthug skin rendered disabled through the session driver, and the pthug
  composition leaving with the session, and operator* 0x2b12e9's identity-hint copy (the byte reaches a skin's +0x24
  through setRelativeTransformation(m, true) on its chain and an unparented root updated on flag 0x80 alone).

## OG-397: CColladaMeshSceneNode::render

From the ARM disassembly (`og397_collada_mesh_render.py`, port/build/reviews/OG-397, runs the original
CColladaMeshSceneNode::render 0x2a2f5d under unicorn with strstr, CMaterial::get and the driver / mesh / buffer vtables
recorded; `tests/retail_actor_scene_draw.cpp` `colladaMeshRenderOracle` replays its 11 rows):

* **The function.** +0x14c's database (+8) path (+0x10) is strstr'd against car_light, light_park, light_street,
  stage_light, sign in that order (0x2a2f6e..0x2a2fda; the mesh is read before any NULL test, and a NULL database makes
  strstr(NULL) fault); a match returns. SceneManager (+0x118) vt+0x1c getVideoDriver: NULL returns (0x2a2ff8; the
  +0x14c test at 0x2a2ff2 is unreachable with NULL). setTransform(ETS_WORLD 1, this + 0x24) (vt+0x3c, 0x2a3004);
  mesh vt+4 getMeshBuffer(data - 1) (CColladaMesh 0x2a0e81 indexes its array unchecked): NULL returns. The material:
  +0x154 ReadOnlyMaterials set: the buffer's getMaterial (vt+0x10); else CMaterial::get(+0x160[data - 1]) (GOT
  +0x1170 = 0x2a2625). setMaterial (vt+0x44), drawMeshBuffer(buffer) (vt+0xe4).
* **One owner.** `retailColladaMeshRender` (retail_actor_scene_draw.h) over a `RetailColladaMeshRender`. Its users:
  the session's city mesh nodes (`CityMeshRenderNode::render`, world_host_boundary.cpp), the session's actor mesh
  nodes (`retailActorSceneNodeRender` through the boundary's `ActorMeshDriver`, the actor render nodes' Renderer) and
  the switch-off `retailActorSceneDrawList` (SwitchOffDraw as a `RetailActorMeshDriver`: drawMeshBuffer builds the
  ordinary node's CityVertex stream under the setTransform / setMaterial before it). The 'emty' returns that OG-399
  kept in SwitchOffDraw::render and RetailActorSceneRenderNode::render are retired into the owner's filter.
* **Records.** The session's draws are `RetailVideoDriverMeshDraw` rows on the application driver (`meshDraws`,
  `takeMeshDraws()`): source (city / actor), the node, the mesh and buffer drawMeshBuffer draws, the world matrix
  (also written to `transforms`) and the SMaterial image (city: the CMaterial's `RetailBatchMaterial`; actor: the
  node's `RetailActorMaterial`). CCommonGLDriver::drawMeshBuffer itself is not run. tests/world_session.cpp consumes
  them (every buffer of each of the 801 lent billboard mesh nodes, 1108 draws: world = the node's +0x24, material =
  its +0x160[i]; and the walk's 2 ordinary actor entries: world, CMaterial, mesh buffer);
  on the switch-on path the switch-on 3D frame (OG-286b, below) draws the city ones and stops on an actor one. The records borrow the
  session's nodes, meshes and materials, so a taker takes them within the frame that drew them, and
  ~RetailWorldSessionBoundary drops untaken ones (OG-397 review: the driver is the application's and outlives the
  session). The vulkan.cpp check is reached only with an application world session (`--retail-session` /
  OPENGANGSTAR_RETAIL_SESSION=1); the default launcher Play path, the opening smoke and `--smoke-test` run the
  switch-off CityRender and never reach it.
* **Not modelled:** ReadOnlyMaterials (+0x154: the ctor's 0; no game code calls setReadOnlyMaterials 0x2a2699) and a
  buffer index past the mesh's array **throw**; a mesh-less node **throws** (the original faults).

## OG-396: the city lights' SLight rows

From the ARM disassembly (`og396_light_ctor.py`, port/build/reviews/OG-396, runs the original ctor under unicorn;
`tests/retail_scene_manager.cpp` replays its 26 rows, 2 of them santa_monica.bdae's, plus 5 synthetic checks):

* **The row.** SCollada+44/+48 holds 24-byte irr::collada::SLight rows: +0 uid (util::find<SLight> 0x296845 strcmp),
  +4 name (not read by the ctor), +8 signed kind, +0xc..+0xf colour bytes, +0x10 float intensity, +0x14 a pointer to
  float parameters. `CityLight` (city_assets.h) keeps each field (`CityScene::lights`, `findLight`); it replaces
  `CityScene::lightUids`. Every lookup (city graph, height scene, actor scene) goes through `findLight`.
* **collada::CLightSceneNode ctor 0x2a00f1** (`retailColladaLightData`): a local SLight (ctor 0x258ef1), s = intensity /
  255; Specular = colour bytes * s; kind 1: Type 0, Diffuse, Attenuation = parameters 0..2; kind 2: Type 1, Diffuse,
  Attenuation, OuterCone = parameter 3, Falloff = parameter 4; kind 3: Type 2, Diffuse; kind 0: Type 3, Ambient,
  Diffuse = Specular = 0; other kinds: the SLight ctor's Type and Diffuse. Then setLightData 0x258e80 (operator=
  0x258df5) and doLightRecalc. `retailColladaLightSceneNode` adds the base irr::scene::CLightSceneNode ctor 0x25936c
  (BBox +-1, Radius 1.0, its own doLightRecalc with Type 0: BBox +-0.5, EAC_BOX), which a Type 3 light keeps.
* **irr::video::SLight** (`RetailVideoLight`, 0xb0 bytes): Ambient +0, Diffuse +0x10, Specular +0x20, Attenuation
  +0x30, Radius +0x3c (100), OuterCone +0x40 (45), InnerCone +0x44 (0), Falloff +0x48 (2), the CMatrix4 +0x4c and its
  byte +0x8c, Position +0x90, Direction +0x9c (0, 0, 1), Type +0xa8, CastShadows +0xac. The native struct is not the
  binary's layout; only the asset row is decoded from bytes. `RetailLightSceneNodeState::lightData` is the node's one
  light record (the former type / radius / position / direction / +0x194 fields are its members).
* **Owner.** `RetailCityScene::lightState(i)` (built when load step 4 lists the lights; the ctor depends only on the
  row), read and written by the session boundary's `cityLightOnRegisterSceneNode`.
* **No second light model.** The switch-off renderer (city_view / vulkan.cpp, shaders/city.frag) has no dynamic light:
  CommonGL disables GL_LIGHTING (BATCH_GRID.md), and nothing on either path calls CLightSceneNode::render 0x2596e1
  (addDynamicLight): drawAll never renders +0x174. So nothing else reads a light record.
* **The compile drawAll's light registrations (OG-396 review gap, modelled since OG-400).** compileBatch's drawAll
  0x2d87a9 calls this->OnRegisterSceneNode (vt+0x188, 0x2d8858) whatever +0x3ea, and CCustomSceneManager::
  OnRegisterSceneNode 0x2d7a59 walks the collectAllNodes snapshot (+0x3ac), which lists both step-4 lights (root
  children since 0x2dfd50). Each runs CLightSceneNode::OnRegisterSceneNode 0x259335: doLightRecalc, then pass 1 (no
  compile grab: 0x2d7b99 sends any pass but 3 / 4 / 6 to CSceneManager::registerNodeForRendering 0x2196fd, 0x2d7bb8..
  0x2d7bcc), so +0x174 holds 2 entries (and Stats[0] 2 calls) before the first session drawAll.
  * **+0x230 at the compile is (0, 0, 0).** drawAll stores the literal 0 (0x2d8b14) into +0x230 / +0x234 / +0x238
    (0x2d881c..0x2d8820), and overwrites it with the camera's getAbsolutePosition (vt+0xb8, 0x2d883e) only when +0x22c
    (the active camera) is set (0x2d882a). At load step 4 it is NULL: the only camera that becomes active is the
    CameraManager's (CSceneManager::addCameraSceneNode 0x218a45 calls setActiveCamera vt+0xb0 unconditionally at
    0x218a9a), CameraManager::getInstance 0x332539 is the manager's only constructor caller, and its first caller on a
    load is step 5's 0x2dfee6. The other getInstance callers (GS3DStuff::load 0x2dfb7e is step 13; PlayerTest, Script,
    Mission, the GS* menus, MiniMap, CControlManager, Item, Checkpoint, CustomBillboardSceneNode::OnAnimate 0x2f8030)
    run only in game or after step 5 (a visible billboard's OnAnimate: every city billboard is hidden until
    BuildRootNodes, and no root walk runs between step 4's BuildRootNodes and compileBatch). The collada camera node
    ctor 0x291964 never calls setActiveCamera.
  * **Native.** `RetailWorldSessionBoundary::compileDrawAllRegisterLights` (world_session.cpp `buildCity`, after
    `buildCityRoot` and the RetailBatchGrid compile, before `detachCompiled`): +0x230 = (0, 0, 0) (a logic_error if an
    active camera exists), then the snapshot in order, each cityLight entry through `cityLightOnRegisterSceneNode`
    (the one light path: retailLightOnRegisterSceneNode / retailDoLightRecalc / pass 1). The city part entries and
    billboard roots are RetailBatchGrid's compile (BATCH_GRID.md); any other entry throws. The boundary no longer makes
    its camera active at construction: `addCameraNode` (load step 5) does, as 0x218a9a.
  * **Test.** tests/world_session.cpp `og400CompileLights` checks the manager right after load step 4: no active
    camera, +0x230 (0, 0, 0), exactly 2 entries and 2 Stats[0] calls, each entry light i's node, data NULL and the
    SDistanceNodeEntry 0x2173d1 distance against (0, 0, 0) bit for bit; the run first leaves a stale +0x230
    (1, 2, 3) before step 4, which the prologue's literal 0 must overwrite. The world_host_player / npc /
    side_mission_session rigs now tick the device's virtual timer before each Application::Update (appRun's
    os::Timer::tick 0x1e0a00, OG-358) and run Application::_Draw's CCustomSceneManager::update(-123456.0f, false) on
    each drawn load frame (as tests/world_session.cpp and ApplicationWorld), whose root walks store the lights' +0x24
    that the compile reads; each rig checks the stored time (+0x380) is the ticked one's (> 0).
  * The light words are unchanged by the extra recalculation: every doLightRecalc rebuilds Direction, BBox, culling
    and the +0x194 copy from the same inputs. Still not modelled: the compile drawAll's driver calls
    (setDepthRange / setOption / the "drawn" attribute) on the session's driver state, and Stats for the compile's mesh
    registrations (RetailBatchGrid). Not traced: a second load in one process. CameraManager::clean 0x332011 deletes
    the manager and its cameras but not its scene node (~CameraManager 0x331d74 only resets the vtable), so whether
    +0x22c still names the previous world's camera at that load's step 4 depends on GS3DStuff::unload's scene clear,
    which was not followed; the native boundary (and its +0x22c) is per session.
* **The light's +0x24 definitelyIdentity byte** is not modelled for a city node (RetailCityScene::NodeState), so the
  session's doLightRecalc copies it as `std::nullopt` (`RetailVideoLight::transformIdentity`): explicitly unknown, never
  read natively (only tests read it).

## OG-391: sun glow, lights, sky box render

From the ARM disassembly (`og391_scene_nodes.py`, port/build/reviews/OG-391, runs the original functions under
unicorn; `tests/retail_scene_manager.cpp` replays its 48 rows: 13 box, 8 render, 17 light, 10 SDistanceNodeEntry):

* **Sun glow** (irr::scene::CBillboardSceneNode, vtable 0x486fd0). The renderable entry is the node + 4 (its ISceneNode),
  whose vt+0x10 thunk 0x2521dc calls OnRegisterSceneNode 0x2521f1: +0x130 (IsVisible) clear returns; otherwise
  registerNodeForRendering(this + 4, this + 0x16c SMaterial, 1, ESNRP_AUTOMATIC). The ISceneNode ctor gives EAC_BOX
  (+0x120 1), camera offset 0.0 (+0x140) and layer 0 (+0x144); step 8 sets layer -1 and type 13. isCulled reads
  ISceneNode::getTransformedBoundingBox 0x272b05 (transformBoxEx of the setSize box by +0x24, cached while +0x128 &
  0x200 is clear). render 0x252759: no driver (vt+0x1c) or camera (vt+0xac) returns; the quad is OG-139's
  (`RetailIrrBillboard::render`); a non-NULL data then calls setTransform(ETS_WORLD, irr::core::IdentityMatrix
  0x4b60d8), setMaterial(+0x16c), drawVertexPrimitiveList(+0x1c8, +0x258, 0, 4, 2, EVT_STANDARD, EPT_TRIANGLES,
  EIT_16BIT, NULL).
* **Lights** (collada::CLightSceneNode, vtable 0x49c0b0, address point 0x49c0cc). OnRegisterSceneNode 0x259335:
  doLightRecalc 0x259150, then registerNodeForRendering(this, NULL, NULL, ESNRP_LIGHT) when visible. doLightRecalc
  copies the absolute matrix and its identity byte to +0x194 (0x41 bytes); Type 1 / 2 set Direction to the rotated,
  normalized (0, 0, 1); Type 0 / 1 set BBox to +-(Radius^2 * 0.5) (the minimum by adding the sign bit), EAC_BOX and
  Position to the absolute translation; Type 2 zeroes BBox and sets EAC_OFF; other Types copy only. Owners:
  `RetailLightSceneNodeState`, `retailDoLightRecalc`, `retailLightOnRegisterSceneNode`; pass 1 above.
* **Sky box render** 0x2f9591 (`SkyBoxRenderNode::render`): `RetailSkyBox::render`, then setTransform(ETS_WORLD,
  world) twice (0x2f9608, 0x2f9680), setMaterial(+0x890), drawVertexPrimitiveList(46 vertices, 28 triangles) and the
  driver's flush (vt+0x1d8: `dynamicBatch.flush()`).
* The draws are recorded as driver calls (`RetailVideoDriverVertexDraw`, `takeVertexDraws()`), as the batch grid's and
  the bullet traces' are: CCommonGLDriver::drawVertexPrimitiveList 0x2c90f5's own branch (the 0x2c9144 CBatchBuffer
  append while option 0x80 is set and the count is under +0x4e0, which setMaterial's setCurrentMaterial 0x2c7ff0
  rewrites) is not run. The switch-on 3D frame draws them (OG-286b, below).

## OG-515: the sorted drawAll over actor entries

CCustomSceneManager::drawAll 0x2d87a9's sorts compare an actor entry's CMaterial SMaterial through its word image
(`RetailSceneDrawAllHost::actorMaterialWords`, asked once per sort for every actor entry; the session's is
`RetailWorldSessionBoundary::actorMaterialWords` over `retailActorMaterialWords`), and SDefaultNodeEntry::operator<
0x29f205's tie reads the actor node's getRenderVertexCount 0x2a26cd (`RetailActorSceneRenderNode::renderVertexCount`).
The retail session's gate reads sWindowWidth 854, so both lists sort every frame. `RetailSceneManager::sortObserver`
(diagnostic only) records each sort for the og515 drawAll sort oracle. Details, evidence and pins: HUD.md "OG-515".

## OG-651: the tire trails' nodes

A visible Trail registers and draws in the retail session.

* **The node.** Trail::CreateMeshSceneNode 0x348cfd (`retailTrailCreateMeshSceneNode`) makes one CMeshSceneNode per Trail
  at load step 12: one mesh buffer of 2N S3DVertex vertices, one SMaterial of type 25 with texture `./trail.tga`, EAC_OFF,
  hidden. Its setMaterialFlag calls turn the SMaterial ctor's flags 0x387 into 0x285.
* **Registration** (`trailOnRegisterSceneNode`, both walks). CMeshSceneNode::OnRegisterSceneNode 0x259c31 returns while
  the node is hidden. It counts the Materials by getMaterialRenderer(type)->isTransparent() and registers
  (this, NULL, NULL, 4) for a solid one and (this, NULL, NULL, 6) for a transparent one. Type 25 is transparent, so a trail
  has one ESNRP_TRANSPARENT entry. It calls no isCulled, and the registration's own call never culls EAC_OFF.
* **Order.** The entry's distance is the camera's to the node's +0x24 translation, which is always the root's origin: the
  vertices are world space and nothing moves the node. Layer 0, camera offset 0. STransparentNodeEntry::operator<
  0x29f005 puts the higher layer first, so the cars' shadow meshes (layer 1) draw before the trails, and the trails before
  the nearer layer-0 transparent actor entries. All of them draw after every solid entry.
* **Render** (`TrailRenderNode::render`, `retailTrailVertexDraw`). CMeshSceneNode::render 0x25a551: setTransform(ETS_WORLD,
  +0x24), then the buffer when its material's transparency matches the pass (setMaterial, drawMeshBuffer), then the same
  setTransform again (0x25a71c). The record (`RetailVideoDriverVertexDraw`, Source::trail) holds all 2N vertices and the
  used indices. drawMeshBuffer reaches drawVertexPrimitiveList, so the draw batches as the sun glow's does.
* **Render state.** setBasicRenderStates 0x2c6661 for flags 0x285: depth test LEQUAL, depth mask off, GL_BACK faces culled
  (0x200 set, 0x400 clear), no fog, no lighting. It issues no glPolygonOffset: a mark lies at the wheel contact
  height, which the vehicle clamps to the ground, so it is nearly coplanar with the road. Every triangle is
  counterclockwise seen from above, so culling hides a mark only from below.
* **Lifetime.** GS3DStuff::updateVisibility lists a trail through its vehicle (+796..+808). After FreeTrail 0x349051
  (~Vehicle, or the Player's stopDriving 0x309189) the Trail keeps fading in the manager, but no list names it, so it
  disappears from the screen at once. That is the original's behaviour.
* Tests: `trailNodes` (world_host_boundary.cpp) and the braking cars in `retailStealOccupiedCar` (world_session.cpp).
