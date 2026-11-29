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
the decoded scenes. Its rules come from the matched GS3DStuff/LODSceneNode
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

## Production integration status

Nothing in `vulkan.cpp` was changed. None of its current draw decisions
corresponds exactly to an output of this pass:

- **Static city surfaces.** The original draws these through the
  CBatchGridSceneNode compile/cull path (`CCustomSceneManager::compileBatch`,
  `CBatchGridSceneNode::OnRegisterSceneNode` 0x2da2e1, `CBatchMesh::sort`
  0x2d99fd, `drawAll` 0x2d87a9), which is not ported. Vulkan's per-surface
  frustum test approximates it.
- **Billboards.** The port marks 581 district-level billboard nodes in
  city_view, which the original replaces. The original has 801 library
  billboard roots. No exact mapping exists. Their camera-facing rotation
  (`CustomBillboardSceneNode::OnAnimate`) and the sun-glow quads are ported in
  `retail_billboard` (BILLBOARD.md) for OG-138 to integrate.
- **Spawn points.** `CitySpawnScheduler` in city_view (owned elsewhere) filters
  by point-in-box. The original updates the leaf-granular, duplicated query
  list. Feeding it needs a city_view interface change.
- **Camera.** Vulkan does not expose the port camera's FOV, near and far values.

Findings for the owners of city_view and vulkan.cpp:

- The low-detail distant pass (`lowDetailScene`, the `distantCamera` branch in
  `vulkan.cpp`) has no original counterpart, because the original never loads
  `_low.bdae`.
- The `lodmax`/`lod` distance limits and alternate LOD levels
  (`CityLodLimit`, `lodAlternative`) are also not original. The original keeps
  level 0 at every distance, culled only by the far plane (9000) and fog.

These remain documented approximations until those owners integrate the
component. The intended path is to construct
`retailVisibilityCityWorld`/`RetailVisibilityOctTree` at city load and call
`RetailVisibilityPass::update` with `retailVisibilityFrustum(camera)`. The
renderer would consume `frame().renderables`. The spawn scheduler would consume
`query.spawns`, and the Box2D host would consume `created`/`destroyed`
(`RetailJumpSurfaceCatalog::activate`/`deactivate` per CollisionBodyDef).
