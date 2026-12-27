# Sky box, sun and material color tracks (OG-132)

`retail_sky.h/.cpp` ports the game's `CustomSkyBoxSceneNode` and the two sun billboards.
`bres_animation` decodes the Collada material color tracks and `retail_animation` samples and
applies them. Original reference: `libsanangeles.so`, SHA-256
`b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`.

## CustomSkyBoxSceneNode

GS3DStuff::load creates the sky at step 7 (`0x2dfb15`):
`new CustomSkyBoxSceneNode(getTexture("./backgroundTex.tga"), sunNode, 0)` between
`setOption(16, false)` and `setOption(16, true)`, root `addChild`, then
`setRotation(quaternion::set(-pi/2, 0, 0))`. `sunNode` is step 4's
`city->getSceneNodeFromUID("sun_dummy-node")`. In the supplied data that node is in
`santa_monica.bdae` and `santa_monica_lite.bdae`, both at (-70649, -88895.8, 7196.5).

There is no time-of-day model. The colors change only through
`PlayerTest::switchContext` 0x301a75: Context1 sets the sky texture to NULL and calls
`setSkyColor(true)`; the other contexts restore the loaded texture and call
`setSkyColor(false)`. Both calls happen only when the texture changes. Load step 9 switches to
Context0 with the texture already set, so production keeps the constructor state.

| Function | Address | Port |
| --- | --- | --- |
| ctor | 0x2f96e9 | `RetailSkyBox::RetailSkyBox` |
| setSkyColor | 0x2f84c9 | `RetailSkyBox::setSkyColor` |
| render | 0x2f9591 | `RetailSkyBox::render` |
| OnRegisterSceneNode | 0x2f8495 | pass 2 when visible (constant) |
| getType / getMaterialCount | 0x2f8479 / 0x2f8491 | `'sky_'` / 1 |

What the constructor does, in order:

1. Automatic culling is turned off and the box is reset to (0,0,0).
2. The material gets type 28 and flags 4, 2, 256 and 16 turned off.
3. The texture fields +0x26 and +0x27 are set to 1, dirtying +0x38 masks 4 and 8. This happens
   before and after `setTexture(0)`.
4. The band colors are written:

   | Band | Constructor | `setSkyColor(true)` | `setSkyColor(false)` |
   | --- | --- | --- | --- |
   | c0 (top) | 0x96ffeb32 | 0xff37525f | 0x96ffeb32 |
   | c1 | 0xfffff2a0 | 0xff7399b1 | 0xfffff2a0 |
   | c2 | 0xffffffff | 0xff96d2dc | 0xffffffff |
   | c3 (bottom) | 0xffe1b88c | 0xffffffff | 0xffffffff |

   GL reads SColor byte 0 as red, so constructor c3 is RGB (140, 184, 225).
5. Forty-four S3DVertex are written, all with normal (0,1,0):
   - rings of eight at y = -783.75 (c3), 261.25 (c2) and 1306.25 (c1), with UVs;
   - the 1306.25 ring again (c1) and the 4560 ring (c0), with zero UVs;
   - four floor corners at y = -783.75 (c3).

   `setSkyColor` rewrites all 44 vertices, with the middle rings at 783.75 and 2090 instead.
   Vertices 44 and 45 keep the default S3DVertex fields. Their color word is never written.
6. Eighty-four 16-bit indices are written, referencing vertices 0 to 43.
7. The sky-box sun is created: `addBillboardSceneNode(NULL, 10x10, 0, -1, white, white)`
   with `add-sun.tga`. It gets type 13, flag 4 on, flags 2/128/256/512 off and size 1024. Its
   position is `normalize(anchor) * 1000` (normalize 0x20a2d1). It is hidden and made a child
   of the active camera.

`render`:

1. The world matrix is the node's absolute transformation with the camera's absolute position
   as its translation. It is passed to `setTransform(ETS_WORLD)`.
2. The sun is repositioned, then gets `updateAbsolutePosition(false)` and `render(0)`. That call
   only updates its vertices: the sky-box sun is never drawn.
3. The world matrix is passed again, then `setMaterial`.
4. `drawVertexPrimitiveList(vertices, indices, 46, 28, EVT_STANDARD, triangles, 16-bit)` draws
   the sky, then the driver's flush slot runs.

The visible sun is the step-8 glow: `add-glow.tga`, type 13, flags 2/128/256/512 off, size
2048 and position `normalize(sun) * 1000`. It has rendering layer -1, is visible and is a
child of the camera (`retailCreateSunGlow`).

### Render state

`og132_glstate.py` executes the original `setBasicRenderStates` 0x2c6661 with GL logging:

- **Sky material:** depth test on (LEQUAL), depth mask off, `glCullFace(BACK)` enabled,
  lighting off.
- **Glow material:** depth test off, depth mask off, culling off.
- **Fog (OG-237, FOG.md):** the sky ctor turns material flag 16 off, so setBasicRenderStates
  disables GL_FOG for the sky box; the glow keeps the default (bit clear) and is not fogged
  either. Both draws keep stageState bit 64 clear in city.frag.

The custom renderer's `getVertexAttributeMask` 0x2d6abd returns 0x15. Its `onSetMaterial`
0x2d6af1 binds stage 0, applies the basic states and selects `GL_DECAL`. It issues no blend
call.

Type 28 resolves to the custom renderer by registration order:

1. `COpenGLESDriver` registers 27 built-in renderers, indices 0 to 26 (MATERIAL_MODES.md).
2. `Application::Init` calls `MenuManager::setup`, then `RenderFX::Initialize`, whose GameSWF
   render handler registers index 27.
3. `GS3DStuff::load` stage 0 registers `Application::s_materialRenderer`, index 28.

This ordering came from the decompiled call order. OG-168 confirms it by executing the original
registration code (MATERIAL_RENDERERS.md). All three textures
are ATCA DDS files, so they have an RGBA base and DECAL blends by texture alpha.

## Original-execution comparison (sky)

`port/build/reviews/OG-132/og132_sky.py` reuses the OG-118 Unicorn Emu, which provides
IEEE soft-float, libm and allocator endpoints. It replays
`retail_sky_test --assets <dir> --dump`.

The original code that runs is:

- the sky ctor, `setSkyColor` and `render`;
- the CBillboardSceneNode ctor and render;
- `ISceneNode::setMaterialTexture`, `setPosition` and `updateAbsolutePosition`;
- `quaternion::set` and `setRotation`;
- the real root `ISceneNode` ctor.

The endpoints are:

- `Application::GetInstance`;
- the device getters;
- the driver's `getTexture`, `setTransform`, `setMaterial`, `drawVertexPrimitiveList` and
  flush, all logged;
- the scene manager's `addBillboardSceneNode` (its arguments are checked) and
  `getActiveCamera`;
- the camera's position, target, up, absolute matrix and `addChild`;
- the anchor's `getPosition`.

| Corpus | Words | Content | Result |
| --- | --- | --- | --- |
| sky | 76,226 | 12 cases of ctor, `setSkyColor(true/false)`, texture NULL/restore and 48 renders. Each state carries the box, indices, all 46 vertices, the colors, the material, the texture fields and the full sun billboard. Renders include no driver, random world and camera matrices, and a zero view. | equal |
| retailSky | 68,970 | the same operations with the retail `sun_dummy-node` and 10 more anchors | equal |
| skyRelative | 16 | the step-7 absolute matrix through the real root, `setRotation` and `updateAbsolutePosition` | equal |

A negative control flipped one bit in each of the three corpora, and the oracle reported
exactly those 3. The digests are in `tests/retail_sky_fixtures.inc` (`retail_sky` and
`retail_sky_assets`).

## Material color tracks

`constructAnimation` 0x297495 switches on SChannel+8. Executing it for properties 0 to 49
gives:

| Properties | Track class |
| --- | --- |
| 21 | `CColorCommonVirtual` diffuse whole color |
| 22 / 23 / 24 / 25 | diffuse red / green / blue / alpha |
| 47 to 49 | ambient |
| 1 to 5, 9 to 16, 20, 26, 28 to 46 | transform, weight, image-list, visibility, transparency and float tracks |
| 0, 6 to 8, 17 to 19, 27 | NULL |

Across all 359 BRES files, the material color tracks are exactly 7:

| File | Property | Keys |
| --- | --- | --- |
| `car_light_00.bdae` | 25 | 6 |
| `car_light_01.bdae` | 25 | 6 |
| `p_explosion_00.bdae` | 21 | 34 |
| `p_fire_00.bdae` | 25 | 31 |
| `p_sand_00.bdae` | 25 | 21 |
| `p_sand_01.bdae` | 25 | 21 |
| `p_smoke_00.bdae` | 21 | 101 |

There are no texture-transform (UV) tracks and no ambient, emissive or specular color tracks.

`CAnimationTrack::applyValue(int, void*, bool)` 0x28dc6d runs this sequence:

1. **Key search.** A binary search selects the rightmost key with time <= t (key 0 before the
   first). This is the existing library-track search.
2. **Exact key.** An exact key, the last key, a false argument or sampler selector 0 applies
   key k alone.
3. **Interpolation.** Otherwise it computes `float(int32(t - t0)) / float(int32(t1 - t0))`,
   clamped to [0,1], and applies (k, k+1, amount).
4. **Value.**
   - **Whole color:** `SColor::getInterpolated` 0x228a19. For each byte, a + t*(b - a) is
     computed in float, clamped to [0,255] and truncated.
   - **Component track:** 0x298fc5. The byte is `trunc(float(a0) + t*float(a1 - a0))`.
5. **Base word.** Before writing, every variant copies four bytes from `*(SAnimation+0x20)`.
   A component track keeps the other three bytes from that copy. Red, green, blue and alpha
   are bytes 0, 1, 2 and 3.
6. **Material.** The result goes to the material's current color84 with the
   `GS3DStuff::SetColor` mutation (`RetailMaterialState::setColor(c, 0)`): mask 8, and the
   color-material tracking rules.

`CResFileManager::postLoadProcess` (0x2ae14e to 0x2ae1e0) sets the runtime layout:

- SAnimation+0x1c becomes `getAnimationTrackEx` 0x2949f9.
- The sampler source indices become pointers.
- SAnimation+0x20 keeps the relocated file pointer.

In the retail files that pointer is the next record. For the particle tracks the copied word
is 4. For `car_light_0x` the copied word is itself a relocation, so the original RGB bytes
are the low bytes of a heap address. `CityColorAnimationTrack` keeps `baseWord` and
`baseRelocated`. `retailColorTrackBaseWord` adds a load address. `postLoadProcess`
does not write SAnimation+0x20 or the word behind it (0x2ae0a9, whole function read for OG-675), and
the original's `applyValue`, executed on `p_fire_00` after it, writes 04 00 00 and the track's alpha
(PARTICLES.md "OG-675").

## Original-execution comparison (tracks)

`og132_color.py` loads each retail BRES at 0x0a000000 and applies its relocations and the
postLoadProcess animation fixup. It then runs the actual `constructAnimation` and
`applyValue` on an original `SMaterial`, in two variants: default, and with `setFlag(4,false)`.
The key-only value runs on a fresh material. This path does not use the native decoder.
Synthetic SAnimation records cover:

- 20 tracks: properties 21 to 25, four variants each;
- negative times, an equal adjacent time, a single key, and selector 0.

| Corpus | Words | Content | Result |
| --- | --- | --- | --- |
| retailColor | 138,330 | 7 tracks; 7,685 times (every ms from first-40 to last+40, plus the int32 extremes); 2 materials | equal |
| syntheticColor | 95,832 | 20 tracks, 2 materials | equal |
| unsortedColor (OG-376) | 270,000 | 60 tracks (properties 21 to 25, selector 1 and 0) over unsorted, equal and wrapping key arrays; 225 times (-60..160 ms and the int32 extremes); 2 materials, plus the key `applyValue(int, void*, int&, bool)` 0x28da89 stores and its color | equal |

A negative control with 2 flipped words reported exactly 2. Digests:
`tests/retail_material_animation_fixtures.inc`.

OG-376: the original never validates the key order. Its search (0x28dc88..0x28dcac, the same loop in
0x28da89 and the weighted 0x28d89d) starts at lo = 1 and never compares key 0, and its two clamps turn
the +-inf amount of an equal-time bracket into 0 or 1. The native search and clamps
(`retail_animation.cpp` keyIndex / bracketKeys) are that loop. The unsortedColor corpus comes from
`port/build/reviews/OG-376/og376_color.py`, which is og132_color.py plus that section. A one-word
negative control reported exactly 1.

## Production use

- **Sky:**
  - `prepareCitySky` reads the anchor, builds the node and the step-7 matrix, and reserves 46
    vertices and 84 indices.
  - Each frame, `updateCitySky` runs `RetailSkyBox::render` with the frame's camera eye and
    target. The CameraManager camera has no parent and keeps its identity rotation, so its
    absolute matrix is the translation of the eye.
  - The vertices are transformed by the returned world matrix on the CPU.
  - The sky draws first in the render pass. Its pipeline uses depth test LEQUAL, no depth
    write, back-face culling, no blending and shader mode 28 (GL_DECAL over the vertex color).
- **Sun glow:** posed with `retailCameraChildAbsolute` and `RetailIrrBillboard::render`, then
  drawn additive (SRC_ALPHA, ONE) with no depth test or culling. It joins the transparent list
  last, with its node origin and layer -1.
- **Car lights:**
  - Each light effect's alpha track sets the current-color alpha byte of the light surfaces'
    material state through `setAlpha`.
  - These materials have word0 bit0 set, so the original `setupArrays` selects their primary
    stream (`usesVertexColors`, MATERIAL_STATE.md). The animated color never reaches the
    primary color.
  - The stream alpha is therefore no longer multiplied by the animated opacity.

## Limits

- **Draw order:** `CCustomSceneManager::drawAll` 0x2d87a9 was not executed. That the sky pass
  (pass 2) draws before the solid list follows Irrlicht's pass order. The glow's position in
  the transparent list is approximate.
- **Blend state:** the blend state left before the sky draw is not modelled. The custom
  renderer sets none, so it is taken as disabled.
- **Sampler (OG-758, resolved):** the sky texture fields +0x26/+0x27 are its wrap modes. The value 1 that the
  constructor writes is GL_CLAMP_TO_EDGE, and the session samples backgroundTex.tga so (TEXTURES.md, "Texture
  parameters"). It shows where two sides of the box meet. The former city game still repeats it.
- **Context1:** no production PlayerTest switches context, so `setSkyColor` and the NULL
  texture are not wired into vulkan.cpp. Shader mode 28 supports the disabled stage.
- **Particles:** resolved by OG-160. The former `sampleCityDiffuseColor` path differed from
  the original track bytes on all five particle colour tracks (for example `p_smoke` at
  1,516 of 3,334 integer milliseconds). `retail_particles` now feeds the particle
  DiffuseColorTrack through `sampleRetailColorTrack`, matching the original
  `CAnimationTrackEx::getValue` 0x28e5f9 consumer (see PARTICLES.md).
- **Car-light RGB:** the RGB of the car-light current color is address-dependent and is not
  reproduced. Only the alpha byte is applied.
- **Rasterization:** GPU rasterization and the CPU sky transform are not claimed bit-identical
  to the original.
