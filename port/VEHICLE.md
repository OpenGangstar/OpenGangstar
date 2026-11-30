# Native Vehicle physics core (OG-108), state machine (OG-109) and AI driving (OG-142)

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
With OG-109, `update(int)` derives drive force, coasting, speed and direction
itself (below); `applyControls` remains only for the OG-108 physics-only
replay. Since OG-142 `Vehicle::step` is ported (`step()`, called after the
fixed physics loop as GS3DStuff::update does): it produces the velocity
history (+116/+104), the yaw basis (+68/+80) and the `flags344 &= ~15` / turn
reset that UpdatePhysic and Update read. `RetailVehicleMotion` is its read-only
view; no caller writes it.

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
  all identical (OG-108 numbers; since OG-142 each frame also runs `step` and
  compares its 38 pose/history words and the Trail::Update calls: 765,913
  words, re-captured). Observed during the runs: skid start/end, `driftFinished`,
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
  the threshold), the siren path (kind 3 vehicles were excluded here; the
  OG-142 `cop-pursuit` reaches the siren-lights host tail) and the
  non-pooled Load scene block of the original (the harness runs Load on the
  pooled path and applies the non-pooled physics effects: Euler from
  `toEulerDegree` and `CreateBody`).
* The OG-108 control script feeds controller fields directly (the OG-108
  physics-only replay); OG-109 replays add `Update`'s derivation. Since
  OG-142 both run the real `step` after `stepPhysic`, so the velocity history
  is genuine in every replay (all fixtures re-captured from the original).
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
animation, doors, SoundManager/`lrand48`, CarSounds mode, siren lights,
`getRealTime`, Player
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
`retail_vehicle_test` (Release and Debug) matches all of it bit-exactly. The
OG-109 step stand-in (scripted basisY, body velocity copied into the history)
is gone: since OG-142 both sides run the real `step`, and these four
scenarios were re-captured from the original with it (the shadow node, which
step dereferences, is now present in all four). Counts: see OG-142 below.

## OG-109 limitations

* Doors, lights, siren lights, timelines, sounds and scene materials are host
  calls; their own behaviour is not ported or claimed.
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

# Vehicle AI driving (OG-142)

| Original (retail Thumb address) | Native |
| --- | --- |
| `Vehicle::step` 0x30c035 (4,372 B), `_setYaw` 0x30a054, `vector3d::rotateXYBy` 0x254f81, `quaternion::operator=(CMatrix4)` 0x1c8db1 | `step()`, private `setYaw`, file-local `rotateXYBy` / `quaternionFromMatrix` |
| `UpdateCarTireTrails(int, int)` 0x309601 | private `updateCarTireTrails` (active rear wheels; since OG-161 the trail is the native `RetailTrailManager` through `trailManager()`) |
| `Vehicle::CheckDestination` 0x309429 | `checkDestination()` over the OG-017 `retailCanGoToPoint` (three-output overload 0x317fb5) |
| `Vehicle::_processAIFlags` 0x312081 (3,220 B), file-local `isDrivenByPlayer` | `processAIFlags()`, private `pursuitDestination` / `isDrivenByPlayer` |
| `wait` 0x307ed5, `freeze` 0x307f05, `flee` 0x3093c5, `driveToLocation` 0x3093f1, `clearOnAlert` 0x3108d5 | same names |
| `playSiren` 0x312021, `stopSiren` 0x308171 | `playSiren`, `stopSiren` (no longer host calls) |
| `getPathToFollow`/`setCurrentWaypoint`/`getCurrentWaypoint`/`loopPathToFollow`/`setPathToFollow`/`isLoopingOnPathToFollow` 0x307f29..0x307f85 | same names |

Fields now modelled: destination +248, adjusted destination +260, reachable
+272, driveToLocation flag +273, aiTarget +140, waitDuration +404 (waitElapsed
+400 existed), sirenChannel +384, pathToFollow +300 / currentWaypoint +304,
+780 (written only by the unported `setSpeed` 0x30bccd), basisX/basisY and the
velocity history (`RetailVehicleMotion`), the exterior node +692
(car_body-node, bound with the skin and wheels), PhysicInfo +84 of slot 0
(`RetailVehiclePhysicAttributes::infoFlag84`/`setInfoFlag84`) and the
ContactListener record: `contactState()` is the live
`RetailContactVehicleState` (sensorContactCount +784, horn byte +792, the
flags344 word itself, driver identity +696, rocket word +924 = the death
timer), so the existing `RetailContactListener` sensor Add/Remove counts are
what `_processAIFlags` reads. `setDriver` now takes the driver's physics owner
identity for that record. The Box2DUserInfo owner category is the live
LevelObject category table entry (3 for a Car), not `getSpawnType`.

Callees that stay host calls: `setNodePosition`/`setNodeRotation` (the shadow
node +672), `updateTireTrail` (native since OG-161), `stopSoundChannel` (SoundManager::stop with a
channel), `setSoundSourcePosition` 0x35294d, `canSeeLevelObject` 0x317381,
`objectSpeed` (the AI target's GetSpeed vt+0x58), `randomizerRand`
(`irr::os::Randomizer::rand` 0x1e07ed), `playerUnknown312`/`playerUnknown372`
(PlayerTest fields of `isDrivenByPlayer`) and `raiseVehicleEvent`
(`EvNPCVehicle(type, this)`; synchronous, the AI may change the vehicle during
the raise). The removed host calls: `checkDestination`, `processAIFlags`,
`stopSiren`, `targetDetectionEnded` (now `raiseVehicleEvent(19)`), and
`setMotion`.

`RetailAiVehicleBinding` (AI.md, OG-142) drives a `RetailVehicle` from the
OG-113 controllers.

## OG-142 evidence

`port/build/reviews/OG-142/h/` (ignored, reproducible; copies of the OG-108/
OG-109 harness): `og108_vehicle.py` now also runs the original `Vehicle::step`
(with `_setYaw`, `UpdateCarTireTrails`, `isDead` and the Irrlicht helpers)
after `stepPhysic` every frame and records the exterior/shadow/wheel poses;
`og109_vehicle.py` additionally runs, unmodified, `CheckDestination` with the
original `LevelObject::canGoToPoint` over the retail Box2D world,
`_processAIFlags`, `wait`/`freeze`/`flee`/`driveToLocation`/`clearOnAlert`/
`playSiren`/`stopSiren`, the path accessors, `Path::getSize`/`getWaypoint`, the
whole AI text (AIManager.cpp .. VehicleController.cpp, as OG-113) and
EventManager.cpp: the original `AIManager::addAI` builds the controller and
`EventManager::raise` dispatches the vehicle's `EvNPCVehicle` events to it.
The original `ContactListener`/`ContactFilter` installed by `InitWorld` count
the sensor contacts. Logged endpoints: `canSeeLevelObject` (scripted
visibility), `GetNextRandomPos` (scripted points), `Randomizer::rand`
(deterministic stand-in on both sides), `SoundManager::setSourcePos`/`stop`,
`Trail::Update`, WantedLevelManager+8 and the Player LevelObject's GetSpeed
(its GetPosition is the original over a harness scene node). `gen_inc.py` /
`gen109.py` regenerate `tests/retail_vehicle_original.inc` (numbers only).

Native side (`retail_vehicle_test`): the same scenarios through
`RetailVehicle` with the OG-113 `RetailAiManager`/controllers over
`RetailAiVehicleBinding`, the canonical `RetailEventManager`, the shared
`RetailContactListener` and live `RetailContactFilter` on the vehicle's world,
and `RetailNpcPath` for the path. Three AI scenarios, each frame comparing the
OG-108/OG-109 words, the step words (basis, velocity history, exterior,
shadow and wheel poses), 23+ OG-142 words (destination, adjusted destination,
reachable/driveToLocation bytes, waitDuration, siren channel, waypoint, path
and target identities, +776, +780, sensor count, PhysicInfo +84, each
controller's kind/state/path/waypoint/pursuit level) and the ordered host log:

* `civ-path` (Taxi, `VehicleController` with `civ_vehicle`, 720 frames):
  driveToLocation through a three-point path, destination reached (event 1)
  three times, then scripted `GetNextRandomPos`, PhysicInfo +84 braking toward
  the destination, external EvNPCVehicle(10) -> freeze, then the frozen
  `Stop` + EvNPCVehicle(23) every frame.
* `civ-flee-sensor` (BMW, 560 frames): random destination, external
  EvNPCVehicle(9) -> flee, an ownerless static box enters the sensor (two
  ContactListener Adds), sensor braking stops the AI car, the box is destroyed
  (two Removes) and the car drives on.
* `cop-pursuit` (CopCar, kind 3, `CopVehicleController` with `cop_vehicle`,
  900 frames): wanted level 1 -> pursue the Player (aiTarget, 0x2000 and the
  lrand48 side bit), target detected (18) -> state 8 (+188 speed, 0x1000),
  `playSiren`, `setSourcePos` and the UpdatePhysic siren-lights tail, pursuit
  destinations with `Randomizer::rand` offsets around a moving target, target
  lost (`cleanupTargetDetection`, 19) -> state 10 `driveToLocation(player,
  true)`, reached (1) -> state 2 `wait(5)`, 5000 ms of `Stop`, wait finished
  (5) -> state 1, `stopSiren` (stop(241, channel, 1000)) and +780 speed.

Results (bit-exact, no tolerance), `retail_vehicle_test` Release and Debug:

* OG-108 physics replay, now with the real `step`: 6 scenarios, 3,600 frames,
  765,913 compared words (44 retail Load records with `--assets`, 49
  quaternion/Euler rows).
* OG-109 + OG-142 state machine: 7 scenarios, 3,780 frames, 1,190,028
  compared words, 162 teardown words; of these the three AI-driven scenarios
  are 2,180 frames and 689,177 words.

## OG-142 limitations

* Not ported, host calls: `canSeeLevelObject` 0x317381 (line-of-sight
  query), `GetNextRandomPos` 0x31cf75, `Vehicle::setDriver` 0x308e49,
  `setSpeed` 0x30bccd (the only +780 writer), `playHorn` (a sensor contact with
  the Player or the Player's vehicle calls it; the fixtures avoid it), the
  trail objects, the shadow node and SoundManager.
* The harness skin node's `getTransformedBoundingBox` returns its raw box; the
  only consumer is the ContactFilter against the fixture obstacle, whose
  +-100000 cm interval overlaps any finite box.
* Not reached: `_processAIFlags`' 0x80000 reverse/impact steering, the 0x400000
  pursuit, the target-close events 24/25 (targets stay fast), the
  `isDrivenByPlayer` true path, switchState(11) driver exit, CopVehicleController
  event 23 (spawnNPCInVehicle), a `canGoToPoint` obstruction (no owned
  obstacles in the world, so adjusted == destination every frame) and
  `TrailMgr::AllocTrail` (reached since OG-161, see below).
* `Randomizer::rand` and `lrand48` are deterministic host stand-ins on both
  sides; the Irrlicht/bionic generators are not modelled.

# Vehicle scene setup and Load tail (OG-157)

| Original (retail Thumb address) | Native |
| --- | --- |
| `Vehicle::setupSceneNode` 0x309a4d | `setupSceneNode` (no longer a host method) |
| `Vehicle::loadExplosion` 0x309045 | private `loadExplosion` |
| `Init4CylNaSounds` 0x308bb1, `InitV6naSounds` 0x308999, `InitV6TurboSounds` 0x308701, `InitV8Z06Sounds` 0x30840d | private `initSounds` over the existing `RetailCarSounds::init` and `retailEngineSoundSettings` |

## setupSceneNode

`SceneNodeManager::manage` (from `Vehicle::WarmUp`, count 19) reaches this
for every unmanaged pool node. It runs the original operations in order:

1. `LevelObject::setupSceneNode` (empty).
2. SetColor(node, ff666666, 3) and SetColor(node, ffe5e5e5, 2).
3. Word 0 is the CRootSceneNode record (`RetailVehicleHost::rootRecord`, the
   CCarMorphingMesh).
4. For each of the left and right door animations (record strings +132 and
   +172, stored as `Tuning::left/rightDoorAnimation`): host `constructAnimator`
   with DefaultFactory, the root's `addAnimator`, then the local reference
   release. Words 1 and 2 hold the animators, which the root's animator list
   retains.
5. Words 3..6 are the door dummies, skin and interior. Words 7 and 8 are host
   `texture` of `./car_texture.tga` and `./car_texture_damage.tga`. Word 9 is
   the skin again.
6. The `shadow-node` gets its first child's layer set to 1, SetColor
   (ff000000, 3) and (ffffffff, 0/1/2), and SetMaterialFlag (0x400 off,
   0x200 off, 4 on). It then moves to the global root through
   `RetailActorGraph::registerShadow` (the device root `addChild`). Word 10 is
   the shadow.
7. Words 11..16 are the four wheels, `car_body-node` and
   `dummy_p_smoke_00-node`. When the smoke dummy is present, words 17 and 18
   are `findOrCreatePool("./p_smoke_00.bdae" / "./p_fire_00.bdae", 5,
   CGameFactory)` on the existing `RetailScenePoolManager`, stored as integers.

The GS3DStuff and ISceneNode operations are the existing native ones. They are
reached through `RetailVehicleHost::sceneOperations`, which must return the
existing `RetailActorAnimationHost` over the genuine retained scene. The
following are checked native domain choices:

* a NULL door animator throws (the original dereferences it in `drop`);
* a missing shadow throws (the original dereferences it in `getChildren`);
* a parameter count below 19 throws (the original writes 19 words whatever the
  count).

## Load tail

* `loadExplosion("./anim_car_explode.bdae")`: `explosionAnimator` is host
  `constructAnimator`. When that is non-NULL, `explosionTimeline` is host
  `animatorTimeline` (vt+0x44). The vehicle owns both. `explode` and `repair`
  now read `explosionTimeline` themselves; `hasExplosionTimeline` is removed
  from the host. `~Vehicle` releases the construction reference right after
  the `dropExplosionAnimator` observation.
* `new CarSounds` is the vehicle-owned `RetailCarSounds` over host
  `carSoundCallbacks` (`CarSounds::s_SoundCallbacks`). The Load tail then sets
  carSoundMode 0, parameters load 0, soundMaximumSpeed = float(+160) and
  soundLoadCountdown 0 on the vehicle's `RetailVehicleSoundFeed`.
* For types 0..3 of record +176, `initSounds` does what Init*Sounds does. It
  writes previousSoundLoad 0, soundMinimumRpm 1000, soundMaximumRpm,
  soundRpmRange, previousSoundRpm 1000 and previousSoundGear = float(gear). It
  then runs `RetailCarSounds::init` with the producer's settings.
* `~Vehicle` releases the CarSounds right after the `destroyCarSounds`
  observation.
* `carSoundMode`, `start/stop/updateCarSounds` and `destroyCarSounds` stay
  host methods, because they are compared as OG-109 calls. A production host
  implements them over `soundFeed()` and `carSoundsObject()`.

Removed host methods: `setupSceneNode`, `loadExplosion`, `initSounds` and
`hasExplosionTimeline`. Added host methods: `constructAnimator` 0x298069,
`animatorTimeline`, `texture`, `rootRecord`, `sceneOperations`, `gameFactory`
and `carSoundCallbacks`. The OG-108/OG-109/OG-142 fixtures still match
exactly. The test host answers the explosion timeline from the scenario's
configured presence.

## Evidence (OG-157)

`port/build/reviews/OG-157/og157_world.py` imports the unmodified OG-155 oracle
(`og155_world.py` over `og145_world.py`) and runs, as original ARM code, `Vehicle::setupSceneNode`
0x309a4d, `NPC::setupSceneNode` 0x2fd8bd, `Character::bindAnimation` 0x2f23fd,
`Vehicle::loadExplosion` 0x309045, the four `Vehicle::Init*Sounds`, the CarSounds
ctor, `CarSounds::Init` 0x35047d, `SetRPMFilterCoefficients`,
`InitOnOffCrossFadeGains` / `SoundFade::InitFadeGains` and the CarSoundSettings /
CarSoundParameters ctors and dtor. Its `SceneNodeManager::manage` endpoint calls
the owner's real vtable slot 0x08 once per not-yet-managed pool node. Soft-float
and libm imports are host IEEE operations. The comparison is in WORLD_LOAD.md
("OG-157").

# Vehicle grabSceneNode / dropSceneNode and tire trails (OG-161)

| Original (retail Thumb address) | Native |
| --- | --- |
| `Vehicle::grabSceneNode` 0x310499 | `grabSceneNode` override; the copied words are `pooledScene()` (`RetailVehiclePooledScene`) |
| `Vehicle::dropSceneNode` 0x309f0d | `dropSceneNode` override |
| `UpdateCarTireTrails` 0x309601 trail body, the UpdatePhysic stop, `stopDriving` 0x309189 / `~Vehicle` 0x311499 FreeTrail loops, `startDriving` 0x311149 SetSegmentWidth | native over `RetailTrailManager` (`trailManager()`, GS3DStuff::GetTrailMgr 0x2daced); `tireTrails()` is wheelTrails +796..+808 |

## grabSceneNode

1. `LevelObject::grabSceneNode(19, &params)`. When the base returns without a
   grab (scene present, no pool), `params` stays NULL. The original then
   dereferences it, so the native port throws.
2. Words 0..15 become the vehicle's repairVisualState +908 (also the damage
   morph that `bindDamageMorph` names), door animators +760/+764, doors
   +316/+320, skin +324, interior +328, textures +408/+412, repair material
   +416, shadow +672, wheels +676..+688 and exterior +692. Skin, wheels and
   exterior are also bound for the physics core (`bindSceneNodes`).
3. When word 16 (the smoke dummy) is present:
   * pools 17/18 are stored (+812/+892);
   * `findOrCreatePool("car_light_00.bdae" / "car_light_01.bdae" / "cop_lights.bdae", 8, CGameFactory)`
     gives +824/+828/+880;
   * seven owner-less grabs give glass (smoke pool) +816, light (fire pool)
     +896, lights[0..3] +832..+844 (two from each light pool) and siren +884;
   * then, in order: SetMaterialFlag(glass, 2, false), SetMaterialType(glass,
     25), SetMaterialType(light, 13), `_resetLights`, SetMaterialFlag(siren,
     2, false), and setVisible(false) on glass, light and siren;
   * glass and light first-animator `getTimelineCtrl` are read, and
     `setLoop(false)` runs when non-NULL;
   * +820 = word 16. The scene root's `getSceneNodeFromUID` gives
     dummy_light_01 +848, dummy_light_02 +852 and cop_lights +888, and the
     two light offsets +856/+868 come from their positions;
   * `addChild`: glass and light under +820; the four lights under +848/+852
     only when both are present; siren under +888 when present.
4. `CreateBody` when flags bit 0 is set. Then enableSkinning(false),
   enableBackfaceCulling(true) and toggleInterior(false).

## dropSceneNode

1. Shadow setVisible(false) when present.
2. The non-virtual `LevelObject::dropSceneNode`.
3. Words 0..15, +820, +848, +852, +672 and +888 are cleared, which also
   unbinds the damage morph and physics nodes.
4. The seven pool drops, then glass, light, lights and siren are cleared.

The pool ids and the light offsets survive a drop. A second drop without a
scene still clears the words and drops NULL identities. Both are original
false returns.

## Host boundary

* The pool work is the existing `RetailScenePoolManager` (`world().pools`).
* The UID lookups and positions are native `RetailActorSceneNode::findUid` /
  `position` on the vehicle scene root.
* The scene operations on the grabbed nodes are the existing host methods,
  with the new `RetailVehicleNode::siren` (pooledNode884): `setMaterialFlag`,
  `setMaterialType`, `resetLights`, `setVisible` and `timeline`.
* New host methods:
  * `setTimelineLoop` (ITimelineController::setLoop);
  * `addPooledChild` (mount `addChild`). `RetailActorGraph::setParent`
    accepts only the global root, so a pooled root under a node of another
    scene stays the host's edge;
  * `trailManager`.
* Removed host methods: `updateTireTrail`, `stopTrails`, `freeTrails` and
  `setTrailSegmentWidth`.
* A production host answers `hasNode` / `setVisible` / `timeline` and the
  other node operations of a pooled vehicle from `pooledScene()`.
* `rootRecord` must return the scene's CarFactory `RetailDeformationMesh`.

## Tire trails

The native code follows PARTICLES.md:

* `updateCarTireTrails`: AllocTrail when absent (skip on NULL),
  `setColor(0, 0, 0, alpha)`, `update(p, {0, 0, 1}, false)`.
* UpdatePhysic: `stop()` on every present trail.
* `freeTireTrails` (stopDriving with the Player driver, `~Vehicle`):
  `freeTrail` and NULL.
* `startDriving`: `setSegmentWidth(float(tireWidth))`.

`retailLoadGs3dTrailManager` is GS3DStuff::load's `Init(4, 60, 0, 600, 25,
0.15)`. GS3DStuff::update's per-frame `RetailTrailManager::update` (after the
vehicles) belongs to the unported GS3DStuff owner.

## Evidence (OG-161)

`port/build/reviews/OG-161/` (ignored):

* `h/og161_trails.py` puts the original GS3DStuff trail owner into the
  OG-108/OG-109/OG-142 harness (`h/`, otherwise the OG-142 copy). It runs
  `new TrailMgr` plus the real `TrailMgr::Init`, and the original Vehicle
  code reaches the real `AllocTrail`, `Trail::Update`, `FreeTrail` and
  `SetSegmentWidth`. The harness calls the real `TrailMgr::Update` after
  `Vehicle::step`.
* The four fake trail objects, the Trail::Update / FreeTrail /
  SetSegmentWidth endpoints and log codes 12/62/80/82 are gone.
* Every frame hash now includes each manager trail's used byte, its 13 state
  words, the FNV-1a32 of its point and vertex words, and the vehicle's
  wheelTrails indices. The OG-109 teardown appends the manager after
  `~Vehicle`.
* Both sides were re-captured from the original (`trail_gen.sh`). The
  unmodified OG-142 harness first regenerated the old fixture byte for byte
  (`base_gen.sh`).
* `retail_vehicle_test` results:
  * OG-108 physics: 6 scenarios, 3,600 frames, 986,837 compared words;
  * OG-109/OG-142 state machine: 7 scenarios, 3,780 frames, 1,427,384
    compared words and 542 teardown words (three AI scenarios: 2,180
    frames, 826,765 words).
  * The drive-player and ai-scripted scenarios allocate, draw and free two
    trails. The wreck and drive scenarios change the segment width.
* `h/og161_grab.py` runs the original `Vehicle::grabSceneNode`,
  `Vehicle::dropSceneNode`, `LevelObject::grab/dropSceneNode`, the
  `Vehicle(int)` ctor and the whole original SceneNodeManager (getInstance,
  findOrCreatePool, extend, manage, grab, drop, the CRC map and STLport
  containers, `CCustomFileSystem::getAbsolutePath`).
  * The owner setups are OG-157 word-layout endpoints.
  * Three vehicles of one metatype share a 2-node car pool. Scene variants:
    all mounts, no cop_lights, no smoke dummy.
  * 17 grab/drop steps include pool exhaustion (construct + setup), node
    reuse, the light-pool swap order and a drop without a scene.
* `retail_vehicle_test` replays these steps with the real native setup
  (`retail_vehicle_grab_original.inc`, 18 steps, 396 call words, 5,739 state
  words): every host call, the pool state (minimum, used, per-node free /
  scene / parameters), every grabbed word, the light offsets, the pool ids,
  the pooled scenes' parents and the root visibility.

## OG-161 limitations

* Not exercised: the `CreateBody` branch of grab (fixture vehicles have
  flags bit 0 clear) and variant 3 (no dummy_light_02, lights not
  attached).
* `_resetLights`, the light-mount host methods (`hasLightMounts`,
  `lightMountOffsets`, ...) and the explosion/siren node operations stay
  host calls.
* No production `RetailVehicleHost` or GS3DStuff owner exists, so trails are
  still not drawn (PARTICLES.md).

## city_view vehicle node frames and skins (OG-185)

city_view places vehicle nodes with the original `retailSceneRelative` (SKINNING.md,
"city_view skinned actor streams"). Before this change it used the opposite rotation sense
for non-skeleton nodes. `city_actor_canonical_test --assets` reports what moved, compared
with the canonical node absolutes, for all 21 models:

* **Origins.** Unchanged for every `dummy_door_*`, `dummy_light_*` and wheel pivot node.
  Seat, exit and door positions (`vehicleCharacterTransform`) use only the door dummy's
  translation through identity-rotation parents, so they do not move. Wheel pivots do not move.
* **`car_limo` `wheel_front_right-node1`.** Its absolute origin moves 8.78 cm. Its mesh is
  now the X mirror of `wheel_front_left`, as in the canonical scene.
* **Hummer and Hummer red `wheel_back_right-node1`.** The origin moves 0.001 cm.
* **Door dummies.** The axes of every `dummy_door_*` node (and of its `_PIVOT` child on the
  hummers) flip, with an axis difference of 2. No city_view consumer reads those axes.
* **Light mounts.** The axes of `dummy_light_01/02` change, by 0.001 to 0.64 per model.
  `cityVehicleLightFrames` orients the light meshes with these axes.
* **Cooper wheel pivots.** The axes of cooper's `wheel_*-node_PIVOT` change. The wheel meshes
  under them equal the canonical stream.

Vehicle skins (interior and body) now draw the skinned stream at rest as well as during door
animations. The body skin's damage morph is skinned each frame.

# Vehicle physics host part and the spawn callees (OG-197, HOST_INVENTORY.md K09)

`world_host_vehicle_physics.h` / `.cpp`: `RetailWorldVehiclePhysics`. It is OG-201's production
`RetailSpawnVehicleCallees` / `RetailSpawnPhysicCallees` (world_host_spawn.h) and the K09 part of
`RetailVehicleHost`, whose overrides the K08 facade forwards to it.

## Ported functions

| Original | Native |
| --- | --- |
| `Vehicle::clean` 0x310dcd (vt+0x80) | `RetailWorldVehiclePhysics::clean`: `AIManager::getInstance()->removeAI(this)` 0x340671 over the K21 manager and view, then `RetailVehicle::clean` |
| the rest of `Vehicle::clean`, `Vehicle::DestroyWheels` 0x309e69 | `RetailVehicle::clean`: with a body, DestroyBody +636 / +640, delete the body's Box2DUserInfo (when set) and NULL it, DestroyBody, body = NULL, +672 `setVisible(false)` (host, no NULL test), delete PhysicAttributes +24, `EventManager::raise(EvVehicleDeactivated(this))` (host `vehicleDeactivated`); without a body, nothing |
| `Vehicle::setSpeed` 0x30bccd | `RetailVehicle::setSpeed(RetailHeightController &)`: lanes = `s_neighborsWrongWay` >> 6 (0 counts as 1); kind 6: +976 = 0, +780 = +776; otherwise +776 = +976 = +780 = float(lanes) * maxSpeed / 5; the three bodies' linear velocity = speed * GetFront XY; +116 / +120 = the body's; then the lane ordinal |
| the PhysicInfo tail of `setSpeed` (0x30bd8c..0x30bf24) | `RetailHeightController::setLaneOrdinalFromPosition`: the lane edge from wrong-way bits 4..5 (nonzero: e = bits % 3, direction V[e] - V[e+1], start V[e+1]) or bits 0..1 (e = (bits + 1) % 3, direction V[e+1] - V[e], start V[e]) of the s_heightmap triangle; normalize 0x20a2d1; ((p - start) - translation) . direction / 500 + 1 through `__fixunssfsi` 0x401034 (NaN, negative, below 1: 0; 2^32 and above: 0xffffffff) into the u16 +0x52; clamped to [1, lanes] |
| `PhysicAttributes::Init` 0x3200f9 | `RetailHeightController::init`: PhysicInfo[0] node = `s_heightmap`, buffer = material, offset = triangle, the translated vertices, the normalized normal, cache = position, `UpdateEdgesCollisions(0)`. changed (+0x3c), the ground flags, the random-edge cursor and +0x52 / +0x54 are not written (unlike `initializeSelected`) |
| `PhysicAttributes::GetHeight(p, 0, false)` 0x31ff49 | the existing `RetailHeightController::height` |
| `Vehicle::toggleInterior` 0x307e2d, `enableBackfaceCulling` 0x308045, `showWheels` 0x309079 / `hideWheels` 0x3090b1, `GS3DStuff::SetVisibility` 0x2dc039 | `RetailWorldVehiclePhysics` methods and `retailGs3dSetVisibility` (node vt+0x98 `getMaterialCount` != 0: vt+0x50 `setVisible`; then every child) |

The spawn callees resolve LevelObject +24. A Vehicle's PhysicAttributes is the K45
`RetailVehiclePhysicAttributes`, whose `RetailHeightController` the K45 owner hands out
(`RetailVehicleAttributeControllers`). A Character's is `RetailCharacterPhysics::actor().heightController()`.
Anything else, or a NULL +24, throws.

## Accessors added

* `RetailVehicle::physicAttributesObject()`: the vehicle-owned PhysicAttributes (+24), a read-only identity.
* `RetailHeightController::wrongWay(slot)`: `s_neighborsWrongWay[buffer][offset / 3]` of a slot's triangle.

## K09 RetailVehicleHost methods

Answered on native owners: `playerVehicle` (`RetailPlayerObject::getVehicle` and the K20 seat's Vehicle),
`hasLightMounts` / `lightMountOffsets` (+848 / +852, +856 / +868: only `grabSceneNode` writes them),
`toggleInterior`, `enableBackfaceCulling`, `setWheelsVisible`, `lrand48` (`RetailRandom48`),
`carSoundMode` / `startCarSounds` (`RetailVehicleSoundFeed`), `realTime` (`RetailDeviceTimer`),
`vehicleDeactivated` (EvVehicleDeactivated 21 on the session's `RetailEventManager`), `setNodeRotation`
and `trailManager` (`RetailSessionHost::trailManager`). The other 24 are open; HOST_INVENTORY.md K09
names each blocker: the UpdatePhysic light / siren tail and `_resetLights` (GS3DStuff::SetMaterialType
has no native setter), the door state and animations, the explosion animator timeline, the non-pooled
Load scene block, the Player / Character fields of K04 / K17, `playSound` (K12) and `enableSkinning`.

## Evidence

`port/build/og197/og197_oracle.py` runs the original functions under unicorn (the OG-108 framework):
`PhysicAttributes::Init` over a poisoned PhysicInfo (4 cases: every word and the UpdateEdgesCollisions(0)
call), `Vehicle::clean` (no body, full, no wheels: the call order and the raised event; two more NULL
cases of the original are printed as evidence) and `Vehicle::setSpeed` (24 cases over the 4 GetFront /
GetPosition fixtures that `world_host_vehicle_physics_test --probe` prints: lane counts 0..3, every edge
selection, kind 6, a negative projection, lane ordinals 1..3). `world_host_vehicle_physics_test`
compares them bit for bit with the native functions through `RetailWorldVehiclePhysics`, and checks the
host methods above.

## World load

With the session rig composing `RetailWorldVehiclePhysics` as both spawn dependencies, step 5's
CreateAllSpawnInstances runs `Vehicle::clean` on the first pool Vehicle and stops at its first
statement: the K21 `AIManager::getInstance` 0x2dbae9.

# Vehicle scene host part (OG-193, HOST_INVENTORY.md K08)

`world_host_vehicle_scene.h` / `.cpp`: `RetailWorldVehicleScene`, the K08 part of `RetailVehicleHost`
(the scene, material, sound-teardown and timeline callees of Load / loadExplosion / setupSceneNode /
grabSceneNode / Update / explode / repair / ~Vehicle). The K08 facade forwards each override of the same
name to it. The session's owners are accessors resolved per call (they exist once the session does);
the other clusters' callees are constructor dependencies: `RetailVehicleSceneSound` (K12: CarSounds
callbacks, `SoundManager::stop` 0x353375, radioStation +0x34, `stopRadio` 0x353389) and
`RetailVehicleSceneTextureFiltering` (the ITexture filter owner of `GS3DStuff::SetMaterialFiltering`
0x2dc4a9, K04's `RetailTextureFilterState`).

## K08 methods

| Method | Native implementation |
| --- | --- |
| `player` | `PlayerTest::GetPlayer` 0x300dc9 as the Character (NULL allowed: `_cleanupSounds` compares it) |
| `constructAnimator` / `animatorTimeline` / `rootRecord` | `RetailVehicleSceneBindings` (OG-169) |
| `texture` | `RetailVideoDriverTextures::getTexture` (OG-191); the identity is the driver's `Texture` record (NULL: no file) |
| `sceneOperations` | `RetailActorAnimationHost` over the CCarFactory construction owning the pooled scene, the graph and the anim_ingame globals |
| `gameFactory` | the session's CGameFactory |
| `carSoundCallbacks` | K12 |
| `hasNode` | the original pointer test (scene root, +672, +328, +816, +896, +416, +324, +884) |
| `setVisible` / `setNodePosition` | ISceneNode vt+0x50 / vt+0xb4 on that node (NULL throws) |
| `setMaterialFlag` / `setAlpha` / `setColor` | `setRetailActorMaterialFlag` / `setRetailActorAlpha` / `setRetailActorColor` (GS3DStuff 0x2dc0ed / 0x2df34d / 0x2ded05) |
| `setMaterialFiltering` | the texture-filter owner, node level |
| `resetTransform` | `retailVehicleSceneResetTransform`: CSceneNode::resetTransform 0x2aed95 for 'daen' / the scene root (SNode TRS when present, then every child), ISceneNode::resetTransform 0x272ae1 (`bx lr`) for the mesh / skin / particle / light / force classes; a CustomBillboardSceneNode throws (its +0x16c SNode word is not established) |
| `stopSound` | K12 `stop(id, -1, 0)` |
| `saveAndStopRadio` | `_cleanupSounds` 0x309124: the vehicle's OG-165 `RetailVehicleRadio::saveAndStopRadio` (+196 `savedStation` = SoundManager +0x34, `stopRadio`) over the K12 dependency (a `RetailVehicleRadioAudio`) |
| `stopCarSounds` / `updateCarSounds` | `RetailVehicleSoundFeed::stopDriving` / `update` over the vehicle's CarSounds (NULL throws) |
| `vehicleDestroyed` | EvVehicleDestroyed (id 0x14 = 20, vehicle +8; ~Vehicle 0x311544) on the session's EventManager |
| `displayOnMinimap` | `retailScriptManagerDisplayOnMinimap` over the application MiniMap |
| `destroyCarSounds` | ~Vehicle 0x311566: `delete carSounds` = CarSounds D2 0x3502a8 (StopAllSounds 0x34f3a5 first); `delete carSoundParameters` (D2 0x34f154 is `bx lr`) |
| `dropExplosionAnimator` | ~Vehicle 0x3115e6: the +952 construction reference's drop (NULL throws). First it clears the timeline callback when it is this vehicle's VehicleExplosionAnimCallback: the scene may still list the animator (a vehicle destroyed mid-explosion), and the original's callback would then run `postExplosion` on the freed Vehicle. The clear differs from the original only where the original is that use-after-free |
| `setMaterialType` | blocker: RetailActorMaterial has no type setter; the +0x155 / +0x174 transparency cache is not modelled |
| `timeline` (K09, closed here) / `jumpTimeline` / `setTimelineScale` / `setTimelineLoop` | OG-246: `(*node->getAnimators().begin())->getTimelineCtrl()` with no size test (grabSceneNode 0x3106c4, Update 0x313b3a / 0x313c7e) = `retailFirstAnimatorTimeline` (an empty list throws); `timeline` is its +0x10 / +0x14 (`RetailTimeline::startTime` / `endTime`), NULL is no timeline; then `jumpTo` (vt+0xc), `setScale` (vt+0x48), `setLoop` (vt+0x40); a NULL controller throws (the callers test it first). The pooled `repairGlass` (p_smoke_00) / `repairLight` (p_fire_00) roots carry their `constructScene(true)` 0x297e18 animator since the CGameFactory construction runs the tail (WORLD_LOAD.md "Factory animator tail") |
| `addPooledChild` | blocker: RetailActorGraph has no cross-scene parent edge |

K09 rows closed here: `startExplosionAnimation` (explode 0x31312a: addAnimator(+952), setClip(0),
setLoop(false), jumpTo(startTime), callback = VehicleExplosionAnimCallback(this) =
`retailVehicleExplosionAnimCallback` -> `postExplosion`) and `removeExplosionAnimation` (repair 0x30ba0a:
vt+0x80 removeAnimator(+952)). The other OG-197 K09 open rows stay open: `loadScene` / `finishLoadScene` /
`removeShadow` (the non-pooled Load scene block is unported), `setBodyTexture` (no material texture-layer
setter), `timeline` (the first-animator view above).

## RetailVehicle additions

* `radio()`: the vehicle's own OG-165 `RetailVehicleRadio` (its `savedStation` is +196, Vehicle(int) 0x30a9dc stores 0; `defaultStation` +0x128, which Load stores). It replaces a separate +196 field: `RetailVehicleRadio::saveAndStopRadio` (shared with `cleanupSounds`) writes it and `onCameraEnter` reads it. Its `enabled` / `started` (flags344 bits 23 / 24) are not yet written (OnSpawn / enable are unported); its `carSoundMode` / `sound119Playing` are the struct's `RadioPlayback` words, the vehicle's being `soundFeed().mode` and the skid byte.
* `takeCarSounds()` / `takeExplosionAnimator()`: hand ~Vehicle's +428 owner and +952 reference to the host
  methods that delete / drop them (~Vehicle's own releases then find them empty).

## Evidence

`port/build/og193/og193_oracle.py` runs `Vehicle::_cleanupSounds` 0x3090e9 (5 cases: driver == / != GetPlayer,
the +793 skid byte) and `collada::CSceneNode::resetTransform` 0x2aed95 (a tree with SNode-less root, CSceneNode
and ISceneNode classes; recursive and not) under unicorn into `tests/world_host_vehicle_scene_original.inc`.
`world_host_vehicle_scene_test` compares the natively reachable cleanup cases word for word (stopDriving)
and the reset TRS bit for bit, and checks every other method over its native owner (the explosion timeline
runs to its end and calls postExplosion; a vehicle destroyed mid-explosion leaves its animator on the
scene, and the timeline's end then calls nothing).

`RetailWorldSession` composes the part (`vehicleScene()`, built after `vehiclePhysics()` and outliving the
loader) over its bindings, factories, graph, anim_ingame globals, session host EventManager, Player
slot, the application video driver's textures and the CHudManager MiniMap; the K12 and texture-filter
callees are `RetailWorldSessionOwners::vehicleSceneSound` / `vehicleTextureFiltering`. The rig facades
of `tests/world_session.cpp` / `tests/world_host_player.cpp` forward the K08 rows to it; the retail step-5
setupSceneNode / Load reaches (constructAnimator, animatorTimeline, texture, rootRecord,
sceneOperations, gameFactory, carSoundCallbacks) are production.
