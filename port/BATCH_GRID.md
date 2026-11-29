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

- `collectAllNodes` (0x219535) collects the scene root in preorder. It skips nodes of type `emty`, `dmmy`, `daen` and `smgr`.
- The `drawAll` root argument is ignored.
- `CColladaMeshSceneNode::OnRegisterSceneNode` (0x2a2a09) requires `IsVisible` (+0x12c) and a mesh. It then registers once per mesh buffer, with data `i+1`, using pass 4 (solid) or pass 6 (per-buffer transparent byte +0x174).
- While compiling, `CCustomSceneManager::registerNodeForRendering` also records nodes for passes 3, 4 and 6.
- In compile mode `drawAll` renders the solid list, then the transparent list, both in registration order with no sorting. After rendering, it detaches each compiled node whose reference count is 1 (CleanParents).
- `CColladaMeshSceneNode::render(i+1)` (0x2a2f5d) skips every mesh whose name contains `car_light`, `light_park`, `light_street`, `stage_light` or `sign`.
- Otherwise `render` calls `setTransform(WORLD, AbsoluteTransformation)`, then `setMaterial`, then `drawMeshBuffer(buffer i)`.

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

## Compile draw stream: a reconstruction, not original execution

The original only executed the batch, driver and runtime code on this stream. The stream comes from `retailBatchCityStream` and has not been compared with an original `collectAllNodes` and `drawAll` run over a constructed scene. It follows these rules:

- **Node order.** `collectAllNodes` preorder: the city subtree, then the billboard roots that BuildRootNodes moved to the scene root. Lights draw nothing.
- **Visibility.** `SetVisibility(city, true)` runs after BuildRootNodes, so city mesh nodes are visible. Nodes that BuildRootNodes hid inside moved billboard subtrees stay hidden.
- **Pass.** The pass is taken from `cityMaterialTransparent(mode)`. This stands in for the +0x174 per-buffer byte and the mesh's vtbl+0x2c kind (4 or 16), which are not established.
- **Name filter.** It uses `CityMesh::name`. The original reads the string at mesh+8+0x10, which is not established.
- **SMaterial words** come from `CityMaterial`: RetailMaterialState word0, flags, colours and dirty mask; `mode` as the type; textures; and texture transforms as layer matrices (none in retail). This is counted as `assumptions.materialFromCityMaterial`; `CMaterial::get` was not executed.
- **Vertex arrays** are the serialized BDAE streams. `CityMesh::raw` (new) gives exact offsets, types and the texcoord transforms.
- **Mesh buffer fields.** The buffer range is SMeshBuffer +32/+34 (start, last+1), and the box is +36.
- **World matrix.** The AbsoluteTransformation from the OG-118 graph (`RetailVisibilityWorld::meshBindings`, new), with `definitelyIdentity` false.
- **Initial driver state.** Texture matrix slots start as identity with the flag set, and the dynamic buffer starts zero-filled. The original's prior state at load step 4 is not modelled. Stale-slot bytes (1,070,128 bytes, listed in `undefinedMask`) are therefore zero-based in both oracle and native.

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
- `city_assets.h/.cpp`: `CityMesh::raw` records the stream offsets and types the decoder already reads, plus each SMeshBuffer range and box. The original component arrays point at these.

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

`CityStaticBatches` (city_view) builds the stream and grid once at load:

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
- **Each frame.** vulkan.cpp calls `update(camera, tick, elapsedMs)`, copies
  each draw's u16 indices into the batch's region of one mapped index buffer,
  and draws it with `vertexOffset = firstVertex`:
  - opaque group draws go to the solid pass, in order;
  - transparent registrations go to the transparent list.

The per-node district surfaces that the batch replaces are no longer drawn.
They still feed collision, terrain walls and the district sampler set.
