# GS3DStuff visibility, renderable collection and world streaming (OG-118)

`retail_visibility.h/.cpp` is a renderer-independent port of the original
visibility pass that GS3DStuff runs every frame, of the OctTreeAABB it queries,
and of the camera view-area code that produces its query box. It returns the
original ordered renderable list and the original streaming decisions for a
camera. `tests/retail_visibility.cpp` checks it against original ARM execution.

## What the original actually streams

The original loads the whole city at once. No district, sector or portal
system loads or unloads geometry at run time:

- `GS3DStuff::load` step 3 builds every `cityparts.array` part with
  `loadCityPart` (`0x2df1f5`) and loads every part's spawn points. It reads only
  `WorldDescriptor::scenePath` (+8) and `objectsPath` (+4). The third descriptor
  string, `unknown12`, is the `_low.bdae` scene. No consumer of
  `WorldDescriptor` reads it. `CCustomSceneManager::setLowResCity` (`0x2d6d95`)
  is a single `bx lr`.
- Step 4 moves lights to the scene root and builds `OctTreeAABB(city, 20)`. It
  then runs `SetVisibility(city, true)`, `setBatchRoot(city)`, `collectAllNodes`,
  `compileBatch` and `toggleCullBatch`. Static city meshes are drawn through the
  compiled `CBatchGridSceneNode` (16x16 grid; segment frustum intersectors,
  `0x2d94c5` onward). They are not drawn through the octree.
- Step 5 sets the camera far value to **9000** (CameraManager is created with
  near 50, far 8000 and FOV 50 degrees). It also loads the game objects.
- Each frame, `updateVisibility` (`0x2dd7e1`) queries the octree with the
  camera frustum's axis-aligned bounding box. The result drives three run-time
  streaming effects:
  1. Box2D static bodies are created for CollisionBodyDefs that become visible
     and destroyed for those that leave. These are the AddXRef Plane/Jump
     proxies.
  2. `SpawnPoint::Update(elapsed)` is called for every spawn point the query
     returns.
  3. Billboard scene nodes are shown or hidden and added to the renderable list.
- `GS3DStuff::checkForDespawn` (`0x2dd0c1`) and `GameObjectManager` handle
  object despawn distances separately. They are not part of this pass.

### LOD

`parseSceneNodeForLOD` (`0x2dc591`) builds a `LODSceneNode` for each external
reference (xref) with `lod`/`lodmax` properties. `AddXRef` (`0x2deebd`) then
repositions every level to the xref container's translation and rotation, and
moves `levels[0]` into the city. Finally it calls `lod->drop()`. Nothing else
holds a reference to the LOD node, so it is destroyed together with its other
levels. The original therefore draws only level 0 of every xref LOD group, at
every distance, and `setMaxDistance` has no effect. `LODSceneNode::computeLODLevel`
never runs for city xrefs.

Two parser details matter:

- `getProperty` (`0x2db741`) uses `strstr`, so `"lod"` also matches `"lodmax=N"`.
- `addLOD` compares the new **distance** with stored **squared** distances.

The reconstruction keeps both behaviours.

## Ported functions

| Original | Address | Native |
| --- | --- | --- |
| buildProjectionMatrixPerspectiveFov | 0x2566a9 | `retailVisibilityPerspective` (double `tan`, `1/tan(fov*0.5)`, `/aspect`; float far/near terms) |
| buildCameraLookAtMatrix | 0x2563f5 | `retailVisibilityLookAt` (z=norm(t-p), x=norm(z x up), y=x x z, negated dot translation) |
| CMatrix4::rowMatrixProduct | 0x243e89 | `retailVisibilityRowProduct` (projection * view, ETS_VIEW in setTransformState 0x2568f9) |
| SViewFrustum::setFrom | 0x256ca5 | `retailVisibilityFrustumFrom`: plane order far, near, left, right, bottom, top; normalised with `-(1/sqrtf)` |
| SViewFrustum::recalculateBoundingBox | 0x256a79 | Box from the camera position plus far∩top∩left, far∩top∩right, far∩bottom∩left, far∩bottom∩right; zero point when an intersection fails |
| plane3d intersections | 0x2558a9 / 0x255619 / 0x254db5 | Double `sqrt`/det path, `1e-8` determinant test, O x N line direction |
| CCameraSceneNode::OnRegisterSceneNode | 0x256fbd | `retailVisibilityFrustum`: `up.X += 0.5` when `|dot(dir,up)|` is within 1e-6 of 1 |
| OctTreeAABB ctor | 0x2df995 | Box starts at the first root's centre, then `addInternalBox` (0x20eaad) of every root |
| OctTreeAABBNode ctor | 0x2df655 | Leaf when roots <= limit (20) or `MinEdge.equals(MaxEdge, 1e-6)` (0x209da5); child box = centre plus `getEdges` (0x25c5b1) corner; roots kept in parent order |
| calculatePolys / getPolysIter | 0x2dd5a9 / 0x2dd33d | Ten-frame iterative walk. "Fully inside" (mode 2) compares the query with the **root** box (r9). Leaves return every root, even roots outside the query box. Collisions are de-duplicated through `inQueryResults`. Scene nodes and spawn points are **not** de-duplicated. |
| BuildRootNodes / BuildSpawnPointNodes / CountRenderableNodes | 0x2dbbc9 / 0x2db7a5 / 0x2db88d | `retailVisibilityBuildRoots`: a billboard-property node becomes a scene-node root and is not descended; mesh/skin/lod nodes become collision-only roots with sceneNode NULL; spawn roots are points |
| GS3DStuff::AddRenderables | 0x2dc20d | `retailVisibilityAddRenderables`: pushes when the type matches; ESNT_ANY sets visible and pushes; preorder |
| GS3DStuff::updateVisibility | 0x2dd7e1 | `RetailVisibilityPass::update` (sequence below) |

### updateVisibility order

1. Clear the renderable list and copy the previous results into the Last* arrays.
2. Call `calculatePolys` with the frustum box.
3. Hide each previous scene node that is visible but no longer returned.
4. For each returned scene node: show it, then `AddRenderables(ESNT_ANY)`.
5. Call `SpawnPoint::Update` for each returned spawn point, in order and including duplicates.
6. Destroy the bodies of each previously active collision that is no longer returned.
7. Add the visible explosion and blood splash (ANY).
8. Walk GameObjectManager list 0. For each object with a visible scene node, add
   renderables by category:
   - 15: item billboard (+0x54, then +0x64) mesh, then the default case.
   - 5: vehicle node (+0xb0) mesh, then scene node skin, then scene node mesh.
   - 3: scene node skin, scene node mesh, character node (+0x2a0) mesh; then the
     visible +816 and +896 nodes (ANY); then the four weapon nodes (ANY).
   - Any other category: scene node mesh.

   Every object then adds its shadow node (+0x14) mesh.
9. Push `sunGlow + 4` (NULL when absent). Then add the sky box (`sky_`), the
   bullet manager (`unkn`), player +20 skin and mesh, player +180 mesh, the lock
   billboard (+0x64) mesh, the visible explosion node mesh, the visible blood
   mesh and the 8 impacts mesh. Push every light.
10. Create bodies for each returned collision that is not active, and mark it active.

## Original-execution comparison

The oracle scripts are in `port/build/reviews/OG-118/` (`og118_oracle.py` and
`og118_dynamic.py`, with Unicorn 2.1.4 and the shared ELF tools). They map the
retail `libsanangeles.so` and execute the original functions above. Only these
are endpoints:

- soft-float, libm and allocator PLT entries, implemented as IEEE binary32/64 operations;
- scene-node virtuals: type, isVisible and setVisible, plus the child list built at +0xf0;
- SpawnPoint::Update, b2World::CreateBody/DestroyBody and b2Body::CreateShape;
- the singleton getters.

The real `irr::core::array` push_back/reallocate code runs, as does the real
`AddRenderables` recursion.

Results (Release; the same native code also runs in Debug):

- **Frustum:** 37 cameras over 7 retail districts. The set includes the
  straight-down `up.X += 0.5` branch, a rolled up vector, 1.5 and 5:3 aspects,
  FOV 50 and 60 degrees, and far 9000 and 8000. All 6 box words and all
  24 plane words are bit-identical: 0 mismatches out of 1,110 words.
- **Octree:** built by the original ctor from the 4,903 reconstructed retail
  roots (969 mesh, 801 billboard, 3,133 spawn). The original node count is 2,193,
  the same as native, and the root box words are equal. The maximum depth is 8;
  the original query stack holds 10 frames.
- **updateVisibility:** 37 sequential passes. State carries over between
  passes: visibility flags, Last* arrays and active flags. In every pass these
  are identical to native:
  - the CollisionBodyDef, SpawnPoint and scene-node query lists, in order;
  - the hidden nodes;
  - the created and destroyed collision lists;
  - the spawn Update order and its argument;
  - the full ordered renderable list.

  Totals: 729 collision entries, 2,715 spawn updates, 624 scene-node entries,
  1,322 renderables, 422 hides, 466 body creations and 447 body destructions.
- **Dynamic categories:** 4 original passes over a synthetic scene with objects
  of categories 5, 3, 15 and 7, an invisible object, an absent scene node,
  weapons, the 816/896 nodes, sun glow (+4), lock (+0x64), item billboard
  (+0x64), sky box, bullet children, player nodes, explosion, blood, impacts
  and duplicated lights. The output is identical.
- **Negative control:** a dump with three injected changes (one box ulp, one
  spawn swap, one renderable order) produced exactly three mismatches.

CTest `retail_visibility_assets` replays the 37 camera digests (box and full
pass) and the 4 dynamic digests captured from the original run. The
reconstruction counts are also checked.

## World-graph reconstruction (not original execution)

`retailVisibilityCityWorld` derives the graph that BuildRootNodes walks from
the decoded scenes. OG-373: it is `RetailCityScene` run in one go; the world
session keeps that scene live (one `loadPart` per load step 3 update, root walks
in between, `buildWorld` at step 4) so the root walk animates the city subtree
(SCENE_MANAGER.md "The city subtree"); both orders give the same exported graph. Its rules come from the matched GS3DStuff/LODSceneNode
sources and the scene-binding evidence in `SCENE_HEIGHT_BINDING.md`,
`JUMP_SURFACE_PRODUCER.md` and `ACTOR_BOUNDS.md`:

- DefaultFactory node structure: root `daer`, a visual `daen`, SNode `daen`
  containers, then generated mesh children typed by database path, lights, and
  child SNodes.
- AddXRef: libraries are built with CGameFactory; the xref is placed with the
  container's translation and rotation (no scale); the replaced container is
  removed; appended nodes follow the original list-iteration capture.
- LOD extraction to level 0, as described above.
- CreateStaticBodies: Plane/Jump mesh UIDs are hidden; 4-vertex quads give the
  owner node a CollisionBodyDef and are removed with CleanParents.
- FindAMesh owners.
- Lights moved off the city before the tree is built.
- Spawn points in part and record order.
- Mesh bounds = `transformBoxEx(absolute, SMesh+20)`.

Retail result: 5,213 city nodes, 2,068 xrefs replaced, 1,664 LOD groups,
1,450 marker quads removed and 444 CollisionBodyDefs. The original only executed
the tree, query and pass code on this root list. The list itself has not been
compared with an original `constructScene`/AddXRef run.

Open assumptions, counted by the builder:

- **801 billboard roots (resolved by OG-139).** CGameFactory creates
  `CustomBillboardSceneNode` (`0x2f7b3d`, derived from `CRootSceneNode`) for
  billboard SNodes. Its getBoundingBox is `CEmptySceneNode::getBoundingBox`
  0x2587c5, which returns the (-1..1) box the `CEmptySceneNode` ctor writes.
  getTransformedBoundingBox is ISceneNode 0x272b05, which applies transformBoxEx
  to the absolute matrix. `retailVisibilityCityWorld` now uses
  `retailEmptySceneNodeBox` and lists every billboard root in
  `billboardRoots`. The original getTransformedBoundingBox on those 801
  absolute matrices matches every word (BILLBOARD.md).
  `assumptions.billboardNodeBounds` is 0. The values did not change: the
  native dump is byte-identical to OG-118's, the OG-118 oracle still passes
  (37 frustums, 2,193 octree nodes, 37 passes) and the 37 camera digests are
  unchanged.
- **Stale transformed-box caches.** `getTransformedBoundingBox` caches until flag
  0x200 is set again. The builder counts owners whose CreateStaticBodies-time
  matrix differs from the final one. Retail count: 0.
- `getProperty` leaves `value[length]` uninitialised; it is assumed to be a non-digit for `atoi`.
- The CRootSceneNode and visual-scene nodes are assumed to carry no user properties.
- `tan` and `sqrt` come from the host C library in both the oracle and native
  code, so they are not an independent check of bionic libm.

Unsupported cases throw instead of approximating:

- a container with two external references (the original dereferences a removed node);
- nested library xrefs, animated scenes, instance kinds 1/2/9-11;
- subdivision that does not shrink (the original recurses forever);
- a tree deeper than the query stack.

## Production integration (OG-138)

`vulkan.cpp` now draws the static city through this pass and the batch grid
(BATCH_GRID.md). `CityStaticBatches` (world_static_batches) owns both. At load it builds
`retailVisibilityCityWorld`, the compile stream, `RetailBatchGrid`,
`RetailVisibilityOctTree(roots, 20)` and one `RetailCustomBillboard` for each
`CustomBillboardSceneNode` root. Each presented frame then runs the original
order:

1. **Camera.** `retailVisibilityFrustum` receives the CameraManager camera
   node (OG-148, CAMERA.md "Production integration"):
   - `node.position`, `node.target` and `node.up`;
   - the device aspect;
   - `node.fov`, `node.nearValue` and `node.farValue`: FOV 50 degrees and near
     50 from the CameraManager constructor, far 9000 from load step 5.

   CameraManager::getInstance 0x332539 constructs (50, 8000, 0x3f5f66f3). Load
   step 5 then calls `setFarValue(9000)` (0x2dfef4, literal at 0x2e01b8).
   SceneCamera::Load 0x334fe9 stores the record's far/fov/near words at
   +0x10..+0x18, but no code reads them: SceneCamera::init/update are empty, and
   CameraManager::enterMode 0x3322bd takes only the camera position and target.
   Only FPSCamera zoom (sniper and photo) changes the FOV.

   `cityCameraMatrix(node, aspect)` builds the Vulkan projection from the same
   node fields. It does not use the per-shot SceneCamera values. The
   city_assets parser still decodes and validates them, but nothing uses them.
2. **`RetailVisibilityPass::update`** runs with the frustum box.
3. **CustomBillboardSceneNode OnAnimate.** Every root whose host visibility is
   set gets `RetailCustomBillboard::onAnimate`.
4. **`RetailBatchGrid::frame(frustum, tick)`.** The tick is a strictly
   increasing millisecond counter. Its registrations are drawn in order:
   - the opaque group's batches go to the solid list;
   - each transparent batch registration goes to the transparent list. It is
     sorted with the other transparent nodes by `cityTransparentSurfaceBefore`,
     using the grid node's origin position.

   Each batch is one CitySurface:
   - its vertices are expanded at load from the quantized layout: float
     position, `s * texScale + texBias` texcoords, literal color0 bytes, and the
     normal slot ignored;
   - its per-frame u16 index list is written into a persistently mapped index
     buffer, one region per batch.

   The surfaces `[0, districtSurfaceCount)` of the per-node district geometry
   are never drawn. That includes the 408 nodes the original render() name
   filter never draws.

### What the pass feeds, and what it does not

- **City billboards (corrected by OG-144).** BuildRootNodes moves the 801
  billboard roots to the scene root, and every root is hidden at compile time.
  ISceneNode+0x12c, which OnRegisterSceneNode tests, is the hierarchical
  visibility, so no node below a billboard root is compiled. The original
  traversal executed by OG-144 confirms it (BATCH_GRID.md). The subtrees stay
  attached. The pass returns each returned billboard root and every descendant
  as renderables, and AddRenderables shows them. `onAnimate` turns the root
  toward the camera, and `CityStaticBatches` draws the mesh children with the
  recomputed absolute matrices.
- **Dynamic objects.** No production object is yet a canonical LevelObject of
  GameObjectManager list 0. The opening actors, vehicles, spawn meshes, vehicle
  lights, particles and markers keep their existing city_view and vulkan.cpp
  draw paths, unchanged. The pass runs with an empty object list.
- **Not ported to production:** sun glow (`sunGlow + 4`, pushed as NULL), sky
  box, player +20/+180 nodes, Lock billboard, explosion node, blood splash and
  impacts. These have no production scene nodes, so the pass receives none.
  The bullet manager is passed as an identity with type `unkn` and no children,
  as in the OG-118 harness. Lights are the reconstructed world's lights. None of
  these entries is drawn.
- **Spawn points and Box2D.** `updateSpawnPoint` and
  `create/destroyCollisionBodies` are no-ops in the production host.
  `CitySpawnScheduler` keeps its point-in-box query, and the collision terrain
  stays static. Feeding `query.spawns` and `created`/`destroyed` needs
  interface changes in modules that other tasks own.
- **drawAll list sorting (OG-144).** Both heapsorts are ported (BATCH_GRID.md,
  "drawAll list sorts"). They apply only when sWindowWidth is above 800. OG-508:
  sWindowWidth is the modelled surface width (retail_device_screen.h, 854), so
  CityRender's drawAll and both paths' step-4 compile stream sort. The retail
  session's runtime drawAll gate stays at 480 (HUD.md "OG-508: Device screen").
  OPENGANGSTAR_OG508_LEGACY_480=1 (diagnostic) restores the unsorted 480 path.

### Removed non-original features

- **Distant low-detail pass.** The `_low.bdae` scenes were appended as their own
  surface range and drawn with a 9000..20000 "CLowResCitySceneManager"
  projection, followed by a depth clear. The original never loads them:
  `setLowResCity` 0x2d6d95 is a bare `bx lr`, and no WorldDescriptor consumer
  reads `unknown12`. Deleted:
  - `cityCameraMatrix`'s `distantCamera` output;
  - `CityDrawData::lowDetailEndSurface`;
  - `CityRender::lowDetailFirstSurface`, `lowDetailEndSurface` and
    `distantDraws`;
  - the smoke-test distant check.

  The game_assets loader, owned elsewhere, still decodes
  `CityDistrict::lowDetailScene`. No renderer code reads it.

  OG-517: `CLowResCitySceneManager` has no instance in the original, so the
  port has no model of it. Evidence (llvm-objdump --mcpu=arm1136jf-s of the
  pinned libsanangeles.so, sha256 b322b642...ea8a, plus a raw scan of every
  Thumb BL/BLX halfword pair, every ARM BL/BLX word and every loaded data word):
  - The ctors C1 0x2d7395 and C2 0x2d7431 have no BL/BLX caller, no PLT slot,
    no dynamic relocation and no data reference. They appear only as .dynsym
    exports, and no NEEDED library or JNI entry calls them.
  - `_ZTV23CLowResCitySceneManager` 0x4a6568 (GOT +0x4138) and the VTT
    0x4a6860 (GOT +0x3cc) are loaded only by C1 (literals 0x2d7420 / 0x2d7424)
    and by the D0 / D1 dtors (0x2da6c0, 0x2da76c), which run on an existing
    object. C2 takes its vptrs from a VTT argument, and it has no caller.
  - drawAll 0x2d809d has no BL/BLX caller. Its only reference is its
    `_ZTV23CLowResCitySceneManager` slot at 0x4a671c (+0x1b4). No construction
    vtable holds it. So it runs only through an object that C1 built.
  - `CCustomSceneManager::getLowResCitySceneManager` 0x2d6de1 returns the field
    at +0x3e0. Both CCustomSceneManager ctors store 0 there (C2 `str r2` at
    0x2d7388 after `movs r2, #0` 0x2d7342; C1 `str r5` at 0x2d7ff6 after
    `movs r5, #0` 0x2d7f4e). The only other CCustomSceneManager method that
    touches it, removeAll 0x2d7135, drops a non-null value and stores 0. The
    getter has no BL/BLX caller and no vtable slot.

  The reader `sWindowWidth > 800` at 0x2d8260..0x2d826e (GOT +0x35f8,
  `movs #0xc8; lsls #2`, `ble`) therefore never runs in the original. The port
  gives it no code (see retail_device_screen.h).
- **lodmax and alternate-LOD culling.** These were `CityLodLimit`,
  `CitySurface::lodLimit` and `lodAlternative`, the appended LOD levels 1+, and
  the per-surface distance tests. AddXRef keeps level 0 and drops the
  LODSceneNode, so `computeLODLevel` never runs for city xrefs (see LOD above).
  All of them are deleted. `readCityLodGroup` (bres_scene) and `usableLodModels`
  (game_assets) remain as decoders.

### Validation

- **Opening camera (OG-138).** Before OG-148, the first New Game frame used
  the startup script camera at 0 ms: eye 0xc7464100 0xc6ff9000 0x447a8000,
  target 0xc74cd900 0xc70ba300 0x44600000, aspect 1.5.
  - The original `recalculateProjectionMatrix`/`OnRegisterSceneNode` reproduced
    all 33 frustum words (`port/build/reviews/OG-138/og138_frustum.py`).
  - The original `CBatchGridSceneNode::OnRegisterSceneNode`/`render`
    (og137_oracle.py, camera `opening`) reproduced the registrations and
    draws: 1 registration (the opaque group), 18 batch draws and 3,198
    indices, with digest 0x67f044e8f04ffd83.
  - `tests/retail_batch_grid.cpp` replays that camera as fixture 38.
- **Opening camera (OG-148).** The original CameraManager gives a different
  opening pose.
  - **How the pose arises.** World load enters follow mode. The startup VM's
    first CamSets run in one frame: SceneCamera_C2M0_08 with 0 ms, then
    SceneCamera_C2M0_07 with 20000 ms. The smoke test's 250 ms
    CameraManager::update then leaves the node 0.0125 of the way from shot 08
    to shot 07.
  - **Fixture camera.** The opening smoke test checks the first frame drawn
    from a SceneCamera, with eye 0xc745e356 0xc6ff72d3 0x447add9a, target
    0xc74c5463 0xc70b9d70 0x4460d266 and aspect 1.5. The load frame and the
    one follow-camera frame before the CamSets are not checked.
  - **Fixture 39 (`opening148`).** `tests/retail_batch_grid.cpp` replays this
    camera as fixture 39. The fixture was regenerated from the original code,
    not by hand (port/build/reviews/OG-148/oracle):
    - the OG-138 frustum oracle (`og148_frustum.py`) reproduced the 33
      frustum words;
    - the OG-144 `og137_oracle.py` reproduced all 39 camera frames with 0
      mismatches.
  - **Result.** The draw list is unchanged: 1 registration, 16 batch draws,
    3,132 indices, digest 0x51cf5fe1673f877f. The smoke test checks these
    words and that digest.
- **Timing and framebuffer dumps.** `presentCity` records the CPU time up to
  submission and the GPU render-pass time (timestamp queries), and the opening
  smoke test prints both. `OPENGANGSTAR_FRAME_DUMP=<dir>|<presentCity indices>`
  writes BMP dumps of those frames when the swapchain allows TRANSFER_SRC.
  These are validation tools only; they do not change what is drawn.

## Production scene host (OG-200, HOST_INVENTORY.md K23)

`RetailWorldVisibilityHost` (`world_host_visibility.h`) is the production `RetailVisibilityHost`.
`RetailWorldSession` composes it (`visibilityHost()`).

- **City nodes.** Nodes [0, N) are the step-4 graph. IsVisible starts in the step-4 state:
  `BuildRootNodes` hid its roots, then `SetVisibility(city, true)` showed again every city node
  with materials. So only the moved billboard roots and LOD roots stay hidden; the retail city has
  801 hidden billboard roots and 0 hidden LOD roots. Children are the graph's children minus the
  nodes the compile `drawAll` detached (`RetailBatchCityStream::registeredNodes`).
- **Bullet manager.** Node N is the boundary's BulletTraceManager (ESNT_UNKNOWN, no children).
- **Dynamic nodes.** Nodes N+1 and above are numbered per `dynamicScene()` call. They are:
  - the boundary's sky box, sun glow and trail mesh nodes;
  - the RetailActorSceneNodes of the GameObjectManager list-0 objects, the Player, the Lock
    billboard and the bullet impacts;
  - the Explosion and blood-splash nodes, through the K15 / K18 parts.
- **Spawn points.** `updateSpawnPoint` is `RetailSpawnPoint::update`.
- **Collision bodies (OG-279).** `retailVisibilityCityWorld` records every `CreateStaticBodies`
  0x2ddf79 call that reaches the body branch (`RetailVisibilityWorld::staticBodies`: the owner's
  CollisionBodyDef, the marker's and the transform node's absolute matrices after their
  `updateAbsolutePosition(false)` (vt+0xd0), and the transform node's transformed box). The session
  builds `RetailGs3dCollisionBodies` (world_host_gs3d.h) from them at step 4: Plane definitions by
  `retailStaticPlaneDefinition` (oracle: tests/world_host_gs3d_static_bodies_original.inc), Jump
  definitions by `RetailJumpSurfaceCatalog` (one process-lifetime ID). The two collision methods are
  its `destroy` / `create`. Retail: 1,450 definitions (11 Jump) in 444 CollisionBodyDefs.
- **Transform history (OG-279b).** `ISceneNode::updateAbsolutePosition` 0x273141 composes the
  parent's *stored* AbsoluteTransformation (+0x24) with getRelativeTransformation and recomputes only
  when the parent's flags +0x128 have 0x40 or its own have a 0xbf bit (parentless: its own 0xbf bits);
  a recompute clears 0x38 (getRelativeTransformation 0x2738b1) and 0x80 and sets 0x240. setPosition /
  setRotation / setScale set 0x20 / 0x10 / 0x08, setParent 0x273414 (addChild) sets 0x80, only
  OnAnimate 0x273335 clears 0x40, and getTransformedBoundingBox 0x272b05 recomputes its +0xd4 box only
  under 0x200 (then clears it). Every city node class uses these ISceneNode implementations (vtables of
  CColladaMeshSceneNode, collada::CSceneNode, CRootSceneNode, CustomBillboardSceneNode,
  CEmptySceneNode, LODSceneNode). `retailVisibilityCityWorld` models the stored matrix, box and the
  definitely-set bits of every node: AddXRef 0x2deebd updates every node it visits (0x2deef4), sets
  the xref root's position / rotation (0x2df028 / 0x2df040) and each LOD level's (setLODNodesPosition
  0x2d2be9 / setLODNodesRotation 0x2d2bad); parseSceneNodeForLOD's LODSceneNode is constructed
  parentless with the identity TRS (0x2dc676; stored = that relative, 0x40 set); FindAMesh 0x2dc175
  updates every node it visits in preorder (0x2dc180) before AddXRef calls CreateStaticBodies, which
  updates every node it visits and the transform node (0x2de0ec). constructScene's own nodes start
  with their stored matrix, box and flags unknown; an update whose recompute is not certain keeps a
  value only if both outcomes agree. Because FindAMesh recomputes the transform node's whole chain
  (from the dirty xref root, or from LOD level 0 under the LODSceneNode's constructed matrix) right
  before the walk, every retail marker's values are determined: `assumptions.staleStaticBodyTransforms`
  is 0 and all 444 CollisionBodyDefs are created and destroyed inside the world range. The strict stop
  (`create` / `definition` throw) remains for a marker whose value would still rest on a
  construction-time matrix. `assumptions.staleBoundsRisk` was 0 vacuously (it rebuilt the "detached"
  chain from the final links). It now follows the Plane boxes CreateStaticBodies cached on a detached
  transform node through BuildRootNodes 0x2dbbc9's own updates (entry update, return at a billboard
  root, box read of mesh nodes) and counts a read whose 0x200 is not definitely set again and whose
  cache differs from the final box. 16 caches differ (bus_stop_00 meshes under a LOD level later
  attached below a translated parent, whose 0x200 is still clear at the end of load step 3), but
  BuildRootNodes definitely recomputes each of them first (a pending 0x80 from addChild above it), so
  the count is 0. Assumption kept: no
  other transform or box call on those nodes between load steps 3 and 4.
- **Buffer 0 vertex count (OG-279b).** The walk's `getMeshBuffer(0)->getVertexCount() == 4` test
  (0x2de03c..) is CColladaMeshBuffer::getVertexCount 0x2a1679: the SMesh's +4 count when SMesh+0 is
  non-zero, which bres_mesh requires (one interleaved stream shared by every buffer). So the
  marker's `positions.size()` is buffer 0's count; getPosition 0x2a1785 indexes the same stream and
  getIndices 0x2a1795 is buffer 0's, so a multi-buffer marker builds its Plane from buffer 0.

`world_host_contacts` replays the oracle's `AddRenderables` rows (6 roots x 4 types) over a graph
built from the oracle's rows. The 3 rows of `AddRenderables(s_bulletManager, ESNT_ANY)` come from
a call that `updateVisibility` never makes (it passes ESNT_UNKNOWN: the call at 0x2ddbfc). The host rejects
that call instead of inventing a visibility flag for the BulletTraceManager.

**Duplicate for OG-151.** `world_static_batches.cpp` `CityVisibilityHost` duplicates this host
for the city viewer, and `vulkan.cpp` drives it through `CityStaticBatches`. It differs from the
production host:

- Its initial flags hide only `roots.billboardNodes`, which equals the step-4 state on the retail
  city.
- `updateSpawnPoint`, `destroyCollisionBodies` and `createCollisionBodies` are empty.
- `dynamicScene` holds only the bullet manager and the lights.

OG-200 does not edit `city_view.cpp` or `vulkan.cpp`. OG-151 should replace `CityVisibilityHost`
with `RetailWorldVisibilityHost` over the world session.

## The object category (OG-670)

The list-0 loop of `updateVisibility` picks what it lists of an object by `LevelObject::s_type[byte +0x24]`
(0x2ddb68..0x2ddb72: `ldrb` of the object's metatype byte, then the table word). That is not the virtual getSpawnType
(vt+0x24). A Vehicle (0x307b51, +788) and a Character (0x2f1449, +268) answer getSpawnType with a stored word:

| Object | getSpawnType | s_type | Port before OG-670 |
|---|---|---|---|
| Vehicle of a moving-traffic SpawnPoint, police cars included | 3 | 3 | whole |
| Vehicle of a parked-car SpawnPoint (`retailSpawnParkedCarConstants`) | 11 | 3 | wheels only |
| Mission or level car (named, metatypes 177 to 195) the Player has not driven | 3 | 3 | whole |
| Any car the Player has driven (`PlayerTest::setVehicle` 0x301f4c) | 11 | 3 | wheels only |
| Character (pedestrian, cop, mission character) | 5 | 5 | whole |
| Item, Shop, Checkpoint, Path, SceneCamera, Transformation | the table | the table | right |

The spawn type decides, not the metatype: the parked groups (137 to 140 of the retail data) hold metatypes 5, 7, 10, 36,
37, 38 (police), 39, 70, 71, 80, 109, 110, 112, 113, 115, 116, 153, 157, 159 and 160, and the traffic groups (132 to 136)
hold the same ones and 79. The prisoner constants (spawn type 16) are used by no retail group. Only Vehicle and Character
override getSpawnType in the original.

`RetailWorldVisibilityHost` used `levelCategory()`, which was then getSpawnType for a Vehicle. A parked or used car was
category 11, so the pass took its last branch and listed the car's plain meshes only: four wheels. Category 3 also lists
the skinned meshes (the body), the shadow (+672), the smoke scene (+816), the fire scene (+896) and the tyre trails.
Characters were not affected because `RetailCharacter::levelCategory` reads the table.

`levelCategory()` is now the table read for every object, and `RetailWorldVisibilityHost::objectNodes` calls it. The stored
spawn type has its own name, `getSpawnType()`; no code that asks for an object's kind may use it.

The rest of the pass and the draw path (`AddRenderables`, `CCustomSceneManager::drawAll`, the nodes' own render and
OnRegisterSceneNode) never read a type of the object. `updateVisibility` has no distance test: a listed car is dropped
only by the scene manager's culling.

Once its smoke or fire scene is listed, a damaged car reaches `CParticleSystemSceneNode::render`, as moving traffic
already did. The session needs OG-663's particle draw record for that.

Tests: `world_host_contacts` (the category of each kind and spawn type); `world_session` (the body and shadow of every shown car
and Character in a loaded session, and the category reads of `NPC::Update`, `GetGameObjectByName` and `RemoveAndDestroy` for a
car of spawn type 11).
