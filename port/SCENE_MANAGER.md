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

Types 1, 2 and 8 test the node's transformed box against the camera and **throw** (no native node
or camera bounds here).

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

The production camera's `CCameraSceneNode::OnRegisterSceneNode` 0x256fbd **throws**: the projection and
view recalculation, its pass-0 registration and its render (the driver's PROJECTION / VIEW
`setTransform`) have no native driver-transform owner.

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
OnRegisterSceneNode, addVisibleCell / addVisibleSegments, CBatchMeshBase bounding boxes). No switch-on path reaches
them yet (Application::_Draw's drawAll throws on the application path); a composed drawAll must pass
`RetailVirtualTimer::tickCount()` to `RetailBatchGrid::frame`. The switch-off CityRender's millisecond
`batchTick` stand-in stays until OG-290 retires the switch. No native caller uses setTime, setSpeed, stopTimer or startTimer (the CTimer
virtuals that reach them have no ported caller); they are ported for the timer's state and the oracle.

### The root walk

`RetailWorldSessionBoundary::updateScene(time, dontAnimate, timer)` runs update on the session's manager. Its root
OnAnimate is `RetailActorGraph::animateRoot`: RetailActorGraph's root node is the manager's root, and its
`onAnimate` is ISceneNode::OnAnimate 0x273335 (visibility, option 1, animators, `updateAbsolutePosition(false)`,
children in order, then flags &= ~0x40; SCENE_GRAPH.md). Graph mutation during the walk is refused.

The graph's children are the root children it owns (scene-pool actors, the Player, weapons, explosions, impacts).
Three other kinds of root child are held elsewhere:
* `GS3DStuff::loadCityPart` 0x2df1f5's city node: at the first part, `addEmptySceneNode(NULL, -1)` (0x2df2c8), then
  `city->addChild(part scene)` (0x2df2a0) for each part; load step 4 adds the lights. The session decodes the city
  into `RetailVisibilityWorld`; there are no live city scene nodes.
* The CameraManager camera. `CSceneManager::addCameraSceneNode` 0x218a45 replaces a NULL parent by the root
  (0x218aa8), so it is a root child from `CameraManager::getInstance` 0x332539's first call (GS3DStuff::load step
  5, 0x2dfee6). `RetailCameraManager`'s node has no ISceneNode side.
* The boundary's root children (`rootChildren()`: sky box, sun glow billboard, trail meshes, BulletTraceManager).

Nothing records their order among the graph's children. The walk therefore throws a `std::logic_error` naming
ISceneNode::OnAnimate 0x273335 and `GS3DStuff::loadCityPart 0x2df1f5` once the city exists (GS3DStuff::city is
built at the first loadCityVisual). It throws naming the boundary's first root child if one exists without the city.
The city comes first in the load (steps 3, then 5 and 7 on), so until step 3 every root child is a graph child and
the walk is complete.

Evidence: `og358_scene_update.py` (port/build/reviews/OG-358) runs the original 0x2d7179 and the os::Timer functions
listed above unmodified under unicorn, over the real statics. gettimeofday and the root's vt+0x14 are captured.
`tests/retail_scene_manager.cpp` replays its 42 rows: the sentinel and additive paths, dontAnimate, a negative and a
NaN time, the 2^24 + 1 ui2f rounding, saturation, speeds 2.5 and -3, nested stop / start, the counter-1 stop,
LastVirtualTime and real-clock wraps. `tests/world_session.cpp` drives the production `updateScene` over the
retail load: 3 complete updates (steps 0 to 2), then the strict city stop at step 3.

## Switch-on path: what is drawn

On `--retail-session`, `drawState` composes Application::_Draw's update (OG-358, above) before the drawAll test and
the StateMachine draw (OG-284b). drawAll (when Application +0x68 is set) still throws. Blockers:
* The switch-on smoke stops at `_Draw` update 1 at ScriptManager::draw 0x33fe71 (STATE_MACHINE.md). Behind it,
  the update's root walk stops from load step 3 on (above).
* CCustomSceneManager::OnRegisterSceneNode's collectAllNodes list needs the same single root-child list.
* The camera's OnRegisterSceneNode 0x256fbd (above).
* The switch-on path has no 3D Vulkan frame or pipelines (OG-286 / OG-290). `takeBulletTraceDraws()` has
  no consumer there.

Application +0x68 (the "draw the scene" flag) has one native owner, `RetailApplication::drawAllFlag`. The GS* menus
write it through `RetailApplicationGSMenus::setDrawAll`. The world load's step 13 `Application::SetDrawAll(true)`
writes it through `RetailSessionHost::setDrawAll`, over `RetailWorldSessionOwners::applicationDrawAll`
(`RetailApplication::drawAllWord()`). A session host built without an application throws on that row.

With the switch off (the default), CityRender is unchanged: `flushTransparent` keeps its gate and sort,
now through the shared helpers.
