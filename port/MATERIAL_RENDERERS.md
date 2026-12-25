# Material-renderer registry (OG-168)

`port/retail_material_renderer.{h,cpp}` ports the video driver's material-renderer array
(`CNullDriver::MaterialRenderers`, driver `+0x48`) and the three original code paths that fill
it. A material type (`SMaterial::MaterialType`) is an index into this array. The renderer at
that index sets the GL state for the draw in `onSetMaterial`. In the port, the renderer class
selects the Vulkan pipeline that reproduces this state.

## Original code

| Function | Address | Behaviour (ported) |
| --- | --- | --- |
| `CNullDriver::addMaterialRenderer(renderer, name)` | `0x2c28cd` (driver vt+0x150) | A null renderer returns -1 (`0x2c2980`). Otherwise `Name = name`. With a null name, if the count is at most 26 (`0x2c296e`), the name is `sBuiltInMaterialTypeNames[count]` (`0x47a9c8`); otherwise it is the empty string. Then `push_back`, `renderer->grab()` and return `count - 1`. |
| `CNullDriver::addAndDropMaterialRenderer` | `0x2bf921` | Calls vt+0x150 `(renderer, 0)`, then `drop()`. |
| `getMaterialRenderer` / `getMaterialRendererName` / `getMaterialRendererCount` | `0x2c077d` / `0x2c1031` / `0x2c0779` (vt+0x154/0x15c/0x158) | Uses an unsigned bounds check and returns null when out of range. Elements are 36 bytes, with the renderer at element `+0x20`. |
| `setMaterialRendererName` | `0x2c1eed` | Applies only when 26 < id < count. |
| `COpenGLESDriver::createMaterialRenderers` | `0x2d00e1` | Makes 14 `addAndDropMaterialRenderer` calls and 13 vt+0x150 calls. One LIGHTMAP object is registered 7 times and one UNSUPPORTED object 6 times; each is dropped once. |
| `render_handler_irrlicht` ctor | `0x3cb8d4..0x3cb9b0` | Clears slot `+0x234`. For every id whose name is `MaterialRenderer_GameSWF`, it fetches and grabs the renderer and stores the id at `+0x238`, so the last match wins. If nothing matches, it creates `MaterialRenderer_GameSWF` and registers it under that name. |
| `Application::Init` | `0x2d5742..0x2d5798` | Executes `Application::s_materialRenderer = new CCustomMaterialRenderer_VERTEX_COLOR_ALPHA`. |
| `GS3DStuff::load` stage 0 | `0x2dfbea..0x2dfbfe` | Executes `driver->addMaterialRenderer(Application::GetMaterialRenderer(), 0)` and discards the id. |

Start-up runs the driver constructor, then `Application::Init` with `RenderFX::Initialize`
(the render handler). The first world load follows. This gives the id table below. A second
`GS3DStuff::load` registers the same custom object again as id 29, 30, and so on. The sky box's
literal type 28 (`CustomSkyBoxSceneNode` ctor) still resolves to the custom renderer, because
ids are only appended.

## Id table

| Id | Name | Original class | isTransparent | Mask | Vulkan path |
| ---: | --- | --- | :-: | --- | --- |
| 0 | solid | `CCommonGLMaterialRenderer_SOLID` | 0 | 0x15 | city pipeline 0 |
| 1 | solid_2layer | `..._SOLID_2_LAYER` | 0 | 0x35 | none (throws) |
| 2 | solid_2layer_decal | `..._SOLID_2_LAYER_DECAL` | 0 | 0x35 | none |
| 3 | lightmap | `..._LIGHTMAP` (shared object) | 0 | 0x35 | city pipeline 3 (OG-027) |
| 4..9 | lightmap_add, _m2, _m4, _light, _light_m2, _light_m4 | `..._LIGHTMAP` (same object) | 0 | 0x35 | none |
| 10 | detail_map | `..._DETAIL_MAP` | 0 | 0x35 | none |
| 11 | sphere_map | `..._SPHERE_MAP` | 0 | 0x17 | none |
| 12 | reflection_2layer | `..._REFLECTION_2_LAYER` | 0 | 0x37 | city pipeline 12 |
| 13 | trans_add | `..._TRANSPARENT_ADD_COLOR` | 1 | 0x15 | city pipeline 13, sun-glow pipeline |
| 14 | trans_alphach | `..._TRANSPARENT_ALPHA_CHANNEL` | 1 | 0x15 | city pipeline 14 |
| 15 | trans_alphach_ref | `..._TRANSPARENT_ALPHA_CHANNEL_REF` | 0 | 0x15 | city pipeline 15 |
| 16 | trans_vertex_alpha | `..._TRANSPARENT_VERTEX_ALPHA` | 1 | 0x15 | none (particles convert 16 to 25 first) |
| 17 | trans_reflection_2layer | `..._TRANSPARENT_REFLECTION_2_LAYER` | 1 | 0x37 | city pipeline 17 |
| 18..23 | normalmap_*, parallaxmap_* | `..._UNSUPPORTED` (shared object) | 0 | 0 | none |
| 24 | onetexture_blend | `..._ONETEXTURE_BLEND` | 0 | 0x15 | none |
| 25 | trans_texture_vertex_alpha | `..._TRANSPARENT_TEXTURE_VERTEX_ALPHA` | 1 | 0x15 | city pipeline 25 |
| 26 | 2d_alpha | `..._2D_ALPHA` | 1 | 0x15 | none |
| 27 | MaterialRenderer_GameSWF | `MaterialRenderer_GameSWF` | 0 | 0x15 | GameSWF raster (`menu_swf` / `menu_raster`) |
| 28 | (empty) | `CCustomMaterialRenderer_VERTEX_COLOR_ALPHA` | 0 | 0x15 | sky DECAL pipeline (`city.skyPipeline`, `city.frag` mode 28) |

## Ids the game reads back

* `SMaterial::MaterialType` literals in the game code: 0, 13, 25 (vehicle and NPC
  `SetMaterialType`), 15 (`SetMaterialTypeCondition`), 14 (billboards), and 28 (sky box).
  `CMaterial::prepareMaterial` selects 0, 3, 12, 13, 14 and 17. Particles select 13 and 25.
  All of these have a Vulkan path.
* The render handler's `+0x238` (27) selects the GameSWF renderer for menu drawing. The native
  menu raster draws GameSWF itself, with the state of the renderer that `s_material` selects
  (OG-177, "GameSWF blend modes" below).
* The id returned for the custom renderer is discarded. No game code reads it.

## Material type setter

OG-234 (`retail_actor_material.h`). The type a RetailActorScene material draws with is its one
SMaterial +4 word, `RetailActorMaterial::type()` (the `CityMaterial::mode` the renderer reads; no
host keeps a second copy). The material is the scene's root-library CMaterial, shared by UID between
the nodes that bind it, so a type stored through one node is seen by every node that shares it.

| Original | Native | Behaviour (disassembly) |
| --- | --- | --- |
| `ISceneNode::setMaterialType` 0x2729b9 | `setRetailActorNodeMaterialType` / `RetailActorMaterial::setType` | For i < `getMaterialCount()` (vt+0x98, re-read each pass): a different type is stored at `getMaterial(i)` +4 and bit 0 of the dirty word +0x58 is set. The node's own materials only. |
| `CColladaMeshSceneNode::notifyMaterialChanged` 0x2a26c1 | `notifyRetailActorMaterialChanged` | Byte +0x155 = 1. Only the mesh classes (`CColladaMeshSceneNode`, `collada::CSkinnedMeshSceneNode`, `CModularSkinnedMeshSceneNode`, `CustomSkinnedMeshSceneNode`) have it at vt+0x9c; every other class (particle systems included) inherits `ISceneNode::notifyMaterialChanged` 0x217305, `bx lr`. |
| `GS3DStuff::SetMaterialType` 0x2dc0a5 | `setRetailActorMaterialType` | When `getMaterialCount()` != 0: setMaterialType, then vt+0x9c. Then every child in `getChildren()` order, whatever the count. |
| `CustomBillboardSceneNode::setChildrenMaterialType` 0x2f7c71 | `setRetailActorChildrenMaterialType` | setMaterialType on the node, then every child. No notification. |
| `CColladaMeshSceneNode::OnRegisterSceneNode` 0x2a2a09 (+0x155 test) / `onMaterialChanged` 0x2a2dd9 | `refreshRetailActorMaterialPasses` (called by `retailActorSceneDrawList`'s registration) | For a visible node with a mesh, while +0x155 is set: +0x158 = +0x15c = 0; the +0x174 `core::array<char>` takes `getMeshBufferCount()` entries; for i < the node's CMaterial count (`ReadOnlyMaterials` +0x154 is 0) byte i = `getMaterialRenderer(type)` non-NULL and `isTransparent()`, counting +0x158 (transparent) or +0x15c (solid); then +0x155 = 0. Registration uses pass 6 when byte i is set, else 4. |

The ctor 0x2a2c38 and `prepareMaterial` 0x2a2d0e set +0x155, so a node's first registration always
caches its pass (`RetailActorMaterialPasses::changed` starts true). Consequences the port keeps:

* `Lock::Lock` stores type 14 through `setChildrenMaterialType`, before the billboard ever
  registers: its first registration caches type 14's transparent pass.
* A type stored without a notification (setChildrenMaterialType, or a material shared with a node the
  call did not reach) leaves that node's pass stale until it is notified: the surface draws with the
  new type's renderer and pipeline in the old drawAll list (`RetailActorDrawList::Registration::
  transparentList`, which vulkan.cpp's actor queue follows).
* A type without a registered renderer caches pass 4 (solid); the surface itself then throws (no
  city Vulkan path).

Callers: `RetailWorldNpcHost::setMaterialType` (NPC fade 25, `NPC::clean` 0),
`RetailWorldVehicleScene::setMaterialType` (K08: the Vehicle calls with 25, 13 and 0),
`RetailLock` (14). `getMaterial(i)` is `CMaterial::get` 0x2a2625. Its effect-image sync (+0x18 / +0x28,
dirty bit 1) never runs with the supplied data: +0x18 is always NULL, so get returns at 0x2a2630
(OG-599, ACTOR_MATERIAL.md). It would write neither the type (+4) nor dirty bit 0, so the setter's
results do not depend on it. The sorts' word image adds prepareMaterial's setTexture bit 1 for a
textured layer 0 (`retailActorMaterialWords`); dynamic CImage replacement is not modelled
(ACTOR_MATERIAL.md), and nothing in the Vulkan path reads an actor material's dirty word.
`ReadOnlyMaterials` (+0x154) stays 0: no game code calls `setReadOnlyMaterials` 0x2a2699.

Validation: `retail_actor_material_test` compares 24 rows of 38 words (per-buffer registration pass,
+0x155, +0x17c, +0x174 bytes, +0x158 / +0x15c per mesh node, type and dirty word per material) with
the original code executed under unicorn (`tests/retail_actor_material_type_original.inc`,
`port/build/reviews/OG-234/og234_oracle.py`) over a three-mesh scene with shared materials, covering
repeated, unnotified, hidden-node and unregistered-type cases. `retail_actor_scene_draw_assets`
draws a retail vehicle through SetMaterialType(25), setChildrenMaterialType(0) and
SetMaterialType(0); `retail_lock_assets` draws the targeted lock billboard as type 14.

## State each renderer sets (original execution)

`port/build/reviews/OG-168/og168_oracle.py` runs the original code under Unicorn. It covers
`createMaterialRenderers`, `addMaterialRenderer`, the render-handler name search (twice), two
stage-0 registrations, a null registration, and every renderer object's `isTransparent`,
`getVertexAttributeMask`, `onSetMaterial` and `onUnsetMaterial`.

The test conditions are as follows:

* GL entry points are logged.
* `disableTextures` (`0x2c6fd9`), `setTexture` (`0x2c6df5`) and the driver's virtual slots are
  logged endpoints.
* The driver's texture-env cache is empty, with `+0x1b0` = `GL_TEXTURE0`.
* The material and the last material are the default `SMaterial` (`0x20e7ed`), with type = id
  and reset = 1.

The distilled lines are `port/tests/retail_material_renderer_original.inc`. The
`retail_material_renderer` test compares them literally with
`retailMaterialRendererDump`, so every field below is checked:

| Class | onSetMaterial | Texture units | Blend | Alpha test | Stage-0 env | onUnsetMaterial |
| --- | --- | ---: | --- | --- | --- | --- |
| SOLID | 0x2cbea9 | 1 | none | none | MODULATE | none |
| SOLID_2_LAYER / _DECAL, REFLECTION_2_LAYER | 0x2cddb1 / 0x2cdb3d / 0x2ccdf5 | 2 | none | none | through driver vt+0x30 | vt+0x30 |
| LIGHTMAP | 0x2cd151 | 2 | none | none | 3..6 REPLACE, 7..9 MODULATE | vt+0x30 |
| DETAIL_MAP | 0x2ccfa1 | 2 | none | none | (driver) | unit 1 MODULATE |
| SPHERE_MAP | 0x2cb23d | 1 | none | none | none | none |
| TRANSPARENT_ADD_COLOR | 0x2cbfc5 | 1 | SRC_ALPHA, ONE | none | MODULATE | disable BLEND |
| TRANSPARENT_ALPHA_CHANNEL | 0x2cd64d | 1 | SRC_ALPHA, 1-SRC_ALPHA | none | COMBINE (RGB modulate, alpha replace texture) | disable BLEND |
| TRANSPARENT_ALPHA_CHANNEL_REF | 0x2cd4a9 | 1 | none | GREATER 0.5 | COMBINE | disable ALPHA_TEST |
| TRANSPARENT_VERTEX_ALPHA | 0x2cd991 | 1 | ONE, 1-SRC_ALPHA | none | COMBINE | MODULATE, disable BLEND |
| TRANSPARENT_REFLECTION_2_LAYER | 0x2ccc31 | 2 | ONE, 1-SRC_COLOR | none | (driver) | disable BLEND |
| UNSUPPORTED | 0x2d072d | 0 | none | none | none (log only) | none |
| ONETEXTURE_BLEND | 0x2cc6e1 | 1 | from MaterialTypeParam (default ZERO, ZERO) | none | COMBINE | MODULATE, disable BLEND |
| TRANSPARENT_TEXTURE_VERTEX_ALPHA | 0x2cbf29 | 1 | SRC_ALPHA, 1-SRC_ALPHA | none | MODULATE | disable BLEND |
| 2D_ALPHA | 0x2cc945 | 0 (setTexture 0) | SRC_ALPHA, 1-SRC_ALPHA | none | MODULATE | disable BLEND |
| MaterialRenderer_GameSWF | 0x3cbc95 | 2 | by `int(MaterialTypeParam)` (cases 3, 4, 13); the default case passes `(this, lastMaterial)` | none | (driver) | none |
| CCustomMaterialRenderer_VERTEX_COLOR_ALPHA | 0x2d6af1 | 0 (setTexture 0) | none | none | DECAL | MODULATE |

Every class except UNSUPPORTED calls `setBasicRenderStates` (services vt+0x23c).

## Vulkan mapping

* `cityMaterialModeSupported` and `cityMaterialTransparent` (`bres_material.cpp`) now come from
  the registry: a built-in id whose class has the city path, and that class's `isTransparent`.
  They return the same values as before for every id. The test checks ids 0..63.
* `vulkan.cpp` creates `city.materialPipelines[type]` for each supported built-in type. Each
  blend factor is the renderer's `glBlendFunc` factor (`glBlendFactor`). The sun-glow pipeline
  takes the trans_add factors. The sky pipeline checks that the custom class has the sky DECAL
  path and no blend. The resulting Vulkan state is the same as before. For mode 17, the alpha
  factor `ONE_MINUS_SRC_ALPHA` is the alpha-channel value of GL's `ONE_MINUS_SRC_COLOR`.
* `retail_batch_grid.cpp`'s mask and transparency table is replaced by the registry records.
* `retailSelectVulkanMaterial(registry, type)` maps a registered id to its Vulkan path and throws
  for an unregistered id and for a class with no Vulkan path. Only the tests call it today: city
  draws still index `city.materialPipelines` by type directly (see below).

## Classes without a Vulkan path (throw when selected)

None of these is selected by retail data or game code that the port reaches. Each class's
original state is listed in the table above.

* **SOLID_2_LAYER (1), SOLID_2_LAYER_DECAL (2), DETAIL_MAP (10)**: two texture units. Their
  stage-1 combiners are set through driver vt+0x30 and the extension-dependent branches, which
  the zeroed oracle driver does not take. They need a driver-state oracle first.
* **LIGHTMAP 4..9**: the same object as type 3. OG-027 implements only the type-3 equation.
  Under a zeroed driver, 4..6 set stage-0 REPLACE and 7..9 set MODULATE. The stage-1 scale and
  add variants go through the driver.
* **SPHERE_MAP (11)**: one unit, sphere texgen (mask 0x17).
* **TRANSPARENT_VERTEX_ALPHA (16)**: `glBlendFunc(ONE, ONE_MINUS_SRC_ALPHA)` with COMBINE
  alpha from the primary color. Particles convert it to 25 first.
* **UNSUPPORTED (18..23)**: the original only logs.
* **ONETEXTURE_BLEND (24)**: blend factors unpacked from `MaterialTypeParam`.
* **2D_ALPHA (26)**: the 2D path. The native UI has its own pipelines.

## GameSWF blend modes (OG-177)

### How a blend mode reaches MaterialTypeParam

* `place_object_2::read` 0x3b7258 reads the PlaceObject3 blend byte with `read_u8` (0x3b7754) into
  the effect, and `display_list::add_display_object` / `move_display_object` copy the effect's
  first word to the character's `+0x118` (0x3adf96 / 0x3ad8e8). The id is the raw SWF id
  (0 and 1 normal, 2 layer, 3 multiply, 4 screen, 5 lighten, ..., 13 overlay, 14 hardlight).
* `character::get_blend_mode` 0x3a9de5 walks from the character up the parent chain (+0x84) and
  keeps the last nonzero `+0x118` it meets: the outermost ancestor with a mode wins.
* `sprite_instance::display` 0x3d2ed5 is the only caller of the render handler's
  `set_blend_mode` (vt+0x30, 0x3d2f2a..0x3d2f3c), before the display list. Shapes, texts and
  buttons never select a mode; they draw under the mode the last displayed sprite selected (it
  is not restored when a sprite's display list ends).
* `render_handler_irrlicht::set_blend_mode` 0x3cadd5 works on the static `s_material`
  (0x4bcae4). It does nothing while `MaterialType` is 0. For modes 3, 4 and 13 (mask 0x2018) it
  sets `MaterialType = +0x238` (27) and `MaterialTypeParam = float(mode)`; every other mode sets
  `MaterialType = 25` (TRANSPARENT_TEXTURE_VERTEX_ALPHA) and keeps the parameter.
* Other writers of `s_material.MaterialType`: `begin_display` sets 25 every frame (0x3cc5dc);
  `begin_submit_mask` sets 0 (SOLID) for the mask pass (0x3cc9b0); `end_submit_mask` sets 25
  (0x3cd0cc); `disable_mask` sets 25 only while an outer mask stays active (0x3ccff0), the
  outermost disable keeps the current type. So a mask inside a multiply sprite returns the masked
  content to type 25.
* `fill_style::apply` 0x3caeb1: a solid fill clears the material texture (no texture is bound);
  a bitmap fill binds the bitmap texture with white material colour and the fill colour in the
  vertex colours.

### onSetMaterial 0x3cbc95 per int(MaterialTypeParam)

`port/build/reviews/OG-177/og177_oracle.py` runs the original onSetMaterial (with the original
`disableTextures` and `setTexture`), the type-25 onSetMaterial before it and `set_blend_mode`
under unicorn. `tests/menu_raster_oracle.inc` is its fixture.

| int(MaterialTypeParam) | glBlendFunc | GL_TEXTURE1 | Result per channel (s: unit-0 colour, a: its alpha, d: destination) |
| --- | --- | --- | --- |
| 3 (multiply) | DST_COLOR, ONE_MINUS_SRC_ALPHA (literals 0x3cbfb8 / 0x3cbfbc) | COMBINE | `s' * d + d * (1 - a)` |
| 4 (screen) | ONE, ONE_MINUS_SRC_COLOR (r7 = 1, literal 0x3cc4ac) | COMBINE | `s' + d * (1 - s')` |
| 13 (overlay) | DST_COLOR, ONE (literal 0x3cc22c, r6 = 1) | COMBINE | `min(1, s' * d + d)` |
| any other | `glBlendFunc(this, lastMaterial)` (0x3cbd26) | none | the previous draw's factors |

* The "variants" of case 4 (0x3cc44c..0x3cc45a) are the cache-hit tails of the three cases,
  which jump into the shared tail 0x3cbcfe: 0x3cc44c belongs to case 13, 0x3cc452 to case 4 and
  0x3cc458 to case 3. Each case has one factor pair.
* The three cases set the active unit's TEXTURE_ENV_MODE to MODULATE, select GL_TEXTURE1
  (`MultiTextureExtension` 0x412e68 is the constant 1) and set COMBINE: COMBINE_RGB MODULATE of
  PREVIOUS/SRC_ALPHA and PREVIOUS/SRC_COLOR, COMBINE_ALPHA REPLACE of PREVIOUS/SRC_ALPHA, then
  RGB_SCALE 1.0. Unit 1 is bound to the material texture (setTexture(1, TextureLayer[0])), so it
  is enabled only for bitmap fills and glyphs: there `s' = s * a` (the colour is premultiplied
  before the blend). A solid fill disables both units and `s' = s`.
* The default case passes the registers that still hold `this` and `lastMaterial`: they are not
  GL enums, GL raises GL_INVALID_ENUM and keeps the factors. `set_blend_mode` never selects type
  27 with another parameter, so the case is unreachable from GameSWF; the raster keeps the
  previous factors as GL does.
* The default case also re-enables GL_BLEND and sets RGB_SCALE 1.0, nothing else.

### Native raster (`menu_raster.cpp`)

* The fork's `sprite_instance::display` calls `gameloft_sprite_display_blend_mode`
  (`cmake/gameswf/gameloft_extensions.cmake`, `gameswf_ext.cpp`): the original
  `get_blend_mode` walk over the fork's characters, then the render handler's
  `gameloft_set_blend_mode`. The fork's own per-shape `bitmap_blend_mode` is ignored: the original
  passes no blend mode to fill styles.
* The raster keeps `s_material` (`RetailGameSwfMaterial`, `retailGameSwfSetBlendMode`) and the
  GL blend-factor state across draws and frames. A colour draw takes the renderer of
  `s_material.MaterialType` from the driver registry (`retailCreateMaterialRenderers` and
  `retailRenderHandlerMaterialRenderer`, so 27 is the GameSWF renderer): type 25 uses that
  class's record (SRC_ALPHA, ONE_MINUS_SRC_ALPHA, the earlier source-over, bit-identical); type 27
  uses `retailGameSwfMaterialState(int(MaterialTypeParam))`. Each channel is
  `min(255, (s * Fs + d * Fd + 127) / 255)` in 8 bits; the GL_TEXTURE1 premultiply is
  `(s * a + 127) / 255`. The menu frame is opaque, so DST_COLOR is the background plus everything
  drawn before (the background `MenuRuntime::draw` receives is the whole destination).
* **In-game text layer.** `drawOverlay` rasterises into a transparent layer that presentCity
  composites over the city later as straight alpha (`layer * a + city * (1 - a)`). A multiply
  (`d * (s' + 1 - a)`), screen or overlay draw scales the destination per channel, which one
  colour and one alpha per pixel cannot express. The destination needed is the city frame,
  which exists only on the GPU. The exact composition is: carry, per pixel and channel, the
  pair `(m, k)` with `result = city * m + k` through the draws (every factor pair above is affine
  in d), then let presentCity compute `city * m + k`; GL also clamps after each draw, so mode 13
  and a solid mode-3 draw (`s + 1 - a > 1`) are exact only with the city pixel itself. Both need
  presentCity to sample the city frame in the composition, a `vulkan.cpp` change outside this
  task. Until then, a GameSWF mode on the overlay layer throws. No retail SWF uses one (below).

### Retail usage

`menu_raster_test --assets <dir>` walks `menu.swf` and `newmenu.swf` with the fork's loader
stream (the zlib inflater, `open_tag` / `close_tag`, the fork's matrix and cxform readers, nested
DefineSprite tag lists) and reads the blend byte of every PlaceObject3 (70) and DefineButton2 (34)
record. (Wrapping the fork's tag loaders is not possible: `register_tag_loader` asserts that a
tag is registered once.) `menu.swf`: 14 PlaceObject3, none with a blend mode; `newmenu.swf`: 89
PlaceObject3, none with a blend mode; no DefineButton2 in either. Every retail placement draws
under type 25, so the retail menu frames are unchanged.

## Production status and limitations

* `RetailSessionHost::addMaterialRenderer` now registers `applicationMaterialRenderer` in the
  `materialRenderers` owner. Both are new `RetailSessionOwners` fields. The production
  executable does not yet build a session (OG-151). When it does, it must call
  `retailCreateMaterialRenderers` at driver creation and `retailRenderHandlerMaterialRenderer`
  where the menus initialise GameSWF, before the first load. The session test does this and
  checks that type 28 is the custom renderer after step 0.
* The Vulkan renderer holds no registry instance. Its pipelines are selected by the built-in
  table, which is fixed because nothing registers before `createMaterialRenderers`. The sky
  box selects the custom-class pipeline directly.
* The oracle stubs the driver. Texture-stage state that the renderers set through the
  `CCommonGLDriver` cache or extension flags is not covered (REMAINING_MATERIALS.md covers
  modes 3, 12 and 17). The GameSWF blend depends on MaterialTypeParam and is compared per parameter by the OG-177 oracle. `setBasicRenderStates`
  is covered separately (SKY.md, `og132_glstate.py`).
* The handler and custom renderer reference counts are modelled. Destruction
  (`deleteMaterialRenders` `0x2c2785`) is not ported because the driver lives until exit.
