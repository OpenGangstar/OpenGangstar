# Static city batch grid (OG-137)

`retail_batch_grid.h/.cpp` ports the original static city renderer: `CCustomSceneManager::compileBatch`
and the `CBatchGridSceneNode<SBoundedSegment>` it creates. The component is renderer-independent.

- `RetailBatchGrid` takes the compile draw stream and builds the batches the original builds.
- `RetailBatchGrid::frame` returns the exact ordered batch registrations and draws the original submits for a camera.

`tests/retail_batch_grid.cpp` checks both against the original ARM execution. OG-138 made it the production static city renderer (see "OG-138 changes and production use").

Reference ELF: `libsanangeles.so`, SHA256 `b322b642…a8a`. Addresses include the Thumb bit.

## How the original builds the batches

GS3DStuff load step 4 runs these calls in order: `setBatchRoot(city)`, `disableCulling`, `collectAllNodes`, `enableCulling`, `compileBatch`, `toggleCullBatch`. Then it clears the renderable list.

### compileBatch (0x2d94c5)

On first use, compileBatch creates the batch objects:

1. It creates `CBatchMesh(true)`, with retained indices.
2. It creates `CBatchGridSceneNode({16,16}, 2, -1, mesh)`. Mode 2 selects grid axes X and Y; Z (axis 2) is the depth axis.
3. It adds the node to the scene root and sets its visibility from scene-manager byte +0x3e8.
4. It calls `setAutomaticCulling(2)` (frustum box).

Then compileBatch runs:

1. Set `isCompiling`.
2. `node->compile(batchRoot, 0x500000, 0xa0000)`.
3. `IBatchList::quantizeComponents(false, false)`.
4. Clear `isCompiling`.

The `compile` call is CBatchGridSceneNode::compile, which runs CBatchSceneNode::compile, which runs IBatchSceneNode::compile:

- **IBatchSceneNode::compile:** `beginCompile`, then the scene manager's `drawAll`, then `endCompile`. Then `sort`, `updateBoundingBox`, the visibility records, and node+0x154 (the largest index count).
- **CBatchSceneNode::compile:** the per-segment boxes.
- **Grid:** the extents and origin from the mesh box, then `build`.

`toggleCullBatch` flips byte +0x3e9. Nothing reads that byte.

### What gets batched

Batching is not a scene-graph walk over meshes. `drawAll` renders the collected node list once in compile mode, and the GL driver captures the draw calls.

- `collectAllNodes` (0x219535) collects the scene root in preorder. It skips nodes of type `emty`, `dmmy`, `daen` and `smgr`, but still descends into them.
- `CColladaMeshSceneNode::getType` (0x2a27b1) returns `emty` when the mesh's database path (mesh+8, string at +0x10) contains `car_light`, `light_park`, `light_street`, `stage_light` or `sign`. Those mesh nodes are therefore never collected or registered. (Only by this collection: when updateVisibility's renderable list names one, its class's 0x2a2a09 registers it and render 0x2a2f5d returns on the same strings; SCENE_MANAGER.md, OG-399.)
- The `drawAll` root argument is ignored.
- `CColladaMeshSceneNode::OnRegisterSceneNode` (0x2a2a09) requires ISceneNode+0x12c and a mesh. +0x12c is the hierarchical visibility (`isVisible` 0x272881; +0x130 is the node's own flag, `setVisible` 0x27305d and `notifyVisibilityChanged` 0x2730d1 propagate it), so a node below a hidden node does not register. It then calls `isCulled(this)` (no active camera at load step 4: the CameraManager camera is created in load step 5 by the first CameraManager::getInstance, 0x2dfee6 (OG-400), so nothing is culled) and registers once per mesh buffer, with data `i+1`, using pass 4 (solid) or pass 6. The pass byte (+0x174 array) is recomputed by `onMaterialChanged` (0x2a2dd9) whenever `notifyMaterialChanged` set +0x155: it is the material renderer's `isTransparent()` for `CMaterial::get()`'s type. `SetMaterialTypeCondition` calls `notifyMaterialChanged`, so the pass follows the type-15 override.
- While compiling, `CCustomSceneManager::registerNodeForRendering` also records nodes for passes 3, 4 and 6.
- In compile mode `drawAll` renders the solid list, then the transparent list. Both keep registration order unless `sWindowWidth` > 800 (see "drawAll list sorts"). The registration grabs each node once per buffer; drawAll then drops every node of the compile list once, and while rendering it drops each entry, except that an entry whose node has reference count 1 is removed from its parent (CleanParents). OG-144 executed this: all 969 compiled nodes are detached and released.
- `CColladaMeshSceneNode::render(i+1)` (0x2a2f5d) applies the same database-path filter as getType.
- Otherwise `render` calls `setTransform(WORLD, AbsoluteTransformation)`, then `setMaterial(CMaterial::get())`, then `drawMeshBuffer(buffer i)`. `CMaterial::get` (0x2a2625) copies the effect image's texture (+0x18) into SMaterial layer 0 when it differs and ORs dirty bit 1 (+0x58 |= 2), but only when +0x18 is not NULL: otherwise it returns at 0x2a2630. With the supplied data +0x18 is always NULL (prepareMaterial sets it only for an SImage with +0xc == 1, 0x2a0db0..0x2a0dc2; no record has it, OG-585), so get changes nothing. Bit 1 of a textured material comes from prepareMaterial's `SMaterial::setTexture(0, image)` over the ctor's NULL word (0x2a0984 / 0x2a0d26; setTexture 0x21d7fe), and a later setTexture store stays (OG-599, ACTOR_MATERIAL.md).

### Driver capture (CCommonGLDriver)

- **beginCompile (0x2c53e9).** Saves and sets option 0x80. The dynamic CBatchBuffer gets 0x2bffd4 vertex bytes (0x500000 clamped) and 0x50000 indices. It sets the maximum segment size to capacity/12.
- **setCurrentMaterial (0x2c7ff1).**
  - If `SMaterial::matches` fails against the buffer material, it flushes.
  - It then sets the buffer material and commits the vertex layout.
  - Mask: the renderer component mask, plus normals when lighting flag 2 is set, with colour cleared when flag 4 is clear; texture units without a texture are dropped.
  - It sets the maximum vertex count to `min(capacity/stride, capacity/12)`.
  - It then sets the texture matrices.
- **Merge rule.** Consecutive draws share a batch while their materials match and the buffer has space.
  - `matches` (0x2b6485) compares the cached hash word0 (`updateHashValue`, 0x20e879), the type, the colours, the floats at +0x3c, +0x40 and +0x44..+0x50, the flags, +0x2c and the four texture pointers.
  - It compares diffuse only when flag 4 is clear.
  - Texture matrices are not compared.
- **drawVertexPrimitiveList (0x2c90f5).**
  - A draw is batchable when `vEnd - vStart` is below the maximum, the primitive type is not 0, 1, 3 or 10, and the indices are 16-bit. Anything else is dropped while compiling.
  - It checks `hasEnoughSpace`, flushing if needed without checking again.
  - Then `CBatchBuffer::append`, `addBatch` when no batch is open, and `addSegment`.
- **append.** Indices are rebased by the current vertex count. Positions and normals are transformed by the world matrix with the original operation order (`((x·m0 + y·m4) + z·m8) + m12`). Short and byte sources get their scale and bias folded into the matrix first.
- **Colours.** When the colour slot is unused, or lighting is on without vertex colours, the material gets `setFlag(4)` and its diffuse colour is written into every vertex.
- **Texture coordinates** are transformed by texture slots 3+i. Slots that are skipped keep stale bytes from earlier batches.
- **flush (0x2c5fa1)** copies the used part of the dynamic buffer into a new CBatchBuffer, which `setBuffer` stores. The retained index copy is kept for culling. flush then closes the batch.
- **endCompile** flushes the last batch.

### Vertex layout

The layout is interleaved: position f3, then [normal f3], then [colour u32], then [texcoord f2] for each texture.

`quantizeComponents(false, false)` (0x2b5f81) then rewrites each fully static batch as:

| Component | Format | Content |
|---|---|---|
| position | f3 | copied |
| normal | 4 bytes, type 0 | **not written**: the original never copies normals here |
| colour | 4 bytes | copied |
| each texcoord | s16 pair | scale = range/65535, bias = rect centre |

### Sort, segments and grid

- **sort.** `CBatchMeshBase::sort` (0x2b6a11) is an unstable partition: transparent batches are swapped to the end. Transparency comes from the renderer's `isTransparent()`. node+0x158 holds the opaque count.
- **Dynamic segments.** `CBatchMesh::sort` (0x2d99fd) moves dynamic segments only when IMeshBuffer byte +8 is set. The CColladaMeshBuffer constructor clears that byte, so every city segment is static.
- **Segment box.** Each segment box is computed (`computeBoundingBox`) over its batch positions. A batch box is the `addInternalBox` union of its segment boxes; the mesh box is the union of the batch boxes.
- **Grid origin and extent.** Origin = mesh min[X,Y]; extent = max − min.
- **getRange (0x2d8f11).** For box b:
  - low = clamp(floor((b.min − origin)·16/extent), 0, 16).
  - high = clamp(ceil(…max…), 0, 16), using the original operation order.
- **build (0x2d90c5)** pushes `{batch, local segment}` into cell `x·16 + y`, for each segment in batch-then-segment order and x, y in `[low, high)`.

## Per-camera selection (`CBatchGridSceneNode::OnRegisterSceneNode`, 0x2da2e1)

The node is visited from `CCustomSceneManager::OnRegisterSceneNode` when not compiling. Each visit runs these steps:

1. Clear the record counts. If culling is disabled, take the `CBatchSceneNode` universe path: every segment, in order.
2. `isCulled(node)` (0x219d2d) with EAC_FRUSTUM_BOX tests the mesh box with `SViewFrustum::intersects` (0x2178cd): the bounding-box overlap, then the six-plane test. If the node is culled, nothing is registered.
3. Compute the range from the frustum bounding box. `makeFrustumLocal` maps the planes into cell space: `D += N[X]·ox + N[Y]·oy`, then `N[X] *= ext/16` and `N[Y] *= ext/16`.
4. For each cell in the range (x major, then y), build the cell box: [x, x+1] × [y, y+1] in cell space, with the mesh Z range. Run the six-plane test on it.
5. For each cell that passes, take each SegmentId in vector order. A segment is skipped if its last-visible tick equals this frame's `Tick`, or if it is disabled. Otherwise it is added when the six-plane test with the world frustum passes on its box.
6. **REGISTER.** One `registerNodeForRendering(node, NULL material, NULL data, pass 3)` covers all visible opaque batches. Then each visible transparent batch is registered in ascending order with its buffer material and data `b+1`.
7. **render(data).**
   - One `setTransform(WORLD, node absolute)`.
   - For each batch it covers (opaque batches in ascending order, or the one transparent batch): one `setMaterial(buffer material)` and one `drawMeshBuffer(buffer)`.
   - The index list is the concatenation of the visible segments' retained index ranges, in visit order (`updateIndices`, 0x2b73b1).
   - The list is rebuilt only when the record is dirty: a segment newly visible, or a different count. Otherwise the previous list is drawn again.

OG-381: `RetailBatchGrid::frame` is kept for the switch-off CityRender and the fixtures. The two halves are also
public on their own:
- `onRegisterSceneNode(RetailBatchGridSceneHost&)` is 0x2da2e1 against a scene manager: isVisible,
  isCullingEnabled, isCulled(this), disableCulling, the active camera's getViewFrustum, TickCount, the
  registrations, then enableCulling. Disabled culling (CBatchSceneNode::OnRegisterSceneNode 0x2d95cd) throws. A
  strict stop between disableCulling and enableCulling re-enables culling before it propagates (the original never
  stops there), so a later drawAll reports its own stop.
- `renderBatches(data)` is IBatchSceneNode::render's batch part (renderBatch 0x2b7825 per batch).

`frame()` with culling enabled runs onRegisterSceneNode over a local host, then renderBatches per registration. The
session (`--retail-session`) drives the same split through RetailWorldSessionBoundary's grid node
(SCENE_MANAGER.md). `retailBatchFrustumIntersects3` is SViewFrustum::intersects3 0x219cc1, for isCulled's EAC 8.

## API contract for OG-138

### Construction

```cpp
RetailBatchCityStream stream = retailBatchCityStream(city, retailVisibilityCityWorld(city));
RetailBatchGrid grid(stream.draws);
```

The batch data:

- `grid.batches()[b].buffer` gives the GPU data:
  - `vertices`: interleaved bytes with `stride`. Use the components' `type`, `offset` and `stride`:
    - position: float32 ×3 at offset 0.
    - tex[i]: int16 pairs; uv = s·texScale[i] + texBias[i].
    - color0: four literal RGBA bytes (MATERIAL_STATE.md).
    - normal: present only when `componentMask & 2`. Those bytes are undefined in the original, so do not light with them.
  - `indices`: u16.
  - `material`: SMaterial words. `type` is E_MATERIAL_TYPE and equals `CityMaterialMode` for city types. `texture[i]` is an id; `stream.textures[(id - 0x0A000000) / 0x40]` is the image name.
- Batches `[0, opaqueBatchCount())` are opaque; the rest are transparent.
- Vertices are already in world space, so draw with an identity model matrix: the node is the scene root's child at the origin.

The batch replaces the per-node draws:

- OG-138 must stop drawing every node that the stream registered (opaque and transparent). The original detaches them after compile.
- That includes the 408 name-filtered draws: those nodes are registered and detached, but never drawn.
- Map them through `stream.nodeNames` and the draw `node` and `buffer` fields.

### Each frame

```cpp
const RetailBatchFrame& f = grid.frame(retailVisibilityFrustum(camera), tickMs);
```

- `tickMs` must be the frame's TickCount, and must change between frames.
- `f.registrations` is the list in original order. For each registration, submit `draws` in order: bind `batches()[d.batch].buffer` with its material, then draw `d.indices`.
- An `opaqueGroup` registration goes to the solid list with a NULL material. Each transparent registration goes to the transparent list with the batch material and the node position.
- The global `drawAll` list sorting (solid heapsort when sWindowWidth > 800, transparent distance sort shared with other scene nodes) is not part of this component. OG-138 owns how batch entries interleave with other nodes.
- `cullingEnabled` and `nodeVisible` map to scene-manager culling and the grid node's visibility (+0x3e8 setVisible).

## Original-execution comparison

The oracle is `port/build/reviews/OG-137/og137_oracle.py` (Unicorn and capstone tools, as in OG-118).

**What runs as original code:**

- The compile pipeline, unmodified: the CBatchMesh and CBatchGridSceneNode constructors, `setAutomaticCulling`, `CBatchGridSceneNode::compile` (with CBatchSceneNode/IBatchSceneNode compile, sort, updateBoundingBox, build and getRange), and `CBatchMeshBase::quantizeComponents`.
- A fake driver object carrying the real CCommonGLDriver vtable. beginCompile, endCompile, flush, setOption, setTransform, setCurrentMaterial, drawMeshBuffer and drawVertexPrimitiveList all run for real.
- CBatchBuffer, SMaterial (constructor, matches, updateHashValue, operator=, setFlag), `CMatrix4::isIdentity`, and the real material renderer vtables (mask and isTransparent).
- For each camera: `CBatchGridSceneNode::OnRegisterSceneNode` with the real `CSceneManager::isCulled(node)` and `SViewFrustum::intersects`, the cell and segment intersectors, then `IBatchSceneNode::render`, `renderBatch`, `updateIndices` and `registerBatches`.

**Endpoints:**

- Soft-float, libm, memcpy and allocator PLT entries, plus allocProcessBuffer.
- A trampoline standing in for `drawAll`. It feeds the dumped stream through the real `setTransform`, `setMaterial` and `drawMeshBuffer`.
- Scene-manager getters, the recorded `registerNodeForRendering`, the camera's `getViewFrustum` (the OG-118 native frustum, already proven), and the typed CColladaMeshBuffer getters.
- A recording runtime driver that captures `setMaterial` and `drawMeshBuffer`.

**Results (Release; Debug runs the same native code):**

- **Stream:** 2,468 compile draws from 1,776 mesh nodes, 33 textures, 408 name-filtered. 0 draws dropped.
- **Construction (OG-137; OG-138 corrected this to 730 batches, 716 opaque, below):** 554 batches (460 opaque), 2,468 segments, 267,532 vertices and 363,825 indices. All 256 grid cells match.
- **What is compared:** every batch's segment range, stride, component mask, vertex count, index count, FNV-64 of the raw vertex bytes and of the indices, static box, material word0/flags/dirty/type/texture, and quantization scale/bias. Every segment's ranges and box, the opaque count, the maximum index count, the mesh box, and every cell's SegmentId list. **0 mismatches.**
- **Frames:** the 37 OG-118 cameras run sequentially with ticks 1..37, so record state carries over. Compared per camera: the visible segment lists in ADD order for every batch, the passed cells, every registration (group or batch, pass 3), and every draw (batch, index count, index digest). **0 mismatches.** In total: 149 registrations, 679 batch draws, 851 visible segment entries, 116 passed cells; no camera culled the node.
- **Negative control:** a dump with three injected changes (one vertex digest bit, one visible-order swap, one draw digest) produced exactly three mismatches.

CTest `retail_batch_grid_assets` replays the construction digest and the 37 frame digests captured from the run that matched the original. `retail_batch_grid` runs the synthetic hash, match, merge, partition, layout and tick checks.

## Compile draw stream: compared with original execution (OG-144)

`retailBatchCityStream` builds the stream from the decoded city. OG-144 replaced the OG-137
rules with the ones the original traversal shows, and compared the result with an original
run of load step 4.

### The original-execution oracle

`port/build/reviews/OG-144/og144_compile.py` (with `og144_scene.py`, Unicorn and the OG-118
harness) builds real scene-graph objects and runs the original compile traversal over them.

Original code executed:

- **Scene construction.** For each of the 2,075 `constructScene` calls of the reconstructed
  world (7 district scenes, 2,068 AddXRef libraries) the oracle loads the retail `.bdae`,
  relocates it and applies the OG-064 post-load index fixups (as the OG-076/OG-134 factory
  oracle does), then runs `CColladaFactory::createScene`, the factory `createNode`
  (CColladaFactory or `CGameFactory::createNode` 0x2dbf59 with the real CGameFactory
  singleton) and `CColladaDatabase::constructNode` 0x29692d. That covers geometry, mesh
  nodes, `CustomBillboardSceneNode`, `prepareMaterial` and `addLibraryMaterial`. District
  external references resolve to the preloaded library databases.
- **Scene manager.** The real `CCustomSceneManager` constructor.
- **Load step 4.** `SetMaterialTypeCondition` (type 15, both props_alpha textures),
  `OctTreeAABB::BuildRootNodes`, `SetVisibility(city, true)`, `disableCulling`,
  `collectAllNodes()`, `enableCulling`.
- **The compile drawAll.** `CCustomSceneManager::drawAll` with the compiling byte set. Inside
  it run the real `OnRegisterSceneNode`, `registerNodeForRendering`, `isCulled`,
  `CleanParents`, and every node's own `getType`, `OnRegisterSceneNode`,
  `onMaterialChanged` and `render`, plus `CMaterial::get` and the real material renderer
  vtables.

Inputs and endpoints:

- **Reconstruction inputs.** The pre-step-4 graph shape from the OG-118 world reconstruction
  (`RetailVisibilityWorld::origins`): which constructions exist, and the parent/child
  structure after AddXRef, LOD, CreateStaticBodies and the light move. Also the
  AddXRef/LOD `setPosition`+`setRotation` values and the nodes those steps hid. The oracle
  checks the mapping: 5,212 nodes by class and UID, 0 mismatches. It also checks that real
  BuildRootNodes returns the same 801 billboard roots in the same order.
- **Endpoints.** Soft-float, libm, libc and allocator PLT entries. A recording video driver
  (`getMaterialRenderer` returns the real renderer objects). One fake ITexture per image uri
  (SImage+8, as `bres_texture`). A fake file system. Application/device getters for
  BuildRootNodes.
- **Not modelled.** Lights (they draw nothing) and any game-object scene node that exists
  before step 4.

### Results

| Check | Result |
| --- | --- |
| Draw set and order | 1,354 drawMeshBuffer calls; native 1,354, same (node, buffer) order |
| World matrix | all equal |
| SMaterial words at setMaterial | all equal: word0, type, 4 textures by name, flags .. dirty |
| Mesh-buffer fields `drawMeshBuffer` reads | all equal: primitive, range, 16-bit indices, index values, box, the 5 component arrays, vertex bytes, texcoord scale/bias |
| Compile list | 969 nodes registered, 969 detached and released |
| Billboard subtrees | 801 mesh nodes, 0 visible at compile, 0 compiled |

OG-138's stream had 2,468 draws. The differences:

- **Billboard subtrees.** 1,108 draws from the 801 billboard mesh nodes: none are compiled
  (see "What the original keeps dynamic").
- **Database-path filter.** 6 draws of `Plane01-mesh` in `sign_roadblock_00.bdae`,
  `light_park_00.bdae` and `stage_light_00.bdae`. Their database path contains a filter
  string, so getType returns `emty`. OG-138 filtered on the mesh name.
- **prepareMaterial's setTexture.** The dirty mask of every textured material has bit 1 set
  (0xfe, 0xff for type-15 materials): `SMaterial::setTexture(0, image)` over the ctor's NULL
  word (0x21d7fe), not CMaterial::get (OG-599: get returns at 0x2a2630 with the supplied data).
- **Absent components.** An absent second texcoord set keeps type 6 and an absent colour
  keeps type 1 (CColladaMeshBuffer state). The second texcoord set has a zero scale and
  bias.

`port/build/reviews/OG-144/og137_oracle.py` then reran the full OG-137 comparison on the new
stream: 715 batches, 1,354 segments, 256 cells and 38 cameras, with 0 mismatches.
`tests/retail_batch_grid_fixtures.inc` holds the regenerated construction digest
(0x50b4abcaf69d36dc; OG-237 changed it, see "loadCityPart material flags") and the 38 frame digests. The opening camera digest is now
0x51cf5fe1673f877f: 1 registration, 16 batch draws, 3,132 indices.

| | OG-138 | OG-144 |
|---|---|---|
| Compile draws | 2,468 | 1,354 |
| Registered (compiled) nodes | 2,184 | 969 |
| Database-path filtered nodes / buffers | 408 (by mesh name) | 414 / 414 (never collected) |
| Batches (opaque) | 730 (716) | 715 (701) |
| Vertices / indices | 267,532 / 363,825 | 258,240 / 354,105 |

### What the original keeps dynamic

Every billboard root is hidden when compileBatch runs:

- the `CustomBillboardSceneNode` constructor calls setParent(NULL);
- AddXRef hides LOD level 0 of billboard libraries;
- BuildRootNodes hides each billboard root again.

+0x12c is hierarchical, so no mesh node below a billboard root is compiled. Those nodes
stay attached. Each frame, `updateVisibility` shows the billboard roots that the octree
returns and adds them, with every descendant, to the renderable list (`AddRenderables`
ESNT_ANY sets each one visible). `CustomBillboardSceneNode::OnAnimate` turns the root
toward the camera, and the mesh children register and draw with their current
AbsoluteTransformation. BuildRootNodes reparents the root to the scene root without
changing its relative transform. The oracle's real `updateAbsolutePosition` after the move
reproduces the native load-time absolute matrix of all 801 billboard meshes.

### The 15-surface gap

The gap is OG-138's 2,861 per-node district surfaces against 2,876 registered mesh
buffers. `city_view`'s `appendScene` builds one surface per buffer of each district SNode's
instance mesh. It skips every SNode whose name contains `Plane` or `Jump`, and draws an
xref as its single referenced mesh. The world graph constructs the libraries. The 15
buffers it has in addition:

- 7 district-scene Plane meshes:
  - beverly_hills `Plane04-mesh` (100 vertices);
  - suburbs `Plane01`..`Plane04-mesh`;
  - prison `Plane05`/`Plane06-mesh`.

  CreateStaticBodies runs only for AddXRef libraries, so these stay visible. The original
  compiles them (they are in the 1,354-draw stream).
- 6 `Plane01-mesh` markers of `emty`-typed libraries: sign_roadblock_00, 2x light_park_00
  and 3x stage_light_00. They are never drawn (database-path filter).
- 2 extra meshes of the `china_town.bdae` xref (`Object01-mesh`, `Object02-mesh`). The
  original constructs and compiles them. appendScene draws only `china_town-mesh`.

The per-node district surfaces are not drawn since OG-138, so this affects nothing on
screen. It does affect what they feed: collision, terrain walls and the sampler set. That
code belongs to other tasks.

### drawAll list sorts

`CCustomSceneManager::drawAll` heapsorts its solid list (`heapsort<SDefaultNodeEntry>`
0x29f32d) and its transparent list (`heapsort<STransparentNodeEntry>` 0x29f149). It does so
only when `sWindowWidth` > 800, once per drawAll (bytes +0x1bd/+0x1d1). `nativeInit` and
`nativeResize` store the GL surface size in `sWindowWidth`/`sWindowHeight`; the ELF default
is 854x480. Below that width, both lists keep registration order, in compile mode too.

| Piece | Address | Native |
| --- | --- | --- |
| heapsort/heapsink (not stable) | 0x29f149/0x29f085, 0x29f32d/0x29f26d | `retailHeapsort` |
| STransparentNodeEntry ctor | 0x217331 | `retailTransparentDistance`: `((dx*dx + dy*dy) + dz*dz) + getCameraOffset()`, layer = `getRenderingLayer()` |
| STransparentNodeEntry::operator< | 0x29f005 | `retailTransparentEntryLess`: higher layer first, then larger distance; SMaterial::operator< only on an exact tie when both materials are set |
| SDefaultNodeEntry::operator< | 0x29f205 | `retailSolidEntryLess`: SMaterial::operator< when the materials differ (operator!=), else `getRenderVertexCount(data)` |
| getRenderVertexCount | 0x2a26cd | the mesh vertex count (vtbl+0x24 of the buffer; oracle: 1,354/1,354) |
| SMaterial::operator!= / operator< | 0x20e969 / 0x29ef81 | `retailBatchMaterialNotEqual` / `retailBatchMaterialLess` (updateHashValue first; word0, type<<4\|flags&0x1f, texture pointers, memcmp from +0x28) |

The compile happens with no camera, so the camera position is (0,0,0).
`retailBatchCityStream(city, world, windowWidth)` applies both sorts when the width is above
800.

The sorted compile depends on ITexture addresses: the hash bits come from the texture
pointer and operator< compares pointers. OG-144 checked the port in a control run, with the
oracle's texture objects placed at the native texture ids. At sWindowWidth 854 the
original stream equals the native one (1,354 draws, order and SMaterial words). CTest
fixes that stream's construction digest, 0x32c184729e353000 (OG-237: 0xaeabec9bc7a07470): 110 batches, 81 opaque. On a
device the order also follows the real texture allocation addresses, which the port cannot
reproduce. `assumptions.textureIdentityOrder` counts this.

## loadCityPart material flags (OG-237)

`GS3DStuff::loadCityPart` 0x2df1f5 ends each part, after AddXRef, with
`GS3DStuff::SetMaterialFlag(node, 2, true)`, `(4, true)` and `(16, true)` (0x2df262..0x2df27c);
SetMaterialFlag 0x2dc0ed recurses into every child. This is load step 3, before compileBatch.
`retailLoadCityPartMaterialFlags` (`retail_batch_grid.h`) applies the three `setFlag` calls, and
`retailBatchCityStream` runs it on every compile draw's material. Flag 16 is GL_FOG (FOG.md);
flags 2 and 4 change none of the decoded materials.

`port/build/reviews/OG-237/oracle` copies the OG-144 oracle and executes SetMaterialFlag 0x2dc0ed
(2, 4, 16) over the city parts after the SetMaterialTypeCondition calls:

| Run | Result |
| --- | --- |
| og144_compile.py, 480 | 1,354 draws, same order; SMaterial words at setMaterial all equal |
| same, `OG237_NOFLAGS=1` (negative control) | flags40 differs on 1,354 draws, dirty on 950 |
| og137_oracle.py, 480 | 715 batches, 1,354 segments, 256 cells, 39 cameras: 0 mismatches |
| og144_compile.py, 854 with `OG144_TEXIDS` | 1,354 draws, same order; SMaterial words all equal |
| og137_oracle.py, 854 | 110 batches, 1,354 segments, 256 cells, 39 cameras: 0 mismatches |

The batches (715, 701 opaque; sorted 110, 81 opaque), the segments and every frame digest,
including the opening draw list 0x51cf5fe1673f877f, are unchanged: the flag is set on every
compiled material, so the equality relation is the same, and frame digests hold no material
words. The construction digests change with the material words: 0xc477dc28dae76ffd (was
0x50b4abcaf69d36dc) and, sorted, 0xaeabec9bc7a07470 (was 0x32c184729e353000).

OG-516 reran og137_oracle.py (unicorn 2.1.4) on a `--width 854` dump that adds camera `opening508`, the
OG-508 device-screen opening camera (`opening148` with aspect 569 / 320, 0x3fe3999a): 110 batches, 1,354
segments, 256 cells, 40 cameras, 0 mismatches. `opening508` draws 1 registration, 7 batch draws, 3,498 indices,
digest 0xe42c482f7a1422bf. og516_frustum.py (a copy of og148_frustum.py with that aspect) matched its 33 frustum
words. Evidence: port/build/reviews/OG-516/oracle. The test checks `opening508` on the sorted grid; the 480 grid's
39 fixtures are unchanged.

## Unsupported (throws instead of approximating)

The component throws on:

- dynamic segments (IMeshBuffer byte +8);
- more than 2 texture units;
- material types above 26 (custom renderers);
- buffer overflow after a flush;
- incomplete draws.

The culling-disabled universe path is ported but was not exercised by the oracle.

## Shared file changes

- `retail_visibility.h/.cpp`: `RetailVisibilityWorld::meshBindings` exports, per graph node, the mesh, scene, instance and absolute matrix that the graph already computed. This is read-only extra output.
- `bres_mesh.h/.cpp`: `CityMesh::raw` records the stream offsets and types the decoder already reads, plus each SMeshBuffer range and box. The original component arrays point at these.

## OG-138 changes and production use

### Two corrections found by integration

**Placed-city alpha-reference override.** GS3DStuff::SetMaterialTypeCondition
(0x2dc41d, MATERIAL_MODES.md) runs in loadCityPart and AddXRef. Both run in load
step 3, before compileBatch. For every material whose layer-0 texture is
`props_alpha.tga` or `props_alpha_01.tga`, it sets type 15
(TRANSPARENT_ALPHA_CHANNEL_REF). When the type changes, it also ORs dirty bit 1.
city_view already applied this rule to the per-node surfaces.
`retailBatchCityStream` now applies it before the solid/transparent split and
the SMaterial words, through `placedCityMaterialType`.

**Type 15 renderer.** `CCommonGLMaterialRenderer_TRANSPARENT_ALPHA_CHANNEL_REF::isTransparent`
(0x2cb1c9) returns 0, so the renderer table now marks type 15 as opaque. No
batch used type 15 before the override, so the original-execution comparison
had never exercised this entry. With it, the oracle's opaque count (716) matches
the native one.

Retail result after both corrections:

| | OG-137 | Now |
|---|---|---|
| Batches | 554 | 730 |
| Opaque batches | 460 | 716 |

The stream is unchanged: 2,468 draws, 2,468 segments, 267,532 vertices and
363,825 indices. `port/build/reviews/OG-138/og137_oracle.py` reran the full
comparison on the new dump: all 730 batches, 2,468 segments, 256 cells and 38
cameras, with 0 mismatches. `tests/retail_batch_grid_fixtures.inc` holds the
regenerated construction digest and 38 frame digests.

### Additions

- **`registeredNodes` and `filteredGraphNodes`.** `RetailBatchCityStream` now
  reports the world-graph index of every mesh node the compile registers, and of
  the name-filtered nodes among them. Retail: 2,184 registered nodes, 408 of
  them filtered.
- **`retailBatchFrameDigest`.** The frame digest moved from the test into the
  component. The production smoke test and the fixtures use the same function.
- **Camera `opening`.** The test's camera list ends with `opening`, the
  production opening camera (VISIBILITY.md, "Production integration"). In dump
  mode the test prints the digests instead of enforcing them.

### Production use

`CityStaticBatches` (world_static_batches) builds the stream and grid once at load:

- **Batch surfaces.** For each batch, it appends one CitySurface built from the
  batch SMaterial:
  - type, layer-0 and layer-1 texture names, and `RetailMaterialState` from
    word0, flags, colours and dirty;
  - `primaryStreamPresent` set when color0 exists;
  - the scene-root origin as its sort node.

  A non-identity texture matrix throws.
- **Vertices.** It expands the batch vertices into world-space `CityVertex`
  records:
  - position: float32 x3;
  - tex0/tex1: `s * texScale + texBias` from the int16 pairs;
  - color: the literal color0 RGBA bytes;
  - normal and reflection normal: zero, because the quantized normal slot is
    never written.

  Retail has no reflection batches.
- **Window width.** `sWindowWidth` at load is the modelled surface width (OG-508:
  `retailProcessDeviceScreen().windowWidth`, 854; 480 under the OPENGANGSTAR_OG508_LEGACY_480 diagnostic).
- **Billboards (OG-144).** For each drawable mesh node of a billboard subtree, it appends
  one surface per buffer and a vertex range with the mesh-local vertices. Drawable means
  not `emty`, because render() filters those. Retail has 801 nodes.
- **Each frame.** vulkan.cpp calls `update(camera, tick, elapsedMs, vertices)`:
  - `CustomBillboardSceneNode::OnAnimate` sets the camera-facing rotation of each visible
    root.
  - The absolute matrices of its subtree are recomputed:
    `retailSceneRelative(T, q, S)` for the root (a scene-root child), then
    `retailSceneMultiply(parent, relative)`.
  - The batch grid draws:
    - each draw's u16 indices are copied into the batch's region of one mapped index
      buffer and drawn with `vertexOffset = firstVertex`;
    - opaque group draws go to the solid pass, in order;
    - transparent registrations go to the transparent list.
  - Then come the billboard mesh nodes that the visibility pass returned, in renderable
    order. A node is culled by `isCulled` (SViewFrustum::intersects with the transformed
    SMesh box); otherwise its vertices are posed into the vertex buffer and its buffers
    are queued: solid at once, transparent into the transparent list.
- **Transparent list.** It is heapsorted only when sWindowWidth is above 800 (see
  "drawAll list sorts"). The texture table order stands in for ITexture pointers in the
  SMaterial tie-break. Otherwise it keeps registration order.

The per-node district surfaces that the batch replaces are no longer drawn.
They still feed collision, terrain walls and the district sampler set.

## Session feed (OG-286)

`CityStaticBatches` has a second constructor, fed from the world session. It borrows the objects
of `GS3DStuff::load` step 4: `RetailWorldSession::visibilityWorld()`, `batchStream()`,
`batchGrid()` (a new non-const accessor: the grid node's per-frame records) and `octTree()`. It
builds the same batch vertices, surfaces and billboard records as the City path, and refuses a
grid that was not compiled from the stream it is given.

- It owns no visibility pass. In the session, `GS3DStuff::update` runs
  `GS3DStuff::updateVisibility` (`RetailWorldSession::updateVisibility`, the K23 host).
- `CityStaticBatches::draw(visibility, scene, camera, tick, vertices)` is the drawAll half: the
  grid's OnRegisterSceneNode / render, then the billboard mesh nodes at the stored matrices of
  `scene`, the RetailCityScene whose root walk ran the billboard OnAnimate (OG-378: draw runs none
  of its own; on the session that is `RetailWorldSession::cityScene()`). The City path's `update`
  is its own pass, the billboard roots' OnAnimate on its own RetailCityScene, then the same `draw`.
- `update` and `cityVisibilityHost` throw on a session-fed instance.

`retail_world_session_assets` (`retailStaticCityFeed`, tests/world_session.cpp) compares both over
the retail session: the summary, every batch and billboard vertex, index and surface, and two
frames of the opening camera (`opening148`). The session grid gives the original-oracle draw list
0x51cf5fe1673f877f, equal to the City path's, with the same billboard draws and posed vertices. The
same function checks that the K02 boundary's fog, sky box and sun glow equal the renderer's own
constructions (`render->fog`, `prepareCitySky`).

Not switched:

- vulkan.cpp still uses the City path. It constructs no `RetailWorldSession` (WORLD_LOAD.md, "Not
  done: precise blockers", table A).
- The session's `updateVisibility` stops at the `CreateStaticBodies` 0x2ddf79 bodies over the
  retail world (OG-279), so the test draws the session grid with the City pass's visibility frame.
- `CityVisibilityHost` (world_static_batches) agrees with the K23 host on the step-4 graph (type, IsVisible,
  children; tests/world_session.cpp K23 section). It differs outside it: its `dynamicScene` has
  only the lights and the bullet manager (no sky box, sun glow, objects, Player, Lock or impact
  nodes), and its spawn-point and collision-body callees do nothing. Its renderables are therefore
  the static subset of the original's; it is a consolidation target once the session drives
  production.
