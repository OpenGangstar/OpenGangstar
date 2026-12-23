# Particles and trails (OG-152)

The retail particle effects are BRES scenes (`p_smoke_00`, `p_fire_00`, `p_explosion_00`,
`p_blood_00`, `p_sand_00`, `p_sand_01`) whose SEmitter records become
`irr::collada::CParticleSystemSceneNode`s driving Gameloft's `irr::ps` particle system. The stock
`irr::scene::CParticleSystemSceneNode` (emitters/affectors, 0x27b1b9..0x27da25) is only created by
`CSceneManager::addParticleSystemSceneNode` 0x218811 and its own `clone`; no retail data reaches it
and it is not ported. Tire skid marks are `Trail`/`TrailMgr`. There is no separate Gameloft
smoke/fire pool: vehicle smoke/fire and the weapon explosion are the same BRES particle scenes.

## Files

| Native | Original |
| --- | --- |
| `retail_particles.*` `retailParticleSettings` | `CParticleSystemSceneNode::initParticleSystem` 0x2acb41 (SEmitter -> named parameters) |
| `RetailParticleSystem::init` | `IParticleSystem::init` 0x2a62e1, `initGenerationModel` 0x2a8ff5, `initPEmitterModel` 0x2a7aad, `PDBox::PDBox(float,float,float)` 0x20a649 |
| `RetailParticleSystem::update` | `IParticleSystem::update` 0x2a638d: `generateParticles` 0x2a8ee1; `initPColor` 0x2a8289, `initPSize` 0x2a8109, `initPPosition` 0x2a79a1 (`PDBox::transform` 0x20c241, `PDBox::generate` 0x209d31, `PSRandom::RandVec` 0x209c21), `initPMotion` 0x2aa3b5 (`rotateXYBy` 0x254f81, `rotateYZBy` 0x274e01, `rotateXZBy` 0x254ec1, `normalize` 0x20a2d1), `initPLife` 0x2a83a9; `applyPColor` 0x2a77bd, `applyPSize` 0x2a67b9, `applyPMotion` 0x2a7d05, `applyPLife` 0x2a9051 (`AgeNKillCheck`, `remove_if`) |
| `RetailParticleSystem::onAnimate` | `collada::CParticleSystemSceneNode::OnAnimate` 0x2a7189 (`update(ui2f(ms) / 1000)`) |
| `RetailParticleSystem::renderData` | `PRenderDataBillboardModel::getRenderData` 0x2aa7a1 (CPSQuadMeshBuffer 36-byte vertices, 6 indices per particle) |
| `PSRandom` in `RetailParticleSystem::rand` | `PSRandom::Rand` 0x209bc9 (seed 123456789, reset by `init`) |
| `retail_trail.*` `RetailTrail` | `Trail::Init` 0x348ef1 / `CreateMeshSceneNode` 0x348cfd (index pattern), `Update(v,v,bool)` 0x348ba5, `AddPoint` 0x348a61, `BuildPoint` 0x348735, `Update()` 0x3485f1, `ModifyLife` 0x348491, `SetSegmentWidth` 0x348489, `SetLastAddedPoint` 0x3484e5, `CleanUp` 0x3484f5 |
| `RetailTrailManager` | `TrailMgr::Init` 0x349189, `AllocTrail` 0x349231, `FreeTrail` 0x349051, `Update` 0x3490f9, `SetSegmentWidth` 0x349121, `CleanUp` 0x349149 |
| `city_particles.*` | city adapter only: `cityParticleSystem`, `cityParticleWorld`, `cityParticleParameter`, `cityParticleBirthRate`, `cityParticles`. The old approximate `CityParticleSimulation`, `sampleCityDiffuseColor` and `cityParticleColor` are removed (OG-160). |
| `cityParticleSystem` DiffuseColorTrack hook | `CAnimationTrackEx::getValue(SAnimation const&, int, void*, int&, bool)` 0x28e5f9 (track vt+0x3c as `applyPColor` calls it): `sampleRetailColorTrack(track, timeMs, true, baseWord)` over `readCityColorAnimationTracks` (OG-160) |
| `cityParticleParameter` / `cityParticleBirthRate` | CFloat track (`constructAnimation` 0x297495, vtable 0x4996c4) through `CAnimationTrack::applyValue(int, void*, bool)` 0x28dc6d (OG-160) |
| city_view `poseCityParticles` | `RetailParticleSystem::renderData` over the ETS_VIEW matrix, expanded through its indices into 6 nonindexed vertices per particle (OG-160) |

Model order and RNG consumption follow the traced call order of the original `update`: all new
particles' color offsets/lengths, then sizes, then positions (three draws each), then motion
(speed draw, then XY/YZ/XZ angle draws), then life; then the apply passes color, size, motion,
life. The emission domain is transformed by the node AbsoluteTransformation each update; the
range `initPMotion` does not transform the direction (velocities are in world axes as authored).

Rules worth knowing: births accumulate `dt * BirthRate + remainder` and truncate toward zero; the
count is clamped to MaxParticles only when MaxParticles != 0; `update` with a time earlier than
the last calls `init` (seed, remainder and particles reset). A particle dies when its age reaches
its life (age is advanced before the test) or goes negative. Without a DiffuseColorTrack the color
model does nothing and the billboard uses the material color (SMaterial +0x54); with a track the
billboard uses the particle color unless both AnimOffset and AnimLength are 0 (`p_fire_00`).
Color time (ms): mapping 1 `((age * animLength / life) * AnimScaleMultiplier + animOffset) * 1000`,
otherwise `(animOffset + age) * 1000`; the track receives `(int)ms` and frame hint `(int)(ms / 33)`.

Trail rules: life is counted in frames (600); `Update()` decrements every point up to the first
expired one and sets alpha `(u8)(life / 600 * 192)`. A point is only added after moving more than
`sqrt(minDistanceSquared)` in XY (`0.15^2` from GS3DStuff); otherwise the head point is moved. A
stopped trail (`+0x4c`) resumes with two hidden points (zero UV, alpha 0) to break the strip.
`AllocTrail` only reuses an unused trail whose head point has expired; `FreeTrail` releases the
slot without clearing the trail, which keeps fading.

## Binding contract

Vehicle (`RetailVehicleHost`, retail_vehicle.* owner):

* `GS3DStuff::load`: one `RetailTrailManager` with `init(4, 60, 0, 600, 25.f, 0.15f)`;
  `GS3DStuff::update`: `manager.update()` once per frame (after the vehicles step).
* Status (OG-161): the vehicle side is native. `RetailVehicle` owns wheelTrails (`tireTrails()`) and
  runs the four items below itself over `RetailVehicleHost::trailManager()` (GS3DStuff::GetTrailMgr).
  `retailLoadGs3dTrailManager` is the GS3DStuff::load init. Both production paths create the
  manager and update it. Neither draws the trails: the session stops at a visible Trail mesh
  (OG-651), CityRender skips them (OG-654). The owner creates it, calls `update()` after the vehicles each frame, and draws a trail
  like a `CityVehicleEffect` (own vertex range sized for `RetailTrail` capacity, `CitySurface` with
  `cull = false`), except that it is indexed.
* `updateTireTrail(vehicle, wheel, alpha, p)`: `auto*& t = trails[wheel]; if (!t) t = manager.allocTrail();
  if (!t) return; t->setColor(0, 0, 0, alpha); t->update(p, {0, 0, 1}, false);`
* `stopTrails`: `t->stop()` on every present wheel trail. `freeTrails` (and `stopDriving` 0x3091c2):
  `manager.freeTrail(t); t = nullptr;`. `startDriving` 0x3111bc: `manager.setSegmentWidth(float(vehicle +0xe0))`.
* Draw each trail with `visible()`: `vertices()` and the first `indexCount()` of `indices()` as a
  triangle list, material type 25, flags 0x100 off, 0x80 on, 0x10 off, 0x2 off, no culling,
  texture `./trail.tga` (CreateMeshSceneNode).

Weapon effects (`RetailExplosionHost`, retail_weapon_effects.* owner):

* `loadExplosion`: `cityParticleSystem(loadCityScene(assets, "p_explosion_00.bdae"))` (or
  `RetailParticleSystem(retailParticleSettings(scene, 0))` plus the DiffuseColorTrack hook).
* Every frame: set `worldMatrix` to the emitter node AbsoluteTransformation, set
  `settings.birthRate` from the scene's BirthRate track at the timeline time, then
  `onAnimate(sceneManagerTimeMs)`. `restartExplosionTimeline` only restarts the scene timeline;
  the particle clock is the scene-manager time.
* Draw with `renderData(view, materialColor, vertices, indices)` (view = driver ETS_VIEW).
* Status (OG-160): no production `RetailExplosionHost` exists (`RetailRocket` and
  `retailDrawExplosion` are only reached from tests), so nothing in retail_weapon_effects.* is
  bound. The one production explosion is the vehicle wreck effect in vulkan.cpp
  (`CityVehicleEffect` slot 2, `p_explosion_00.bdae`), which follows the contract above:
  `cityParticleSystem`, the BirthRate track at the integer timeline ms, `onAnimate` on the
  effect clock, and `poseCityParticles` (renderData) over the CameraManager node's ETS_VIEW
  matrix (`retailVisibilityFrustum(...).view`) with the scene material's color84.

Color (OG-160): `applyPColor` calls the DiffuseColorTrack's track object (SAnimation+0x1c, from
`getAnimationTrackEx` 0x2949f9) at vt+0x3c = `CAnimationTrackEx::getValue` 0x28e5f9 with
`((int)ms, out = &particle.color, &hint, true)`. It runs the same bracket search as `applyValue`,
writes the whole SColor word (the copied `*(SAnimation+0x20)` base word with the key bytes, so
an alpha track yields `0xAA000004` for the retail base word 4) and stores the selected key index
to `hint`; the incoming hint and color are not read. `cityParticleSystem` therefore binds
`sampleRetailColorTrack(track, timeMs, true, track.baseWord)` on the scene's
`__irrlicht_Diffuse_color` track and throws for a relocated base word (a heap address).

Scene node (OG-231, ACTOR_SCENE.md): `RetailActorScene` now constructs the
`collada::CParticleSystemSceneNode` of every SInstanceEmitter, with type `daep` and UID = SEmitter
name. It is a `RetailActorParticleSystem` over `cityParticleSystem` and the prepareMaterial'd root
library material. `RetailActorSceneNode::onAnimate` drives `update` with the node absolute as
world matrix (OnAnimate 0x2a7189). `retailActorSceneDrawList(..., activeCameraView)` registers
and draws it. The node's particle words and render vertices equal this port's (`cityParticleSystem`
and `poseCityParticles`) for the same inputs:

* 4 force-free scenes x 90 frames;
* 74,708 particle words;
* 65 draws, 3,004 vertices.

OG-246: the scene's `constructScene(true)` animator (`RetailColladaAnimator`) writes the animated
parameters. Its CFloat tracks (properties 28..32, 34..38, 40..46) bind the IParticleContext
parameter of the root particle list's emitter (forceBind 0x2b3614: `BirthRate` 28, `TargetSize`
29, `SizeVariation` 30, `SpeedVariation` 32, `AnimLength` 43, ...), which natively is that
`RetailParticleSystem`'s `settings` field: there is no second particle state. Its material colour
track writes the bound library material's diffuse (the `getRenderData` material colour). The PSpin
parameters have no settings field and throw at construction (WORLD_LOAD.md "Factory animator tail"). The gravity forces of `p_sand_00`/`p_sand_01` are constructed
and bound (CForceSceneNode, attach 0x2a7c31), but their application is unported, so animating
those nodes throws.

## Evidence

`port/build/og152/` (ignored): `emu.py` runs the retail Thumb code under unicorn with all of
`.text` executable, dynamic relocations applied and every import an explicit endpoint;
`ps_gen.py` runs the original `initParticleSystem` over each retail SEmitter (BRES relocated into
emulator memory), a recording DiffuseColorTrack, then 75 frames of the original `update`
(varying dt, a BirthRate schedule with zero phases, a rotated/translated world matrix, one
backwards time jump at frame 60) and `getRenderData` every 5th frame over an oblique view.
`trail_gen.py` runs the original `TrailMgr::Init` (with the original SMesh/SMeshBuffer), and
random sequences of the UpdateCarTireTrails body (AllocTrail, the SColor byte writes,
`Trail::Update(v, v, false)`), `TrailMgr::Update`, stops, `FreeTrail` and `SetSegmentWidth`.

`retail_particles_test --assets` (Release and Debug): 6 scenes x 75 frames, 91,382 words identical
(seed, count, every SParticle word +0x00..+0x4b, every color-track call, every billboard vertex
word and index); Trail/TrailMgr 4 sequences / 1,040 steps, 149,904 words identical (per step per
trail: used flag, 13 state words, FNV-1a of all point and vertex words, and every word at every
64th and the last step).

OG-160 (`port/build/reviews/OG-160/`, ignored): `tools/color_gen.py` reruns the `ps_gen.py`
schedule with the scene's real relocated SAnimation (postLoadProcess fixup) as the
DiffuseColorTrack instead of the recording stub; `og132/br_gen.py` runs the original
`constructAnimation` and `applyValue(int, void*, true)` over all 10 emitter parameter
animations (properties 28, 29, 30, 32, 43) of the six particle scenes at every integer ms from
first-40 to last+40 plus the int32 extremes. `retail_particles_test --assets`: 5 color-track
scenes x 75 frames, 5,796 words identical (every particle color word, an FNV-1a of all 19
particle words per frame, every billboard vertex color word on every 5th frame); 12,028 emitter
parameter samples identical. By inspection the previous float-time BirthRate sampler used the
same bracket and `a + (b - a) * t`, so it agreed at integer ms (not separately run against the
oracle); the behavioural change is the integer time argument.

## Limitations

* Sphere and cylinder domains, the zero-Direction random direction, `TextureTransformTrack`
  (UV animation) and PSpin are not reached by retail particle data; the port throws (domains,
  zero direction) or has no hook (UV animation; the OG-231 actor scene node rejects a
  channel-0x100 animation at construction) rather than guess. PForce gravity IS reached
  (`p_sand_00`/`p_sand_01`, SForce type 0, OG-231); it has no hook, and the actor scene node
  throws when such a system is animated.
* libm (`sin`, `cos`, `sinf`, `cosf`, `sqrtf`) is the host CRT on both sides; bionic ulp behaviour
  is not established. The SParticle words +0x4c..+0x4f and trail vertex normals are never written
  by the original and are not compared.
* The BirthRate track sampling is verified (OG-160), but the timeline time it is sampled at is
  the city effect clock truncated to integer ms; the original scene animator's own time
  computation is not established. The explosion's other animated parameters (properties 29, 30,
  32, 43: `cityParticleParameter` matches the original for them) are not applied to
  `RetailParticleSettings`, because the property-to-parameter binding of the scene animator is
  not established.
* `prepareMaterial`'s lookup of the diffuse animation by name is assumed to select the scene's
  only `__irrlicht_Diffuse_color` track (each retail particle scene has exactly one). The
  billboard material color is the decoded material's color84; whether the scene timeline also
  animates that material color is not established (it only matters for `p_fire_00`, whose
  AnimOffset/AnimLength are 0).
* Trails are not drawn yet (OG-651 for the session, OG-654 for CityRender).

OG-161: the OG-108/OG-109/OG-142 vehicle fixture now runs the original `TrailMgr` (Init, AllocTrail,
Trail::Update, the +0x4c stop, FreeTrail, SetSegmentWidth, Update) inside the original vehicle
harness, and every frame compares all four trails (used byte, 13 state words, FNV-1a32 of the
point/vertex words) plus the wheelTrails indices (VEHICLE.md, "OG-161").
