# Billboard scene nodes (OG-139)

`retail_billboard.h/.cpp` is a renderer-independent port of the billboard scene
nodes that retail data instantiates. Nothing in it draws. Each operation returns
the values the original stores on the node or passes to the video driver.
Since OG-144, `CityStaticBatches` (world_static_batches) uses `RetailCustomBillboard` to draw the
city billboards (see "Production use").

Original reference: `libsanangeles.so` (the OG-118 and MATERIAL_STATE ELF).

## Classes the retail game instantiates

| Class | Created by | Retail instances |
| --- | --- | --- |
| `CustomBillboardSceneNode` (game class derived from `irr::collada::CRootSceneNode`) | `CGameFactory::createNode` 0x2dbf59 for an SNode whose `billboard` user property `atoi`s to 1; `CGameBillboardFactory::createScene` 0x2fc25d as a scene root; `CCarFactory::createNode` 0x30a6a1 | 801 city library roots; Lock (`sfx_lock.bdae`); Item glow pools (`badge_glow.bdae`, `collectible_glow.bdae`) |
| `irr::scene::CBillboardSceneNode` | `CSceneManager::addBillboardSceneNode` 0x21895d | GS3DStuff loading step 8 sun glow (`add-glow.tga`, 2048x2048); the `CustomSkyBoxSceneNode` sun (`add-sun.tga`, 1024x1024) |
| `irr::collada::CBillboardSceneNode` | `CColladaFactory::createBillboard` 0x29d0fd, which `constructNode` 0x29692d calls when SNode+76 is non-zero | none |

The native inventory in `retail_billboard_assets` decodes all 359 retail
`.bdae` files (6,295 SNodes):

- **SNode+76:** zero in every SNode, so the collada billboard class is never
  built. It is not ported.
- **`billboard=1`:** 592 SNodes carry the property. Of these, 581 are in the five
  district scenes (`beverly_hills` 145, `downtown` 148, `harbor` 24,
  `hollywood` 161, `suburbs` 103). They are DefaultFactory `collada::CSceneNode`
  xref containers, which AddXRef replaces. The other 11 are in 10 CGameFactory
  libraries: light_parking_00, light_street_01_00, plant_arrangement_02 (2),
  plant_bushbox_00, plant_palmtree02_00, plant_palmtree_00, plant_pepper_00,
  plant_tallbush_00, plant_tree_00 and telephone_pole.
- **City roots:** placing those libraries yields the 801 billboard roots of the
  visibility pass. All 801 are `CustomBillboardSceneNode`.
- **CarFactory:** none of the 21 CarFactory vehicle models has a node
  property containing any spelling of `billboard`. The CarFactory path
  therefore stays rejected, as `ACTOR_DEFORMATION.md` describes. When it does
  run, it builds the same `CustomBillboardSceneNode` this file ports.

OG-231: `RetailActorScene(resource, RetailActorNodeFactory::gameFactory or carFactory)` builds
the CustomBillboardSceneNode in a constructed scene. The 11 SNodes become `daer` nodes holding a
`RetailCustomBillboard`. They are hidden by the ctor's setParent(NULL), and the node's
setVisible is the billboard's. OnAnimate reads the camera through
`RetailActorScene::setBillboardCamera`. ACTOR_SCENE.md documents the binding.
CCarFactory::createNode 0x30a6a1 has the same getProperty/atoi/CustomBillboardSceneNode
sequence as CGameFactory's.

## CustomBillboardSceneNode

These vtable entries were read from `_ZTV24CustomBillboardSceneNode` 0x4aa228.
getBoundingBox is `CEmptySceneNode::getBoundingBox` 0x2587c5. It returns the box
that the `CEmptySceneNode` constructor 0x2587cd writes at ISceneNode+0x148:
(-1,-1,-1)..(1,1,1). getTransformedBoundingBox is `ISceneNode` 0x272b05. When
flag 0x200 is set, it transforms that box with transformBoxEx 0x243cad and the
absolute matrix, caches the result and clears the flag. `collada::CSceneNode`
(`_ZTVN3irr7collada10CSceneNodeE`) uses the same two functions. The OG-118
"assumed -1..1 container cube" was therefore the original box.

The node's TRS does not come from its constructor, because `CRootSceneNode(db)`
is an identity root. It comes from `constructNode`, which calls
setPosition/setRotation/setScale (vslots 0xb4/0xac/0xa4) with the SNode values
after createNode. `render` 0x2f7a21 is empty. OnRegisterSceneNode is the
`CRootSceneNode` one; the meshes below the billboard draw.

`RetailCustomBillboard` keeps the game state (+0x1f8 parent, +0x1fc active,
+0x1fd loops, +0x200 time, +0x204 length, +0x208 last time, +0x20c parent Z
offset) and visibility:

- **Constructor:** the fields are zero, then `setParent(NULL)` hides the node.
- **`setParent`:** for a new non-NULL parent, it stores the parent, arms the
  animation and shows the node. The same parent is a no-op. NULL clears the
  parent and hides the node.
- **`setLength`:** a first-animator timeline controller gets
  `setLoop(loops)` and supplies its clip length (`clipLength`, the caller
  performs setLoop). Otherwise the given length is stored.
- **`onAnimate`:** returns the `setRotation` quaternion, the optional
  `setPosition` value and the time to pass to `CRootSceneNode::OnAnimate`
  0x29c541. The host performs that call (animators, absolute update, children).
  When the node is invisible, only the last time is stored. When it is visible,
  `retailCustomBillboardRotation` runs. It normalizes the horizontal camera
  direction (target - camera, Z = +0), takes `right = forward x (0,0,1)` and
  `up = right x forward`, each normalized with 0x20a2d1, and keeps the literal
  sign-bit negations and operand order. It converts the rows (right, forward,
  up) with `quaternion::operator=(matrix4)` 0x1c8db1
  (`retailActorQuaternionFromMatrix`). With a parent, the position becomes the
  parent's getPosition with `Z + float(offset)`. An active animation animates at
  the stored time, then advances by `time - last` (32-bit wrap). Past the length
  it resets to 0 and, unless looping, deactivates. An inactive animation passes
  0. Without a parent, the call time is passed.
- **Material helpers:** `retailCustomBillboardSetChildrenMaterialType/Flag`
  change every material of the node and then of its children. These are Lock's
  type 14 and flags 128/256/512/2 off. `retailCustomBillboardSetColor` sets
  material0's current color with `RetailMaterialState::setColor(color, 0)` on the
  first ordinary or skinned mesh node of each branch, and recurses through any
  other node.

The rotation depends only on the camera. Every visible city billboard faces the
camera with the same quaternion. The world matrix of a billboard is still
`parentAbsolute x relative(T, q, S)` with its own TRS.

## irr::scene::CBillboardSceneNode

`RetailIrrBillboard` ports the Gameloft build of the Irrlicht node:

- **Constructor 0x25250d:** default SMaterial (0x20e7ed defaults), zeroed
  vertices, texture coordinates (1,1) (1,0) (0,0) (0,1), colors
  bottom/top/top/bottom, indices 0,1,2,0,2,3, then setSize.
- **setSize 0x252291:** a zero width or height becomes 1. The box is the cube
  with half-extent `(width + height) / 6`, computed from the supplied values.
- **Color and material:** setColor sets all four vertex colors, or (top,
  bottom) sets 1/2 = top and 0/3 = bottom. getColor returns (v1, v0). There is
  one material, mutated through `RetailBillboardMaterial`: setType dirties mask1,
  setTexture dirties mask2 (layers 0..3), and setFlag is `RetailMaterialState`.
- **OnRegisterSceneNode 0x2521f1:** a visible node calls
  `registerNodeForRendering(node, &material, 1, 3)`, then the base
  registration runs.
- **render 0x252759:** if the scene manager has a camera and a driver,
  `view = normalize(target - camera)`, `horizontal = view x up`. A zero length,
  checked with a double sqrt, falls back to (up.Y, up.X, up.Z). The horizontal
  axis is normalized and scaled by 0.5 x width, and
  `vertical = view x horizontal` is normalized and scaled by 0.5 x height. The
  normals are `view x -1`, and the corners are p+h+v, p+h-v, p-h-v and p-h+v. A
  Gameloft addition then rotates every corner about p with the node's relative
  rotation (quaternion x vector 0x251d99). Only when the render argument is
  non-NULL is the quad drawn: setTransform(world, IdentityMatrix),
  setMaterial, then drawVertexPrimitiveList(vertices, indices, 0, 4, 2,
  EVT_STANDARD, triangles, 16-bit). The sky box calls `render(0)`, which only
  updates the vertices.

The two retail configurations are in the test as `sunGlowOps` and `skySunOps`.

## Visibility change

`retailVisibilityCityWorld` now takes `retailEmptySceneNodeBox` for billboard
and container roots. It reports every billboard root, with its class and
absolute matrix, in `RetailVisibilityWorld::billboardRoots`. The old
`assumptions.billboardNodeBounds` counter is always 0. The values are
unchanged: the OG-118 root list, the octree (2,193 nodes) and all 37 camera
digests are identical (see VISIBILITY.md).

## Original-execution comparison

The oracle is `port/build/reviews/OG-139/og139_oracle.py`. It reuses the OG-118
Unicorn harness: IEEE soft-float/libm/allocator PLT endpoints. It replays
`retail_billboard_test --assets <dir> --dump native.json` through the original
functions. The real code that runs includes the constructors, the
ISceneNode/SMaterial setters, `transformBoxEx`, `normalize`,
`quaternion::operator=(matrix4)` and quaternion x vector.

The endpoints are:

- CameraManager and the camera's position/target/up getters;
- the scene manager's driver and camera getters;
- the logged driver calls;
- the logged `CRootSceneNode::OnAnimate`;
- parent getPosition;
- fake texture objects;
- the fake material-tree nodes' getType/getMaterial/getMaterialCount, backed by
  SMaterials from the original constructor.

| Corpus | Words | Content | Result |
| --- | --- | --- | --- |
| cityBounds | 17,622 | 801 retail roots: absolute matrix and getTransformedBoundingBox | equal |
| cameraOrientation | 148 | OnAnimate quaternion for the 37 OG-118 cameras (vertical and rolled included) | equal |
| custom | 1,794 | 96 OnAnimate calls and 11 visibility/setParent/setLength/offset/activate operations: hidden, parentless, straight-down (zero forward), parent follow with Z offsets 100 and -40, active/inactive clock, timeline clip length, backward time | equal |
| lock | 48 | Lock type/flag sequence and setColor (equal, repeated, mesh-stop) over a 4-material tree | equal |
| irr | 6,240 | 96 constructor/setter/render cases: both retail configurations, random sizes (zero included), colors, flags, types, textures, cameras, up vectors, the parallel-up fallback, zero view, rotations, draw on/off | equal |
| cameraIrr | 4,810 | sun glow and sky-box sun from the 37 cameras | equal |
| OnRegisterSceneNode | - | visible and invisible registration arguments | equal |

A negative control injected 5 single-bit changes (bounds, orientation, vertex,
custom state, material) and the oracle reported exactly those 5. The digests are
compiled into `tests/retail_billboard_fixtures.inc`:
`retail_billboard` checks the three synthetic corpora, and
`retail_billboard_assets` checks all six plus the inventory counts.

## Limits

- The animator/timeline side of `CRootSceneNode::OnAnimate` and the absolute
  updates are host responsibilities. This port returns the time and TRS values
  only. The retail city billboards have no animations (the visibility builder
  rejects animated scenes).
- The test does not use the real sun direction (the sky-box sun node position).
  The camera corpus uses a fixed direction; the arithmetic is the same.
- Lock and Item behavior beyond the billboard node (target selection,
  blinking, pool grabbing) belongs to their owners.
- `irr::collada::CBillboardSceneNode` (including `updateAbsolutePosition`
  0x290d49) is not ported because no retail SNode selects it.

## Production use (OG-144)

The original never compiles a billboard subtree into the static batch: every root is
hidden at load step 4, and ISceneNode+0x12c is hierarchical (BATCH_GRID.md, executed by
the OG-144 oracle). The edge-on palms of OG-138 came from compiling the mesh children at
their load-time matrices.

OG-378: one owner per billboard. The OnAnimate state (RetailCustomBillboard, the root's
relative and stored absolute matrices, the subtree's stored matrices) lives in
`RetailCityScene` only: the session's (`RetailWorldSession::cityScene()`, walked by the
scene manager root walk, OG-373) or, on the switch-off CityRender, which has no session, the
one `CityStaticBatches` builds for its own step-3 / step-4 city (`cityScene()`).

Each frame, `CityStaticBatches::update` (switch-off path) does the following:

1. It runs the visibility pass (GS3DStuff::update's updateVisibility).
2. It runs the root walk's billboard roots in BuildRootNodes order:
   `RetailCityScene::animateBillboardRoot` (CustomBillboardSceneNode::OnAnimate 0x2f800d, then
   CRootSceneNode::OnAnimate 0x29c541 over the subtree). IsVisible below the root is the
   visibility pass's, option 1 and the dirty / 0x40 flags are the scene model's, and the parent
   is the scene manager root: identity, 0x40 clear (the load's first walk cleared it), identity
   byte clear. A visible billboard reads the camera's stored +0x24 translation, which the
   camera's own OnAnimate stores after the billboard roots (the previous walk's position;
   (0,0,0) from addCameraSceneNode before the first walk), and its live target.
3. It stores the camera's +0x24 translation (the camera's OnAnimate).
4. `draw`: every billboard mesh node in that frame's renderable list is then drawn after the batch
   grid node, unless its transformed SMesh box fails SViewFrustum::intersects:
   - Mesh nodes of `emty` type (database-path filter) are skipped, because render() draws
     nothing for them.
   - Opaque buffers draw in order.
   - Transparent buffers join the transparent list.

Not modelled:

- `CRootSceneNode::OnRegisterSceneNode` 0x29c495 (the override vtable 0x4aa228 keeps
  for CustomBillboardSceneNode) tests the root against its cached box (+0x1e0) and calls OnAnimate(+0x1dc) only when
  +0x1d8 is 0. The billboard ctor's CRootSceneNode ctor stores +0x1d8 = 1 (0x2f7af2) and
  nothing else writes it, so a billboard root registers through ISceneNode::OnRegisterSceneNode
  directly and +0x1dc has no reader (OG-378 review). The root's register itself is not composed.
- On the switch-off path the walk time is the `batchTick` stand-in (SCENE_MANAGER.md), and
  the city node / light walks are not composed there (nothing on that path reads them). The
  city billboards have no parent and no armed animation, so the time only lands in +0x208 /
  +0x1dc.
- Any billboard animation clip. The retail city billboards have none.

Opening smoke test, frame 10 (the four palms of the opening shot), before and after:
`port/build/reviews/OG-144/compare_frame_10.png`.

