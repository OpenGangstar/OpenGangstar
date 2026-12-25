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
| `city_particles.*` | city adapter only: `cityParticleWorld`, `cityParticleParameter`, `cityParticleBirthRate`, `cityParticles`. The old approximate `CityParticleSimulation`, `sampleCityDiffuseColor` and `cityParticleColor` are removed (OG-160). |
| `retail_particle_effect.*` `RetailParticleEffect` | one particle scene (scene graph, constructScene animator, timeline) for CityRender, over the session's `RetailActorScene` and `RetailColladaAnimator` (OG-675) |
| `cityParticleSystem` (`retail_particles.*`) DiffuseColorTrack hook | `CAnimationTrackEx::getValue(SAnimation const&, int, void*, int&, bool)` 0x28e5f9 (track vt+0x3c as `applyPColor` calls it): `sampleRetailColorTrack(track, timeMs, true, baseWord)` over `readCityColorAnimationTracks` (OG-160) |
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
  manager and call `update()` after the vehicles each frame. The session draws the trails (OG-651,
  SCENE_MANAGER.md "OG-651: the tire trails' nodes"); CityRender skips them (OG-654).
* `updateTireTrail(vehicle, wheel, alpha, p)`: `auto*& t = trails[wheel]; if (!t) t = manager.allocTrail();
  if (!t) return; t->setColor(0, 0, 0, alpha); t->update(p, {0, 0, 1}, false);`
* `stopTrails`: `t->stop()` on every present wheel trail. `freeTrails` (and `stopDriving` 0x3091c2):
  `manager.freeTrail(t); t = nullptr;`. `startDriving` 0x3111bc: `manager.setSegmentWidth(float(vehicle +0xe0))`.
* Draw each trail with `visible()`: `vertices()` and the first `indexCount()` of `indices()` as a
  triangle list, material type 25, flags 0x100 off, 0x80 on, 0x10 off, 0x2 off (SMaterial flags
  0x285: GL_BACK faces are culled), texture `./trail.tga` (CreateMeshSceneNode). The node is not
  frustum culled (EAC_OFF).

Weapon effects (`RetailExplosionHost`, retail_weapon_effects.* owner):

* `loadExplosion`: `cityParticleSystem(loadCityScene(assets, "p_explosion_00.bdae"))` (or
  `RetailParticleSystem(retailParticleSettings(scene, 0))` plus the DiffuseColorTrack hook).
* Every frame: set `worldMatrix` to the emitter node AbsoluteTransformation, set
  `settings.birthRate` from the scene's BirthRate track at the timeline time, then
  `onAnimate(sceneManagerTimeMs)`. `restartExplosionTimeline` only restarts the scene timeline;
  the particle clock is the scene-manager time.
* Draw with `renderData(view, materialColor, vertices, indices)` (view = driver ETS_VIEW).
* Status: CityRender's smoke, fire and explosion (`CityVehicleEffect` in vulkan.cpp) are
  `RetailParticleEffect`s since OG-675. They no longer follow the hand-written steps above; see
  "OG-675" below.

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

## One implementation in both city modes (OG-675)

The retail data has six emitters (all 359 `.bdae` files read), all box domains:

| Scene | Max particles | Life (s) | Target size | Material type | Used by |
| --- | --- | --- | --- | --- | --- |
| `p_smoke_00` | 27 | 3.3333 | 200 | 25 (Vehicle::grabSceneNode 0x310680) | a damaged car |
| `p_fire_00` | 7 | 1 | 230 | 13 (0x31068a), 25 during the wreck's fade (0x3149e6) | a wrecked car |
| `p_explosion_00` | 30 | 1 | 200 to 500 | its own | an explosion |
| `p_blood_00` | 7 | 0.2333 | 80 | its own | a hit character |
| `p_sand_00`, `p_sand_01` | | | | | named by no code or data |

**Colour.** `getRenderData` 0x2aa7a1 writes one word to all four vertices of a particle. It is the particle's
own colour (+0x18, written by `applyPColor`) unless the particle's AnimOffset and AnimLength are both 0; then it
is the material's diffuse word (SMaterial +0x54). `p_fire_00` has both at 0. The scene's timeline animates that
word: its property 25 track (vtable 0x49856c) writes the whole SColor, which is the word at SAnimation+0x20 with
the track's alpha in the top byte. `postLoadProcess` 0x2ae0a9 stores only SAnimation+0x1c and the sampler source
pointers, so +0x20 still points at the next record, whose word is 4 (SKY.md). The fire's colour is therefore
(4, 0, 0, alpha): the original's `applyValue` 0x28dc6d, executed over a target filled with 0xcc, leaves
04 00 00 ff. The library's bright diffuse colour, which CityRender used, never reaches the screen.

The review ran the original from the file's bytes to its GL calls (`port/build/reviews/OG-675/review/probe/e2e.py`):
`constructScene` 0x297d8d with the game's factory, `SetMaterialType`, `jumpTo`, the root's `OnAnimate`, `render` 0x2ab179
and the real `COpenGLESDriver`. The fire's material holds 0xd1ffffff after the load and 0xff000004 after the first
animate. The draw call takes `glColorPointer(4, GL_UNSIGNED_BYTE, 36, ...)` with the bytes 04 00 00 and the alpha for
every vertex, in 60 frames, held or running, with type 13 and type 25, and the texture environment is GL_MODULATE. The
same run gives black smoke that fades through grey, an explosion from white to dark blue-grey, and white blood. No game
code recolours the node: `GS3DStuff::SetColor` 0x2ded05 touches mesh nodes only.

**State.** `setBasicRenderStates` 0x2c6661 disables GL lighting whatever the material's lighting flag says, and
depth writes for types 13 and 25. Fog follows flag 0x10. Type 13 (0x2cbfc5) blends SRC_ALPHA, ONE; type 25
(0x2cbf29) blends SRC_ALPHA, ONE_MINUS_SRC_ALPHA. Both modulate the texture with the vertex colour and
neither enables the alpha test. The node registers in the transparent pass without a visibility test
(0x2a6261). Quads face the active camera (view-space axes) in world space (render 0x2ab179).

So a burning car shows its black smoke and an almost invisible fire: type 13 adds at most 4 / 255 of the texture's
red.

**Timeline.** Smoke and fire are held: `Vehicle::Update` jumps to the clip's middle (1666 and 500 ms) in every
frame. `CTimelineController::jumpTo` 0x2b292d clears +0x38 and +0x39, so the next frame advances by 0. The
explosion plays once; `ExplosionAnimCallback` 0x32f611 hides its node at the end, with the remaining particles.

**What CityRender did.** It applied only the BirthRate track, let smoke and fire loop, drew them with the
library's diffuse colour and kept the explosion's last particles. `RetailParticleEffect` replaces all of that: it
owns the session's own `RetailActorScene` and `RetailColladaAnimator` and only holds the timeline.

**The dark squares.** `Vehicle::Update` puts the fire on type 25 when the wreck starts to fade. `fire.tga` is opaque
and its background is dark, so every living fire particle becomes an opaque square: dark orange with the old
colour, black with the original's. The original shows them only when the fade starts within the particles' last
second. The fade's timer (+0x3c0) is not written by the Vehicle constructor 0x30a955 (executed over memory
filled with 0xcc, it keeps 0xcccccccc). `Vehicle::repair` 0x30b9a5 and `OnDespawn` 0x310e75 store -5000. In a
pool car's first life the original therefore fades from whatever its heap memory held; after its first despawn it
waits 5 s, and the fire is gone by then. CityRender makes a new `RetailVehicle` for every spawn, and
that starts at 0, so its wrecks always fade at once and show the squares.

**Check.** `retail_particle_effect_test` compares smoke, fire, explosion and blood with values computed by the
original's code (`tests/retail_particle_effect_original.inc`, written by
`port/build/reviews/OG-675/review/probe/effect_gen.py`): 90 frames each of settings, particle words, material colour and
12,740 drawn vertices, all but the colour and the count as hashes. It also requires that the session's own draw list gives the same vertices.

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

## Gravity is never needed (OG-732)

`p_sand_00` and `p_sand_01` are the only 2 of the 359 `.bdae` files with a force record, one gravity force each. No play can load them:

* No other file of the 1148 in the game data contains `p_sand`, in 8 or 16 bit text, or inside a compressed file.
* The library does not contain it either. Its scene names are complete strings (`./p_smoke_00.bdae`, `./p_fire_00.bdae`,
  `./p_explosion_00.bdae`, `./p_blood_00.bdae` among them), and no format string builds such a name.

`retail_actor_scene_particles_assets` checks both counts of the data. The script is port/build/reviews/OG-743/probe/audit_scenes.py.

## Limitations

* Sphere and cylinder domains, the zero-Direction random direction, `TextureTransformTrack`
  (UV animation) and PSpin are not reached by retail particle data; the port throws (domains,
  zero direction) or has no hook (UV animation; the OG-231 actor scene node rejects a
  channel-0x100 animation at construction) rather than guess. PForce gravity IS reached
  (`p_sand_00`/`p_sand_01`, SForce type 0, OG-231); it has no hook, and the actor scene node
  throws when such a system is animated. Play cannot reach that: "OG-732" below.
* libm (`sin`, `cos`, `sinf`, `cosf`, `sqrtf`) is the host CRT on both sides; bionic ulp behaviour
  is not established. The SParticle words +0x4c..+0x4f and trail vertex normals are never written
  by the original and are not compared.
* `prepareMaterial`'s lookup of the diffuse animation by name is assumed to select the scene's
  only `__irrlicht_Diffuse_color` track (each retail particle scene has exactly one).
* CityRender does not draw blood splashes (`p_blood_00`): city_view.cpp counts them. The session does.
* CityRender does not draw the trails yet (OG-654). The session does (OG-651).

OG-161: the OG-108/OG-109/OG-142 vehicle fixture now runs the original `TrailMgr` (Init, AllocTrail,
Trail::Update, the +0x4c stop, FreeTrail, SetSegmentWidth, Update) inside the original vehicle
harness, and every frame compares all four trails (used byte, 13 state words, FNV-1a32 of the
point/vertex words) plus the wheelTrails indices (VEHICLE.md, "OG-161").
