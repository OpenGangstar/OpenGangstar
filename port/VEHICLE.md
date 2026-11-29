# Native Vehicle physics core (OG-108) and state machine (OG-109)

Status: **implemented and validated against original execution** in
`retail_vehicle.h/.cpp` with `tests/retail_vehicle.cpp` and the generated
fixture `tests/retail_vehicle_original.inc`. `RetailVehicle` derives from the
canonical `RetailLevelObject` (OG-106). It is not yet composed into
`city_view.cpp`; the older approximate driving there is unchanged.

| Original (retail Thumb address) | Native |
| --- | --- |
| `Vehicle(int)` 0x30a955 physics defaults | `RetailVehicle(world, b2World&, host)` |
| `Vehicle::Load(Structs::Car const&)` 0x30ff41 | `load(CityMetatypeRecord, carFactory)` / `load(CityVehicleDefinition, type, carFactory)` |
| `Structs::Vehicle::Read` 0x315165 | existing `readVehicleBody`, now shared by `loadCityVehicleMetatypes` and the new `readCityVehicleDefinition` |
| `Vehicle::CreateBody()` 0x30fac9 | `createBody()` |
| `Vehicle::CreateWheels(Box2DUserInfo*)` 0x30d149, `removeWheelCollisions` 0x30a605 | private `createWheels()` |
| `Vehicle::UpdatePhysic(float)` 0x30d6c9 | `updatePhysic(float)` |
| `Vehicle::stepPhysic()` 0x3116dd | `stepPhysic()` |
| `Vehicle::Stop()` 0x309ead, `SetPosition`, `SetRotation` 0x30b649, `ResetBodyPosition`, `resetPreviousPos` | `stop()`, `setPosition`, `setRotation`, private helpers |
| `quaternion::toEulerDegree` 0x24f841 (getMatrix 0x24ec71 + getRotationDegrees 0x244dd1), `quaternion::operator*` 0x24eb35 / 0x251d99 | file-local literal ports |
| `Vehicle::Update(int)` 0x313b01 | `update(int)` (OG-109, see below) |
| `accelerate` 0x307d31, `brake` 0x307d49, `turn` 0x307d61, `getVelDirec` 0x311cdd | `accelerate`, `brake`, `turn`, `getVelDirec` |
| `_shiftGears` 0x311da9, `_adjustEnginePitch` 0x307bcd, `playDriveSfx` 0x312d19 | private `shiftGears`, `adjustEnginePitch`, `playDriveSfx` |
| `collision(vector3d, int)` 0x313385 (damage-weight path 0x3134c0, sound path 0x31385c), `applyDamage` 0x30a2e1 | `collision`, `applyDamage` |
| `explode` 0x3130a1, `postExplosion` 0x30a2ad, `immobilize` 0x30a231, `repair` 0x30b9a5 (0x30ba30 repairVisualState) | `explode`, `postExplosion`, private `immobilize`, `repair` |
| `notifyHitNPCofDespawn` 0x30a311 | `notifyHitNPCofDespawn` |
| `startDriving` 0x311149, `stopDriving` 0x309189, `_cleanupSounds` 0x3090e9, `cleanupTargetDetection` 0x310881, `tagForKill(false)` 0x30a8f5 | `startDriving`, `stopDriving`, private helpers |
| `~Vehicle` 0x311499 (D2 order, `DestroyWheels` 0x309e69, `~PhysicAttributes` 0x321325 point) | `~RetailVehicle` |

## Inputs: explicit controls

The original physics pass reads fields that `accelerate`/`brake`/`turn` and
`Vehicle::Update` 0x313b01 wrote earlier in the frame. Native callers feed them
through `RetailVehicleControls` with `applyControls` before
`RetailWorldUpdate::advance` runs the physics pass:
`driveForce` (+392), `coasting` (+389), `speed` (+976), `aiSpeed` (+776),
`turnLeft`/`turnAmount` (+336/+340), `direction` (+132, getVelDirec), the
controller-owned `flags344` bits (1 accelerate, 2 brake/handbrake, 4 turning,
8, 0x20 stopped, 0x800 simple AI drive, 0x10000000 race-chase limit) and the
stop-drag bit (unknown511 bit0). Other `flags344` bits are preserved.
`RetailVehicleMotion` carries `Vehicle::step`'s velocity history (+116/+104)
and the yaw basis (+68). With OG-109, `update(int)` derives drive force,
coasting, speed and direction itself (below); `applyControls` remains for the
OG-108 physics-only replay and for step's own outputs.

The world pass uses the existing `RetailWorldUpdate`: `updatePhysics` maps to
`updatePhysic(1/60)`, the shared native Box2D 2.0.1 `Step(1/60, 10)` runs, and
`synchronizePhysics` maps to `stepPhysic`.

## Ownership and boundaries

* Bodies: the main body, the front (steering) wheel body and the rear (drive)
  wheel body are created in the shared world with the original revolute and
  prismatic joints. The original `Box2DUserInfo` is the existing
  `RetailPhysicsBodyData` (owner state, live GetPosition / skin node reads), so
  the shared `RetailContactFilter` reads it. The destructor follows the
  original `~Vehicle` order (OG-109, below).
* `RetailVehiclePhysicAttributes` (a `RetailLevelObjectPhysics`) is the
  original five-slot `PhysicAttributes`: material type, heightmap presence,
  slot normal, `GetHeight`, `GetHeightFrom`, `IsPositionOnJump`, jump flags,
  `SetIsOnGround` and the pool index (collision group). CreateBody takes it
  from `RetailVehicleHost::createPhysicAttributes(5, body)`. The vehicle owns
  it (not `RetailLevelObject::adoptPhysics`): `~Vehicle` deletes LevelObject+24
  at 0x311532, before its event/sound tail and before `~LevelObject`, and
  RetailLevelObject has no release point.
* `RetailVehicleHost` is the required boundary for everything the physics core
  calls but does not own: the Player identity and its vehicle, player drift/
  jump/distance statistics, `recordOnJump`,
  the light/trail/siren tail, the non-pooled Load scene block (door
  animators, textures, shadow node, skinning/culling/interior) and the Load
  tail (explosion and sound initialisation). There are no silent defaults.
* The scene is the LevelObject scene root (the original sceneNode). Load's
  non-pooled block looks up the skin (`car_body-mesh-morpher-skin`) and wheel
  nodes by UID; pooled vehicles get them from the pool setup through
  `bindSceneNodes`.

## Fidelity evidence

`port/build/reviews/OG-108/` (ignored, reproducible):

* `og108_oracle.py`: unicorn harness that loads `libsanangeles.so` at its link
  address with its dynamic relocations and runs original code. PLT imports are
  host endpoints: AEABI soft-float/double helpers are exact IEEE binary32/64
  operations; `sinf`, `cosf`, `acosf`, `atan2f`, `powf`, `sqrtf`, `asin`, `cos`,
  `atan2` and `sqrt` are the host `ucrtbase` functions, which the native MSVC
  build also calls. Any other function outside the allowed set stops the run.
* `og108_vehicle.py`: executes, all as original ARM code: the Vehicle
  constructor, `BufferStream`/`DataStream` with `Structs::Vehicle::Read` over the
  actual payload, `Vehicle::Load`, `PhysicAttributes::InitWorld` (the original
  `b2World` and ground body), `CreateBody`, `CreateWheels`,
  `removeWheelCollisions`, and per frame `UpdatePhysic`, the original
  `b2World::Step(1/60, 10)` and `stepPhysic`. Retail Box2D 2.0.1 runs in full
  inside the ELF. Captured endpoints: `LevelObject::Load` (OG-106 owns it; the
  endpoint applies its flags and metatype byte), `GetMetatype`, the terrain
  queries, `SetIsOnGround`, PlayerTest statistics, `recordOnJump`,
  `_adjustEnginePitch` and `loadExplosion`. The scene node is a fake root node
  that reproduces the native `RetailActorSceneNode` dirty-flag/matrix model
  (as a root child, parent * relative).
* `gen_inc.py` writes the test fixture from that output.

### Results (bit-exact, no tolerance)

`retail_vehicle_test` (CTest, Release and Debug) replays the fixture:

* **Load**: the tuning fields of all 44 retail tag-3 Car metatypes. Each
  original `Vehicle::Load` result (37 words per record, pooled path) is hashed
  in the fixture; `retail_vehicle_test --assets <extracted gangstar>` runs the
  native Load on the actual catalogue records and matches all 44. The six
  scenario vehicles are also checked without assets.
* **CreateBody/CreateWheels**: all three bodies (transform, centres, angle,
  velocities, mass, inertia, sleep state), the wheel offsets, springs, scene
  state and the `SetIsOnGround` calls.
* **UpdatePhysic + Step + stepPhysic**: six scenarios x 600 frames (BMW flat;
  Hummer on a plane slope as the Player's car; Limo in 0x800 AI mode with the
  race-chase limit; Porsche with water/cliff materials, mixed heightmap slots
  and a stop-drag frame as the Player's car; Cadillac with stop-drag; Viper on
  the slope). The scripted controls cover idle, throttle, throttle plus left
  turn, handbrake turn (skid), half throttle plus right turn, reverse and
  coasting. Each frame compares 3 x 17 body words, 80 vehicle/scene words and
  the ordered call log (terrain queries with their arguments, drift/jump/
  distance statistics, trail stops): 3,600 frames and 622,081 compared words,
  all identical. Observed during the runs: skid start/end, `driftFinished`,
  `jumpFinished`, airborne/landing transitions, the `GetHeightFrom` fallback
  and the player distance statistics.
* **Math**: 49 rows of the original `toEulerDegree`, quaternion product and
  quaternion-vector rotation (identity, axis, gimbal, signed-zero and random
  unit quaternions), all exact.

Two harness modelling findings were resolved, not tolerated: Load's own
`updateAbsolutePosition` runs before the root `addChild` (absolute = relative),
while later updates are parent x relative, which changes signed zeros.

## Remaining boundaries

* Transcendental functions are compared through the host CRT on both sides.
  Bionic libm ulp behaviour on the device is not established here.
* The light/trail/siren tail, the non-pooled Load scene block and the Load
  sound/explosion tail are host calls; only the trail stop is observed
  against the original (fake trail objects, logged at the original write).
  The light-position arithmetic uses the compared `quaternion * vector`, but
  the light branch itself (light mounts present, flags bit2) was not executed.
* Not reached by the scripted runs: `recordOnJump` (no jump surface entered
  as the Player's vehicle), `Stop()` from stop-drag (velocity never fell below
  the threshold), the siren path (kind 3 vehicles were excluded) and the
  non-pooled Load scene block of the original (the harness runs Load on the
  pooled path and applies the non-pooled physics effects: Euler from
  `toEulerDegree` and `CreateBody`).
* The OG-108 control script feeds controller fields directly (the OG-108
  physics-only replay); OG-109 replays add `Update`'s derivation. Velocity
  history from `step` stays zero in the OG-108 runs.
* No production caller constructs vehicles yet.
* Retail Box2D bodies whose residual parity rows are unresolved in
  BOX2D_PARITY.md (Island::Solve, polygon constructor, ComputeOBB) were
  exercised here only through the vehicle shapes and joints of these runs.

# Vehicle state machine (OG-109)

`RetailVehicle::update(int)` is `Vehicle::Update` 0x313b01, called by
`RetailWorldVehicles::updateFrame` before the fixed physics pass, exactly as
`GS3DStuff::update` calls `vehicles[i]->Update(elapsed)` before
`UpdatePhysic`/`Step`/`stepPhysic`.

## Controls and drive derivation

Inputs stay explicit controller amounts: `accelerate(amount)`,
`brake(amount)`, `turn(left, amount)` (the original setters: amounts +356/+360,
flags344 bits 1/2/4) and `setScriptedControls(throttle, steer, steerExtra)`
(+984/+988/+992, which Update applies through the same setters). Update then
writes, in original order: `getVelDirec` direction (+132), the collision
re-arm (flags 0x20000 cleared once `|velocity|` km/h exceeds the stored
impact speed), the reverse-stop latch (0x60 with `getRealTime`, 200 ms), the
drive force (+392) and coasting (+389):

* accelerate forward: `((high - low) * f + low) * accelerationAmount`, with
  `low = forwardForce * gearPowers[gear-1]`, `high = gearPowers[gear] *
  forwardForce` and `f = clamp(gear speed fraction, 0, 1)`; reversing uses
  `reverseForce * accelerationAmount`; the brake timer +396 decays by
  `elapsed / -100`; the body wakes.
* brake: forward direction uses `-reverseForce * brakeAmount`; otherwise
  `-brakeForce * brakeAmount` unless flags 0x40, or (0x800 AI) `Stop` plus
  flags 2; flag 8 alone brakes with `-brakeForce`.
* `speed` (+976) = `|velocity|`, the heading +56 drag/normalize, the
  coasting full stop below 0.1 m/s, the energy sums +752/+756, the wheel node
  spin (`toEulerDegree`, Euler `set`, `fromAngleAxis` and the steering
  `GetJointAngle`) and `previousDirection` (+136).

The gear profiles are `gameloft::vehicle::gear_profiles::profiles` as the
Vehicle.cpp static initializer 0x30b59d builds them, pointing into retail
.rodata 0x41fdb0..0x41feaf. The original indexes `gearPowers[gear]` and
`shiftSpeeds[gear-1]` without bounds (the top gear reads the next table's first
word, `gear == -1` reads before the table), so the native table keeps those
rodata words and reads them with the original 32-bit index arithmetic; a read
outside the captured range throws.

## Engine pitch and gear producer

`_shiftGears` (+368, -1 when reversing), `playDriveSfx` (skid/brake/landing
sounds through host `isSoundPlaying`/`playSound`/`stopSound`/`lrand48`, the
landing latch +510, state +364) and `_adjustEnginePitch` (gearProgress +280,
enginePitchSpeed +468, falloff +464) are native. `_adjustEnginePitch` is no
longer a host call (it was a vehicle function, also run by `Stop`). When
`carSoundMode` (+448, the host's `RetailVehicleSoundFeed::mode`) is set,
Update calls `RetailVehicleHost::updateCarSounds(vehicle, enginePitchSpeed,
gear)`, the exact `Vehicle::UpdateCarSounds` 0x30822d inputs that
`RetailVehicleSoundFeed::update` consumes. `startDriving` and `_cleanupSounds`
switch the mode through `startCarSounds`/`stopCarSounds`
(`RetailVehicleSoundFeed::startDriving`/`stopDriving`).

## Collision, damage and destruction

* `collision(impact, type)`: impact is the contact listener's Box2D m/s
  vector (CONTACT_LISTENER.md step 7). It sets flags 0x20000, clears
  unknown511, toggles the type -1 front latch (+372..380, 0x80000), stores the
  impact speed (+128), returns at or below 10 km/h, computes `amount =
  damageFactor * kmh / 100`, adds it to the front or rear damage weight
  (front dot >= 0; clamp `> 1`; 0x3134c0), applies `int(amount * 90)` damage
  (zero for types 5 and 8), records it for the Player/0x1000/kind 6 or marks
  unknown511 bit0, kicks the four wheel velocities when grounded, and at
  `GetSpeed() > 10` picks the small/medium/hard impact sound with `lrand48`
  (0x31385c; played for the Player's vehicle or type 8).
* Damage weights go through `RetailDeformationMesh::storeCarDamageWeight` of
  the bound CarFactory `CCarMorphingMesh` (`bindDamageMorph`): entry words +12
  and +20 are native targets 0 and 1. The vehicle owns the add, `> 1` clamp,
  `+1` (explode) and zero (repair) arithmetic and the caller-side compare;
  `repair` dereferences the morph unconditionally, as 0x30ba30 does.
* Health: `isDead` (`health <= 0`) with a repair light starts the 5000 ms
  death timer (+924), keeps the light/glass timelines in the middle and the
  119 loop, then clears the Lock target and `explode`s. Death water (material
  7 in any slot) with four grounded wheels destroys immediately. Below 0.3
  health ratio the glass cracks and the damage texture is set.
* `explode`: burned colours, the explosion animation (host), weights to 1,
  damage texture under 0.5, health 0, Player death for the Player's vehicle,
  sound 110, `drawExplosion`/`applyExplosionDamage(700, 800)`, `stopDriving`,
  `Stop`, EvVehicleDestroyed, siren, target detection, `explosionFlag`,
  highlight return and the achievement. The host calls `postExplosion` from the
  explosion timeline callback (exploding off, finished on, `immobilize`
  zero masses + `Stop`, wheels hidden).
* `repair`: fade timer -5000, alphas/material types, explosion animation
  removal, flags, weights to 0, `health = maxHealth`, texture/filtering/
  colours, glass/light materials, lights, wheels, door suppression and closes,
  `resetTransform` on scene and skin and `ResetBodyPosition`.
* `notifyHitNPCofDespawn` clears every category-5 Character's and the
  Player's `lastHitVehicle` that names this vehicle (`ownerIdentity`).
* `~RetailVehicle` is `~Vehicle` D2: `_cleanupSounds`, `stopSiren`, the
  0x10000 highlight/minimap return, the Player release (current vehicle and
  move target), `DestroyWheels` (front, rear), Box2DUserInfo cleared and
  deleted, `DestroyBody(main)`, PhysicAttributes deleted, EvVehicleDestroyed,
  car sounds deleted, explosion animator dropped, the unpooled shadow removed
  from the root and the four trails freed; `~LevelObject` follows.

Unported callees are required `RetailVehicleHost` methods with no defaults:
scene nodes and GS3DStuff helpers (`RetailVehicleNode`), timelines, explosion
animation, doors, SoundManager/`lrand48`, CarSounds mode, siren,
`CheckDestination` and `_processAIFlags` (NPC/AI), `getRealTime`, Player
health/release, events, ScriptManager, achievements, trails, Explosion, the
GOM/Player `lastHitVehicle` slots. The LevelObject flags4 writes (Update fade
0x800, stopDriving/startDriving bit 4) go to the real word through the
protected `RetailLevelObject::setFlags`, so `flags()` and `applyDamage` see them;
`GetFront`/`GetRight`/`GetPosition` are the OG-111 `RetailLevelObject` ones.

## OG-109 evidence

`port/build/reviews/OG-109/` (ignored, reproducible): `og109_vehicle.py`
extends the OG-108 harness and executes as original ARM code `Update`,
`accelerate`/`brake`/`turn`, `getVelDirec`, `_shiftGears`, `playDriveSfx`,
`_adjustEnginePitch`, `collision`, `applyDamage`, `explode`, `postExplosion`,
`immobilize`, `repair`, `ResetBodyPosition`, `startDriving`, `stopDriving`,
`_cleanupSounds`, `cleanupTargetDetection`, `tagForKill`,
`notifyHitNPCofDespawn`, `~Vehicle` (D1/D2, `DestroyWheels`) and the Vehicle.cpp
static initializer (gear profiles), together with the OG-108 functions and the
retail Box2D. Every other callee is a logged endpoint (SoundManager,
GS3DStuff, ISceneNode virtual slots, timelines, Lock, events, ScriptManager,
achievements, Explosion, TrailMgr, Player, GOM, `~PhysicAttributes`,
`~CarSounds`, `IReferenceCounted::drop`, `~LevelObject`); `b2World::DestroyBody`
runs original and is observed at entry. `gen109.py` (called by this
directory's `gen_inc.py`) appends the OG-109 section to
`tests/retail_vehicle_original.inc`: numeric event scripts, per-frame hashes
and teardown logs only.

Four scenarios, 1,600 frames, each frame comparing the OG-108 body/vehicle/
scene words, 59 OG-109 state words (drive force, speed, direction, gear,
gear progress, engine pitch, amounts, timers, impact latch, heading, energy,
wheel spin, health, flags, latches, four wheel-node quaternions, both damage
weights and the morph gate, LevelObject flags) and the ordered host-call log:

* `drive-player` (BMW, the Player's car, 420 frames): `startDriving`,
  throttle through gears 1..3, steering, forward braking into reverse (gear
  -1), half-throttle, type -1 (twice: latch set and cleared), 3 below and
  above 10 km/h, 5 and 8 collisions, the Player damage/speed achievements,
  door checks above 10 km/h and the car-sound feed.
* `wreck-explode-repair` (Hummer, 620 frames): front/rear damage weights,
  `applyDamage`, health below zero, glass crack and damage texture, the 5000 ms
  death timer with the 119 loop, Lock clear and `explode` (explosion timeline,
  callback installed, weights clamped to 1), `postExplosion` (immobilize,
  hide wheels), the finished-vehicle early return, `repair` (weights 0,
  `ResetBodyPosition`) and driving the repaired, immobilized vehicle.
* `death-water` (Porsche, 140 frames): material 7 on slot 0 with all wheels
  grounded destroys the Player's vehicle (Player death, `stopDriving`, events).
* `ai-scripted` (Limo, 0x800 AI, 420 frames, no morph): scripted throttle,
  brake and steering amounts through Update's own setter calls, the AI brake
  `Stop`/flags 2 branch.

Every scenario ends with `notifyHitNPCofDespawn` (four GOM objects plus the
Player) and `~Vehicle`; the teardown logs (92 words) compare in order.
`retail_vehicle_test` (Release and Debug) matched all of it bit-exactly
(1,600 frames, 414,307 compared words with the morph gate consumed each frame;
the OG-108 replay is unchanged: 3,600 frames, 622,081 words).

Step stand-in: `Vehicle::step` 0x30c035 is not ported. Both sides feed its
outputs that Update reads explicitly: the velocity history (+116/+104) from the
body velocity, a scripted basisY (+68) and step's `flags344 &= ~15` / turn
reset, through `setMotion`/`applyControls`.

## OG-109 limitations

* `Vehicle::step` 0x30c035 (suspension/exterior/shadow pose and the basis yaw)
  is not ported; see the stand-in above.
* `_processAIFlags`, `CheckDestination`, doors, lights, siren, timelines,
  sounds and scene materials are host calls; their own behaviour is not
  ported or claimed.
* Not reached: the explosion fade (vehicles loaded from metatypes are named,
  and the fade runs only for unnamed ones), the `tagForKill`ed finished branch
  (`tagForKill(true)` needs `showHighlight(icon >= 0)`, unported), the
  Lock-not-targeted explode path, door closing with an open door and the
  `unknown511` stop-drag interaction with braking. The skid (123), brake (106)
  and landing/impact sounds are reached in `drive-player`. The original leaves `unknown960` (fade timer)
  uninitialised until `repair`/`OnDespawn`; native starts it at 0.
* `LevelObject::showHighlight(-1)` is the OG-106 native and is not logged;
  `lrand48` is a deterministic host stand-in on both sides (bionic's state is
  not modelled).
