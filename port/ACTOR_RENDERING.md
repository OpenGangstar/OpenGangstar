# RetailActorScene rendering (OG-172)

`retail_actor_scene_draw.h/.cpp` turns one live `RetailActorScene` (the canonical
NPC/vehicle/player scene graph, ACTOR_SCENE.md) into the inputs of the 3D draw: world-space
`CityVertex` streams, 32-bit indices and `CitySurface` records. `SessionFrameRenderer`
(session_frame_renderer.*) takes each draw of the session's video driver, converts an actor's mesh
or skin with `retailActorDrawListMesh` / `retailActorDrawListSkin`, and draws it with the pipelines of
`CityMaterialPipelines` (world_material_pipelines.*), which the static city uses too.

## How the original draws them

* **Collection.** Registration does not recurse; `ISceneNode::OnRegisterSceneNode` 0x272871 is
  `bx lr`.
  * `CSceneManager::collectAllNodes` 0x219535 builds a flat preorder list of every node, with no
    visibility test. It skips nodes whose `getType` is `emty`, `dmmy`, `daen` or `smgr`, so
    RetailActorScene's source/visual containers (`daen`) and `emty` meshes are never listed.
  * `collectAllNodes()` 0x219a89 rebuilds the list only while the manager's +0x3d4 byte is set.
  * `CSceneManager::OnRegisterSceneNode` 0x219ac5 and `CCustomSceneManager` 0x2d7a59 call each
    listed node's vt+0x10 in list order.
* **Registration.** `CColladaMeshSceneNode::OnRegisterSceneNode` 0x2a2a09 handles mesh nodes;
  the collada skin node class inherits it. A mesh node tests its own hierarchical +0x12c
  visibility, needs a mesh, and must not be culled. For each buffer it then:
  1. Sets buffer byte9 to 1.
  2. Calls `onPrepareBufferForRendering(0, driver, i)` on the mesh.
  3. When that returns 4 or 16, calls `registerNodeForRendering(this, material, i+1, pass)`
     with pass 6 or 4. A result of 5 calls mesh vt+0xc. Other results do not register.

  The pass is the node's per-buffer byte +0x174[i]. `onMaterialChanged` 0x2a2dd9 fills it from
  `getMaterialRenderer(type)->isTransparent()`, and registration refreshes it first while the
  dirty byte +0x155 is set. The step-0 preparation is what evaluates the CarFactory eager morph
  (the `CCarMorphingMesh` gate).
* **Render, ordinary node.** `CColladaMeshSceneNode::render` 0x2a2f5d (OG-397: `retailColladaMeshRender`, the one
  owner for actor and city mesh nodes; `retailActorSceneDrawList` draws through it as a `RetailActorMeshDriver`,
  SCENE_MANAGER.md "OG-397"):
  1. Applies a database-path `strstr` filter (`emty`).
  2. Calls `setTransform(WORLD, AbsoluteTransformation)`.
  3. Calls `getMeshBuffer(data-1)`.
  4. Selects the material. When `ReadOnlyMaterials` (+0x154) is set, it uses the buffer
     material; otherwise it uses the node's `CMaterial::get`. The ctor 0x2a2c30 stores 0 there,
     and `setReadOnlyMaterials` 0x2a2699 always stores 1.
  5. Calls `setMaterial`, then `drawMeshBuffer`.
* **Render, skin node.** `irr::collada::CSkinnedMeshSceneNode::render` 0x2b26c9:
  * When skin byte37 (skinning enabled) or byte36 (process buffers present) is set, it calls
    `setTransform(WORLD, IdentityMatrix)`. The software-skinned stream already contains the
    joint absolute matrices, root included.
  * When skinning is enabled and the buffers are absent, it calls
    `onPrepareBufferForRendering(1, ...)` and, if flag 4 was returned,
    `releaseProcessBuffer` after the draw.
  * When both bytes are clear (0x2b27ca): `getType() != 2` or bind-shape byte +0x26 (the ctor's
    `isIdentity` of the bind shape) set: `setTransform(WORLD, AbsoluteTransformation)`; otherwise
    `AbsoluteTransformation * SSkin(+0x70)->bindShape` (operator* 0x2b12e9: the left's
    definitelyIdentity byte copies the bind shape; else rowMatrixProduct34 0x2b0e15).
  * Then `getMeshBuffer(data-1)` (NULL returns), the material as the ordinary node (+0x154), and
    `setMaterial` / `drawMeshBuffer`.
  * OG-402: `retailSkinnedMeshRender` (retail_actor_scene_draw.h) is the one owner, over a
    `RetailSkinnedMeshRender`; the actor adapter reads the skin's process from its scene's
    `RetailActorDeformationPipeline` (`retailActorNodeDeformation`: the nearest root scene above the
    node) and draws the proxy buffer's `RetailDeformationView` through
    `RetailActorMeshDriver::drawSkinMeshBuffer`. The session records it as a `RetailVideoDriverMeshDraw`
    (`Source::actorSkin`, `skinBuffer`); `retailActorSceneDrawList` builds its CityVertex stream.
    `og402_skinned_mesh_render.py` (port/build/reviews/OG-402) runs the original under unicorn;
    `tests/retail_actor_scene_draw.cpp` `skinnedMeshRenderOracle` replays its 13 rows.
* **Draw order.** `CCustomSceneManager::drawAll` 0x2d87a9 draws the solid list, then the
  transparent list. Both are sorted only when `sWindowWidth` > 800 (BATCH_GRID.md).
* **Materials.** The material type is the index into the driver's material-renderer registry
  (OG-168, MATERIAL_RENDERERS.md). Its renderer sets the GL state, and `alphaRefBits`
  0x3f000000 is the alpha-reference cutoff.

## The native path

OG-286c: `retailActorDrawListMesh` and `retailActorDrawListSkin` run the same `Builder::ordinary` /
`Builder::skinned` as `retailActorSceneDrawList`, over the session driver's actor records (SCENE_MANAGER.md
"OG-286c").

`retailActorSceneDrawList(scene, deformation, registry)` follows this contract:

* **Collection phase.** It builds the `collectAllNodes` list over the scene's nodes: preorder,
  no visibility test, skipping `emty`, `dmmy`, `daen` and `smgr`. It does this on every call,
  which matches the original snapshot as long as the manager recollected after the scene's last
  structural change. In the original, a node added after the last `collectAllNodes` does not
  register until +0x3d4 is set again. That manager byte is not modelled. Apart from
  `RetailActorGraph` subtree extraction, RetailActorScene's graph does not change after
  construction. The listed root (`CRootSceneNode::OnRegisterSceneNode` 0x29c495) is left to
  the caller. OG-231 adds the following listed non-mesh types (ACTOR_SCENE.md); any other
  listed non-mesh type throws.
  * A `CustomBillboardSceneNode` (`daer`) inherits the root's registration. With +0x1d8 == 1
    that is the `ISceneNode` no-op. Its mesh children register on their own and are hidden
    until `setBillboardParent`.
  * A `daef` force node registers nothing (0x272871).
  * A `daep` particle node registers through 0x2a6261 **without a visibility test**, with
    `registerNodeForRendering(this, getMaterial(0), 0, 6)`. The pass-6 case of
    `CSceneManager::registerNodeForRendering` (0x219724) calls `isCulled` and then always pushes
    a transparent entry (+0x1c4), whatever the material type; only pass 3 (0x2197d0) tests
    `isTransparent`. `isCulled` is the caller's, like all culling here. render 0x2ab179 does `setTransform(WORLD, identity)` and `setMaterial(getMaterial(0))`.
    For N > 0 particles it draws `RetailParticleSystem::renderData` (4N vertices, 6N indices).
    The view is the active camera's view matrix, or identity with no active camera. That is
    the 4-argument `retailActorSceneDrawList(..., activeCameraView)`; the 3-argument form
    throws for a particle draw. The vertices are `CityVertex` records (`primaryStreamPresent`), and the material is the node's (`material` state).
  * A `lght` node throws. `CLightSceneNode` registration and render are unported.
* **Registration phase.** For each listed mesh node with `visible()` (the hierarchical
  +0x12c), it sets `RetailActorSceneMesh::setBufferByte9(i, 1)` per buffer and makes the real
  step-0 `RetailDeformationMesh::prepare(0, i)` call. A plain mesh returns the literal 16.
  The pass is the node's +0x174 cache (`RetailActorMaterialPasses`, OG-234): while +0x155 is
  set (construction, and every `notifyMaterialChanged` of `GS3DStuff::SetMaterialType` 0x2dc0a5),
  `refreshRetailActorMaterialPasses` runs `onMaterialChanged` 0x2a2dd9 over the registry (a NULL
  renderer caches 0) and clears it. Each `Registration` names its drawAll list
  (`transparentList`), and the surface goes into that list; the surface's renderer and
  pipeline come from the live type. The two differ after `setChildrenMaterialType` 0x2f7c71 (no
  notification) or when a material shared with another node changes (MATERIAL_RENDERERS.md
  "Material type setter").
* **Render phase.** It walks solid entries, then transparent entries:
  * **Ordinary nodes** transform the resource's current streams (`loadedSourceStreams`, else
    the decoded geometry) by `node.absolute()`.
  * **Skin nodes** read the deformation process view: `prepare(1)` when enabled and not
    present, and `release` after a flag-4 result. Their vertices are used as is (WORLD = I).
* **Surface fields:**
  * The material comes from the node's `RetailActorMaterial::current()`.
  * The type is selected through `retailSelectVulkanMaterial`, which must return
    `RetailVulkanMaterialPath::cityMaterial`.
  * The transparency must match `cityMaterialTransparent`.
  * The alpha cutoff is `alphaRefBits`, and the alpha function must be GL_GREATER.
  * The sort node's origin is the node's absolute translation, and its layer is
    `node.renderingLayer()`.

The following cases throw:

* A skin with no deformation pipeline.
* A disabled skin with no process buffers (the 0x2b27ca branch).
* An ordinary mesh node over a morph resource.
* Registration result 5.
* An unregistered type, or a type without a city Vulkan path.
* A reflection material without a current normal stream.
* An index outside the prepared range.

In the session the scene manager's `drawAll` registers the nodes and calls their render
(SCENE_MANAGER.md). Each drawMeshBuffer becomes a `RetailVideoDriverMeshDraw`, and
`SessionFrameRenderer::prepare` writes its vertices and u32 indices into a buffer that the device reads.

## Equivalence evidence

`retail_actor_scene_draw_test --assets` compares each model's actor draw list against a second,
independent build of the same model from the decoded BRES scene, at the rest pose.

The comparison covers:

* Surface count.
* Texture/mode/index identity.
* Texture bindings and transforms.
* `tintAndCutoff`.
* `primaryStreamPresent`.
* All `RetailMaterialState` words, which give identical `cityFragment` and pipeline inputs.
* Exact UV/colour/UV1 per index.
* World positions.

It runs over both Player models and all 21 CarFactory vehicle models (log:
`port/build/reviews/OG-185/rev2_draw_assets.log`). Results:

* **All 23 models:** maximum position, normal and reflection-normal difference 0, and no surface
  diverges. This includes every vehicle interior and body skin and the limo's `wheel_front_right`.
* **Nonfinite vertices:** the limo's body skin has 96 vertices, [408,456) and [495,543), whose
  source influences total zero. The original arithmetic (`CColladaSkinnedMesh::skin`,
  SKINNING.md) leaves them nonfinite. The test checks the vertex streams: a vertex
  is nonfinite exactly when it is such a zero-weight skin vertex, and the limo's ranges are
  exactly these two.
* **Triangles with nonfinite vertices:** every triangle that uses a nonfinite position is left out
  (`cityAppendDrawnTriangles`, SKINNING.md "Zero-weight vertices"). The test requires:
  * no drawn index reaches a nonfinite position;
  * 32 triangles are dropped on the limo body, none elsewhere.
* **Shadow layer:** the shadow's first render child gets layer 1 from its owner, which performs
  `setRenderingLayer(1)` (Character via `RetailActorGraph::registerShadow`, Vehicle
  `setupSceneNode`). After that write, every layer matches.

Synthetic contracts (ctest `retail_actor_scene_draw`) cover:

* The skin preparation flags, WORLD identity, release after flag 4, and that the stream is the
  live morph/skin output.
* Ordinary absolute transforms and sort origin.
* Hidden mesh nodes and a hidden container: the container's mesh is still collected, fails its
  own hierarchical visibility test, and keeps the byte9 0 that the hide wrote.
* The registry alpha reference and additive transparency.
* Rejection of an unsupported type (id 18), an unregistered registry, and a missing pipeline.

The opening smoke pins the digests of the session's 3D frames, which hold the actor draws
(`naturalActorFrame`, `naturalSkinFrame` in session_smokes.cpp). They are digests of the draw commands and
their inputs, not of pixels.

## Limits

* **Culling.** `retailActorSceneDrawList` does not apply `CSceneManager::isCulled` or the
  `CRootSceneNode::OnRegisterSceneNode` 0x29c495 box test. In the session the scene manager does (SCENE_MANAGER.md).
* **The `ReadOnlyMaterials` branch.** No ported actor operation calls `setReadOnlyMaterials`.
* **Mesh result 5** at registration throws. No mesh of the game returns it.

## Back-face culling (OG-754)

`CCommonGLDriver::setBasicRenderStates` 0x2c6661 reads two flags of the SMaterial (+0x28) before each draw: 0x200 alone culls
back faces, 0x400 alone front faces, both cull every face, and without either GL_CULL_FACE is off. `genericDriverInit` 0x2c7c05
sets `glFrontFace(GL_CCW)`. `GS3DStuff::SetCulling` 0x2dc079 has nothing to do with it: it sets the camera culling of a scene node.
The two flags come from words +56 and +60 of a BRES material; word +68 of its effect clears both. Of the 1366 materials in
the game data 1142 cull back faces, 224 cull nothing and none culls front faces.

Flag 0x80 is GL_DEPTH_TEST. Two scenes clear it: the blood splash (`Character::showBloodSplash` 0x2f3182) and the Lock's
arrows, which are therefore seen through what stands before them. Without the test OpenGL writes no depth either.

The session draws every city batch, city mesh, actor, particle, trail and bullet trace accordingly:
`RetailMaterialState::pipelineVariant` gives bit 0 for a material that culls back faces and bit 1 for one without the depth test,
and each material mode has the pipelines it needs. It throws for what no material of the game asks for: flat shading (flag 1
clear), culled front faces, and an opaque material that tests the depth but does not write it. The sky box and the sun glow have
their own pipelines. The state is a part of every SMaterial comparison (`SMaterial::matches` 0x2b6485), so nothing is left over
from the draw before, and no original code turns the winding of a mirrored node.

The 3D digest of the session's smokes contains the render states each draw's pipeline was created with
(`CityMaterialPipelines::pipelineStates`): culling and front face, depth test, mask and function, and blending. It also contains
the states of the samplers of its two textures (`samplerStates`, OG-758; TEXTURES.md, "Texture parameters").

A culled face must be turned the right way first. The glow of an Item (`gloweffects.tga`) is one quad of a
`CustomBillboardSceneNode`, whose OnAnimate 0x2f800d turns its front to the camera. The session did not run that OnAnimate, and
with culling the glows disappeared. `RetailGameBillboardFactory` now makes the scene's root such a node
(`RetailActorScene::makeRootBillboard`), as `CGameBillboardFactory::createScene` 0x2fc25d does.
