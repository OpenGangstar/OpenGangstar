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
  menu raster draws GameSWF itself. Known divergence: onSetMaterial 0x3cbc95 picks glBlendFunc by
  `int(MaterialTypeParam)` (case 3: DST_COLOR, ONE_MINUS_SRC_ALPHA; case 13: DST_COLOR, ONE;
  case 4: several variants), but `menu_raster.cpp` discards `bitmap_blend_mode` and always draws
  source-over. Tracked as OG-177.
* The id returned for the custom renderer is discarded. No game code reads it.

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

* `cityMaterialModeSupported` and `cityMaterialTransparent` (`city_assets.cpp`) now come from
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
  modes 3, 12 and 17). The GameSWF blend is dynamic and is not compared. `setBasicRenderStates`
  is covered separately (SKY.md, `og132_glstate.py`).
* The handler and custom renderer reference counts are modelled. Destruction
  (`deleteMaterialRenders` `0x2c2785`) is not ported because the driver lives until exit.
