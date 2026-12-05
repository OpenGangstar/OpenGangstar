# Fixed-function fog (OG-237)

The original draws its 3D world with OpenGL ES 1.1 linear fog. The single owner of the driver fog
state is `RetailVideoDriverFog` (OG-191, `world_host_boundary.h`), the port of
`CCommonGLDriver::setFog`. `retail_fog.h/.cpp` composes the step-12 call over the loaded profile
and holds the GL ES equations over that state and the material GL_FOG test. The city pipeline
(`shaders/city.vert`, `shaders/city.frag`, set up by `vulkan.cpp`) evaluates the equations for
every draw whose material enables GL_FOG; the sky box, the sun glow, particles without a material
state and the 2D menus and HUD are drawn unfogged (below).

Original reference ELF: `games/gangstar-wch/baselib/libsanangeles.so`, disassembled with
`llvm-objdump --mcpu=arm1136jf-s`.

## The fog state

### Who calls setFog

`IVideoDriver::setFog` is virtual slot +0xe8. A scan of the code found two callers:

- `CCommonGLDriver::genericDriverInit` at 0x2c7e92. It passes the driver's stored defaults
  before any world exists.
- `GS3DStuff::load` step 12 at 0x2e042a (WORLD_LOAD.md). It passes
  `SColor` bytes `a0 da ff ff` (word 0xffffdaa0), `true` (linear), `profile+4 - 13000`,
  `profile+4 + 10000`, `1e-5` (0x3727c5ac), `false`, `false`.

`retailSessionFog` (OG-167, `retail_session.h`) holds the step-12 values. On the Android build,
step 0 selects record 0 of `PhonePerformanceProfiles.gmap`: `+0 = 8000`, `+4 = 18000`. So the
fog runs from 5000 to 28000.

### What setFog sends to GL

`CCommonGLDriver::setFog` 0x2c54d1 first calls `CNullDriver::setFog`, then issues these GL calls
(literal pool 0x2c55c0..0x2c55e8):

| Condition | GL calls |
| --- | --- |
| linear | `glFogf(GL_FOG_MODE, 9729.0f)` (GL_LINEAR), `glFogf(GL_FOG_START, start)`, `glFogf(GL_FOG_END, end)` |
| not linear | `glFogf(GL_FOG_MODE, 2048.0f)` (GL_EXP), `glFogf(GL_FOG_DENSITY, density)` |
| always | `glHint(GL_FOG_HINT, pixelFog ? GL_NICEST : GL_FASTEST)` |
| always | `glFogfv(GL_FOG_COLOR, c)`, where `c[i]` = `__aeabi_i2f(SColor byte i) * 0x3b808081` |

Byte 0 of the packed word is red. For the step-12 color the result is
(160, 218, 255, 255) scaled by 0x3b808081, which gives the floats 0x3f20a0a1, 0x3f5adadc,
0x3f800000 and 0x3f800000 (0.627, 0.855, 1, 1): light blue.

`rangeFog` reaches only `CNullDriver`; no GL call uses it. The step-12 hint is `GL_FASTEST`.

`RetailVideoDriverFog::setFog` (OG-191) stores the CNullDriver fields and applies these calls to
its GL state (`glMode`, `glStart`, `glEnd`, `glDensity`, `glHint`, `glColor`), which starts at the
GL ES 1.1 initial values; OG-191 checked it against original execution
(`tests/world_host_boundary_oracle.inc`). The production session reaches it through
`RetailSessionHost::setFog` and `RetailWorldSessionBoundary::applyFog`. `retailWorldLoadGlFog`
gives the city renderer the same state: a fresh `RetailVideoDriverFog` given `setFog` with
`retailSessionFog(profile +4)`, exactly as `applyFog` passes it. It throws when step 0 has not
run.

## Which draws are fogged

`CCommonGLDriver::setBasicRenderStates` 0x2c6661 calls `glEnable(GL_FOG)` (0x0b60, built as
`0xb6 << 4`) exactly when the material's `flags40` has bit 0x10. Otherwise it calls
`glDisable(GL_FOG)`. With a full reset this happens at 0x2c6808..0x2c681a. Without one, the bit
is compared against the last material at 0x2c6900..0x2c6912, which gives the same GL state.
`SMaterial::setFlag(16, ...)` (MaterialFlag16) stores the bit, and the `SMaterial` default
(`flags40` 0x387) has it clear. `retailMaterialFogEnabled` reads the bit.

Producers that set the bit (`GS3DStuff::SetMaterialFlag(node, 16, true)`, which recurses into
every child):

| Producer | Native state |
| --- | --- |
| `GS3DStuff::loadCityPart` 0x2df1f5 (0x2df262..0x2df27c: flags 2, 4, 16 after AddXRef). Covers every district part, its AddXRef libraries and billboard meshes. | `retailLoadCityPartMaterialFlags` (`retail_batch_grid.h`): applied by `retailBatchCityStream` to every compile-draw material, and to the billboard mesh surfaces. See "Static city" below. |
| `LevelObject` scene creation and `grabSceneNode`, highlights | `retail_level_object.cpp` (`setRetailActorMaterialFlag(root, 16, true)`) |
| PlayerTest, NPC shadow, weapons, blood | `retail_player_object.cpp`, `retail_actor_animation.cpp`, `retail_weapon_manager.cpp`, `retail_character.cpp` |
| `CustomSkyBoxSceneNode` ctor 0x2f96e9 | turns 16 **off** (SKY.md): the sky is never fogged |
| step-8 sun glow billboard | leaves the default: not fogged |

The 2D path does not fog. `CCommonGLDriver::setRenderStates2DMode` 0x2c79f8 applies the
driver's 2D material (driver+0x4e4) through the material renderer. The driver ctor builds that
material with the `SMaterial` ctor 0x20e7ed (the GOT call at 0x2caa1e), so `flags40` is 0x387
and the fog bit is clear. The menus and the HUD (`overlay()` in `vulkan.cpp`, stageState 0) stay
unfogged.

### Static city

`retailLoadCityPartMaterialFlags` is the one encoding of loadCityPart's three `SMaterial::setFlag`
calls (2, 4, 16, each true, through `RetailMaterialState::setFlag`, so flag 16 also ORs dirty
mask 1). `retailBatchCityStream` applies it to each compile draw's material before the
SetMaterialTypeCondition override, as load step 3 precedes compileBatch. On the decoded
materials flags 2 and 4 change nothing (flags40 mask 2 and word0 mask 1 are set); 16 is set on
every compiled material, so the batch equality relation, the batches and the draw list are
unchanged (715 batches, 701 opaque; static-city draw-list digest 0x51cf5fe1673f877f and all 39
frame fixtures unchanged). The material words, and so the construction digest, change.

The original-execution oracle (`port/build/reviews/OG-237/oracle`, copied from OG-144) now
executes `GS3DStuff::SetMaterialFlag` 0x2dc0ed (2, 4, 16) over the city parts after the
SetMaterialTypeCondition calls; the new construction fixtures in
`tests/retail_batch_grid_fixtures.inc` / `tests/retail_batch_grid.cpp` come from that run
(BATCH_GRID.md, OG-237).

CityStaticBatches (city_view) resolves the billboard mesh surfaces from the decoded materials
itself, not from the stream. `vulkan.cpp` applies the same `retailLoadCityPartMaterialFlags` to
them after construction and checks that every batch surface already carries flag 16.

## The equation

GL ES 1.1 section 3.8, `GL_LINEAR`: `f = (end - c) / (end - start)`, clamped to [0, 1]. The
fragment color becomes `C' = f * C + (1 - f) * Cf` for R, G and B. Fog leaves alpha unchanged.

- **The distance `c`.** It is the eye-coordinate distance, which ES allows to approximate by
  `|z_e|`. The original enables no range fog. The city camera matrix's w row is the unit view
  axis with `-dot(eye, axis)` (`cityCameraMatrix`), so `gl_Position.w` is `z_e`. `city.vert`
  uses `abs(gl_Position.w)`.
- **Per vertex.** The original sets `GL_FOG_HINT` to `GL_FASTEST`. Under the GL hint rules this
  allows the implementation to compute fog per vertex and interpolate it. `city.vert` computes
  `f` per vertex, and the factor is interpolated perspective-correctly.
  - Within one triangle `z_e` varies linearly in eye space, so this matches a per-fragment `f`
    except where a triangle crosses the start or end and the clamp applies.
- **Fog input.** The input `C` is the clamped texture-environment result, so
  `city.frag` clamps before blending.
- **Transparent and additive materials.** The blend happens before the framebuffer blend, as in
  GL. Fog therefore also tints transparent and additive sources.

### Plumbing

The camera's far plane is 9000 (CameraManager / GS3DStuff::load). The largest visible fog
weight is `1 - (28000 - 9000) / 23000 = 0.174`, and geometry within 5000 is unchanged.

- `vulkan.cpp` loads `PhonePerformanceProfiles.gmap` with `retailLoadPerformanceProfile` next to
  the sky setup and stores `retailWorldLoadGlFog(profile)` in `CityRender::fog`. No second fog
  constant or GL state exists: the specialization constants, the CPU equations and the pixel
  checks read `glStart`, `glEnd` and `glColor` of that `RetailVideoDriverFog`.
- `prepareCityPipeline` passes start and end as `city.vert` specialization constants 0 and 1,
  and the color RGB as `city.frag` constants 2..4. It throws when the state is missing or not
  `GL_LINEAR`.
- `cityFragment` sets stageState bit 64 from `retailMaterialFogEnabled`, and the draw paths keep
  it (`cityMaterialStageBits`).

## Validation

- `retail_fog_test` (with `--assets`) checks the following against literal GL ES 1.1 and ELF
  values:
  - the step-12 RetailVideoDriverFog state (CNullDriver fields and GL state, exact color float
    bits); the setFog branches themselves are OG-191's original-execution test
    (`world_host_boundary_test`);
  - the clamped linear factor at 0, 4999, 5000, 9000, 16500, 27999, 28000 and 40000, and the
    blend;
  - the step 0 to step 12 composition and the retail record 0;
  - the material flag, `retailLoadCityPartMaterialFlags` (flags40 0x397, dirty mask 1), and that
    the sky box and sun glow are unfogged.
- The production GPU pixel checks (`verifyCityMaterialPixels`, opening smoke test) add four fog
  cases, compared with the CPU equations: eye distance 4000 (unchanged), 16500 (`f = 0.5`),
  30000 (the fog color), and 30000 without flag 16 (unchanged). The count goes from 48 to 52.
- `port/build/reviews/OG-237/` holds before/after frame dumps of the opening smoke test.
  - Changed pixels move toward (160, 218, 255) with a per-pixel `f` between about 0.82 and 1.
  - Near actors and ground are unchanged.
  - The sky and the menu frame are bit-identical.

### city_view preview surfaces and vehicle effects (OG-238)

- **Preview surfaces.** `appendScene` sets flag 16 (`RetailMaterialState::setFlag`) on the
  resolved material of every LevelObject surface: the placed opening actors (`LevelObject::Load`
  0x3170ea, `LevelObject::grabSceneNode` 0x316ca2), the ambient NPCs (`NPC::grabSceneNode`
  0x2fd952), the checkpoint and payphone markers (`Transformation::grabSceneNode` 0x3078ba) and
  the vehicle highlight (`LevelObject::showHighlight` 0x316d68). The exception is a Vehicle's
  `shadow-node` subtree: `Vehicle::setupSceneNode`, which `SceneNodeManager::grab` runs before the
  0x316ca2 recursion, moves it to the device root (VEHICLE.md step 6), so it stays unfogged.
  `cityLevelObjectFogged` encodes that rule. The car_light pool scenes are grabbed and attached by
  `Vehicle::grabSceneNode` after its `LevelObject::grabSceneNode` call (0x3104b6), so they stay
  unfogged.
- **Vehicle effects.** `Explosion::loadExplosion` 0x32f668 sets flag 2 off (0x32f68e) and 16 on
  (0x32f698) on `s_explosion` (p_explosion_00), `cityLoadExplosionMaterialFlags`. The
  p_smoke_00 / p_fire_00 pool scenes (`findOrCreatePool` 0x32268c, `Pool::extend` 0x3225bc) get
  no flag 16. The effect draw reads the bit from the scene material.
- Scan (direct calls, GOT-indirect `SMaterial::setFlag` calls, `flags40` stores): flag 16 is
  passed only at 12 direct calls (loadCityPart 0x2df27c, Character::bindAnimation 0x2f24f8,
  showBloodPuddle 0x2f2d10, showBloodSplash 0x2f3178, PlayerTest::switchContext 0x301d10,
  LevelObject 0x316ca2 / 0x316d68 / 0x3170ea, Explosion::loadExplosion 0x32f698,
  Weapon::loadWeaponFlash 0x3305fa, Weapon::Load 0x3307aa, Trail::CreateMeshSceneNode 0x348e6e
  off) and at the GOT-indirect `SMaterial::setFlag(16, false)` calls of the
  `CustomSkyBoxSceneNode` ctors (0x2f9840, 0x2fabf0). No code stores `flags40 | 0x10` directly,
  and the collada material decode (`CMaterial::prepareMaterial`,
  `CParticleSystemSceneNode::prepareMaterial`) never passes 16. Virtual `IMesh::setMaterialFlag`
  calls were not resolved.

## Open

- **Pool history.** `SceneNodeManager::drop` never detaches (SCENE_POOL.md). A re-grabbed pooled
  vehicle scene can still carry an earlier grab's smoke/fire/light children, which the next
  0x316ca2 recursion fogs. The port models only the first grab (the opening).
- **Flags 2 and 4.** LevelObject also sets flags 2 and 4 on the preview surfaces, and the Vehicle
  Load / setupSceneNode flags (0x400, 0x200, 4) are not applied there. They change lighting and
  vertex-color selection, not fog, and they are part of the transparent tie-break words.
