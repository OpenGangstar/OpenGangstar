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
| `city_particles.*` | city adapter only: `cityParticleSystem`, `cityParticleWorld`, `cityParticleBirthRate`, `cityParticles`, `cityParticleColor`. The old approximate `CityParticleSimulation` is removed. |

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

Color: the DiffuseColorTrack hook must be OG-132's `sampleRetailColorTrack` (retail_animation.*,
verified against constructAnimation 0x297495) once it is on main; on this base it is bound to
the older `sampleCityDiffuseColor`, which OG-132 found differs at integer ms. The oracle here
records the exact `(timeMs, frameHint)` arguments for all five color-track scenes, so binding the
verified sampler completes the chain without new evidence.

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

## Limitations

* Sphere and cylinder domains, the zero-Direction random direction, `TextureTransformTrack`
  (UV animation) and PForce/PSpin forces are not reached by retail particle data; the port throws
  (domains, zero direction) or has no hook (UV animation, forces) rather than guess.
* libm (`sin`, `cos`, `sinf`, `cosf`, `sqrtf`) is the host CRT on both sides; bionic ulp behaviour
  is not established. The SParticle words +0x4c..+0x4f and trail vertex normals are never written
  by the original and are not compared.
* The animated BirthRate value is host-supplied on both sides; its track sampling
  (`cityParticleBirthRate`, the existing decoder) is not part of this evidence.
* vulkan.cpp now runs the original simulation for the vehicle smoke/fire/explosion effects, but
  the vertices still come from city_view's `poseCityParticles` billboard (not writable here); the
  city_view owner should build them with `RetailParticleSystem::renderData` over the view matrix.
* Trails are not drawn yet: the vehicle host must bind them (above).
