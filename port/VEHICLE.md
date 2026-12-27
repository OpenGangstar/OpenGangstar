# Native Vehicle physics core (OG-108), state machine (OG-109) and AI driving (OG-142)

Status: implemented in `retail_vehicle.h/.cpp` and compared with original execution by `tests/retail_vehicle.cpp` and the
generated fixture `tests/retail_vehicle_original.inc`. `RetailVehicle` derives from the canonical `RetailLevelObject`. The
game session creates every car of the level as a `RetailVehicle` and steps it with `RetailWorldUpdate::advance`.

| Original (retail Thumb address) | Native |
| --- | --- |
| `Vehicle(int)` 0x30a955 physics defaults | `RetailVehicle(world, b2World&, host)` |
| `Vehicle::Load(Structs::Car const&)` 0x30ff41 | `load(CityMetatypeRecord, carFactory)` / `load(CityVehicleDefinition, type, carFactory)` |
| `Structs::Vehicle::Read` 0x315165 | `readVehicleBody`, shared by `loadCityVehicleMetatypes` and `readCityVehicleDefinition` |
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
  nodes by UID; pooled vehicles get them from the pool setup (grabSceneNode
  words 5 and 11..15). Both write the one +324 / +676..+688 / +692 words
  (`pooledScene()` skin / wheels / exterior, OG-370) that the physics core reads.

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
  `explode` is `retailExplodeStageVehicle` (retail_vehicle_explosion.h) over the vehicle itself: `RetailVehicle` is the
  `RetailStageExplodeHost` (+900 gate `exploding`; `call` runs one of the eleven callees in call-site order: stage,
  highlight344, effects, applyExplosionDamage, stopDriving, raiseVehicleDestroyed, stopSiren, cleanupTargetDetection,
  exploded (+421), hideHighlight, recordDestroyedVehicle) and the `RetailVehicleExplosionStage::Host` (`immobilize`,
  `hideWheels`) of the one static `RetailVehicleExplosionStage::postExplosion`.
  With the player in the car: MISSIONS.md "Vehicle::explode".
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

## OG-109: what these runs do not cover

* Doors, lights, siren lights, timelines, sounds and scene materials are host
  calls; these runs do not compare them.
* Not reached: the explosion fade (vehicles loaded from metatypes are named,
  and the fade runs only for unnamed ones), the `tagForKill`ed finished branch
  (`tagForKill(true)`), the
  Lock-not-targeted explode path, door closing with an open door and the
  `unknown511` stop-drag interaction with braking. The skid (123), brake (106)
  and landing/impact sounds are reached in `drive-player`. The original leaves `unknown960` (fade timer)
  uninitialised until `repair`/`OnDespawn`; native starts it at -5000 (see "The wreck of a car that was never repaired").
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
| `playSiren` 0x312021, `stopSiren` 0x308171 | `playSiren`, `stopSiren` |
| `getPathToFollow`/`setCurrentWaypoint`/`getCurrentWaypoint`/`loopPathToFollow`/`setPathToFollow`/`isLoopingOnPathToFollow` 0x307f29..0x307f85 | same names |

Fields modelled: destination +248, adjusted destination +260, reachable
+272, driveToLocation flag +273, aiTarget +140, waitDuration +404 (waitElapsed
+400 existed), sirenChannel +384, pathToFollow +300 / currentWaypoint +304,
+780 (written only by `setSpeed` 0x30bccd), basisX/basisY and the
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

## OG-142: what these runs do not cover

* Host calls in these runs: `canSeeLevelObject` 0x317381 (line-of-sight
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
  obstacles in the world, so adjusted == destination every frame).
* `Randomizer::rand` and `lrand48` are deterministic host stand-ins on both
  sides; the Irrlicht/bionic generators are not modelled.

# Vehicle scene setup and Load tail (OG-157)

| Original (retail Thumb address) | Native |
| --- | --- |
| `Vehicle::setupSceneNode` 0x309a4d | `setupSceneNode` |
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
  host methods, because they are compared as OG-109 calls. The session's host implements them over `soundFeed()` and `carSoundsObject()`.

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
   +416, shadow +672, wheels +676..+688 and exterior +692. The physics core
   reads those same skin, wheel and exterior words (OG-370: no second copy).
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
  * `addPooledChild` (mount `addChild`). At OG-161 `RetailActorGraph::setParent`
    accepted only the global root, so the edge was the host's; since OG-248 it
    is RetailActorGraph's OG-244 nested scene edge (K08 table below);
  * `trailManager`.
* Removed host methods: `updateTireTrail`, `stopTrails`, `freeTrails` and
  `setTrailSegmentWidth`.
* The session's host answers `hasNode` / `setVisible` / `timeline` and the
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
0.15)`. GS3DStuff::update's per-frame `RetailTrailManager::update` runs after the vehicles.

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

## OG-161: what these runs do not cover

* Not exercised: the `CreateBody` branch of grab (fixture vehicles have
  flags bit 0 clear) and variant 3 (no dummy_light_02, lights not
  attached).
* `_resetLights`, the light-mount host methods (`hasLightMounts`,
  `lightMountOffsets`, ...) and the explosion/siren node operations stay
  host calls.

## Scene frames of the car models (OG-185)

The nodes of a car are placed with the original `retailSceneRelative` (SKINNING.md). The skins (interior and body) draw the
skinned stream, and the damage morph of the body skin is skinned each frame.

# Vehicle physics host part and the spawn callees (OG-197, HOST_INVENTORY.md K09)

`world_host_vehicle_physics.h` / `.cpp`: `RetailWorldVehiclePhysics`. It is the session's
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
and `trailManager` (`RetailSessionHost::trailManager`). The other 24 were open; the OG-197 continuation
(below) answers 10 of them, 4 are other parts' and 10 still throw.

## Evidence

`port/build/og197/og197_oracle.py` runs the original functions under unicorn (the OG-108 framework):
`PhysicAttributes::Init` over a poisoned PhysicInfo (4 cases: every word and the UpdateEdgesCollisions(0)
call), `Vehicle::clean` (no body, full, no wheels: the call order and the raised event; two more NULL
cases of the original are printed as evidence) and `Vehicle::setSpeed` (24 cases over the 4 GetFront /
GetPosition fixtures that `world_host_vehicle_physics_test --probe` prints: lane counts 0..3, every edge
selection, kind 6, a negative projection, lane ordinals 1..3). `world_host_vehicle_physics_test`
compares them bit for bit with the native functions through `RetailWorldVehiclePhysics`, and checks the
host methods above.

## OG-197 continuation

`RetailWorldVehiclePhysics` (the session's `vehiclePhysics()`, composed since OG-239; the session's and
the test rigs' facades forward to it) answers 10 more `RetailVehicleHost` rows:

| Original | Native |
| --- | --- |
| `Vehicle::_resetLights` 0x30805d | `resetLights`: for the pairs (+832, +836) and (+840, +844), when both are non-NULL: GS3DStuff::SetMaterialFlag(a, 512, 0), (b, 512, 0), (a, 2, 0), (b, 2, 0), SetMaterialType(a, 13), (b, 13) (`setRetailActorMaterialFlag` / `setRetailActorMaterialType`, OG-234), a / b vt+0x50 `setVisible(false)` |
| UpdatePhysic 0x30e948 | `rearDamage`: the +908 damage morph's rear weight (+0x3c entry +0x14 = `RetailVehicle::damageWeight(1)`, now public with `hasDamageMorph`); the caller compares it as a double with 0.35. A NULL +908 throws |
| UpdatePhysic 0x30e964..0x30ea04 | `setLightMounts`: +848 then +852 vt+0xb4 `setPosition` of the offsets RetailVehicle rotates (quaternion::set 0x2185c9(-rot +148, -rot +152, 0) times +856 / +868 plus spring[3] / spring[2] offset in z) |
| UpdatePhysic 0x30f904 (+132 == 3) / 0x30f99c (+132 == 1) | `selectLights`: lights 0, 1 `setVisible(direction == 1)`, 2, 3 the other; the shown pair's first animator timelines (`retailFirstAnimatorTimeline`), both computed then both tested: jumpTo(own +0x10 start), then setScale(1) |
| UpdatePhysic 0x30ea3a..0x30eb24 | `lightsOff`: all four hidden; with all four timelines: t0 / t1 jumpTo their start, setScale(0), then t2 / t3 jumpTo t0's / t1's start (the original's registers), setScale(0) |
| UpdatePhysic 0x30f266 / 0x30f1ee (+240 == 3, flags344 bit 27) | `siren`: on: vt+0x4c getVisibility 0x272879 (`visible()`, +300); hidden: SetMaterialFlag(512, 0), (2, 0), SetMaterialType(13), setVisible(1), timeline vt+0x40 setLoop(1), jumpTo(start), setScale(1). Off: setVisible(0), then setLoop(0), jumpTo(start), setScale(0) |
| `Vehicle::enableSkinning` 0x309171 -> `CSkinnedMeshSceneNode::setIsSkinningEnabled` 0x2b2575 -> `CColladaSkinnedMesh::setIsSkinningEnabled` 0x2b1111 | `enableSkinning`: NULL +324 returns; else the +0x14c mesh's process in the vehicle scene's live `RetailActorDeformationPipeline` (`RetailActorScene::deformation()`), `setSkinningEnabled` |
| ~Vehicle 0x311674 / 0x311690 | `playerMoveTarget` (PlayerTest +368 through the K21 `RetailAiWorld::playerUnknown368`, the one `moveToTarget` record), `playerLeaveDestroyedVehicle` (stopDriving(7, true) 0x304701, setVehicle(0), +312 = 0, `RetailPlayerObject::setLastUsedVehicle(0)` 0x301ebd, which `setVehicleName` now also uses), `playerStopMovingTo` (initMoveTo(0) 0x300dc1, stopMoving(false) 0x3019c9, flags240 &= ~0x1000) |

The other rows of `RetailVehicleHost` belong to the scene part (next chapter), the sound part (`RetailWorldSound`) and the
contact part.

`RetailHeightController::initializeSelected` and `init` are both the private
`selectTriangle` (validate, s_heightmap node, triangle, translated vertices, normal, cache,
UpdateEdgesCollisions(slot)); `initializeSelected` also sets changed (+0x3c), `init` does not.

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
| `resetTransform` | `retailVehicleSceneResetTransform`: CSceneNode::resetTransform 0x2aed95 for 'daen' / the scene root (SNode TRS when present, then every child), ISceneNode::resetTransform 0x272ae1 (`bx lr`) for the mesh / skin / particle / light / force classes; OG-344: every 'daer' runs 0x2aed95 too: a CRootSceneNode (`scene`'s root or a pooled scene root grabSceneNode mounted below +16, which the retail repair reaches; ctor 0x29d18e CSceneNode(db, NULL)) writes nothing and recurses, a CustomBillboardSceneNode resets to its own SNode (ctor 0x2f7bf1 stores the SNode argument at +0x1d0, the +0x64 CSceneNode subobject's +0x16c); a child with an addChild edge reads its SNodes from its own scene's source |
| `stopSound` | K12 `stop(id, -1, 0)` |
| `saveAndStopRadio` | `_cleanupSounds` 0x309124: the vehicle's OG-165 `RetailVehicleRadio::saveAndStopRadio` (+196 `savedStation` = SoundManager +0x34, `stopRadio`) over the K12 dependency (a `RetailVehicleRadioAudio`) |
| `stopCarSounds` / `updateCarSounds` | `RetailVehicleSoundFeed::stopDriving` / `update` over the vehicle's CarSounds (NULL throws) |
| `vehicleDestroyed` | EvVehicleDestroyed (id 0x14 = 20, vehicle +8; ~Vehicle 0x311544) on the session's EventManager |
| `displayOnMinimap` | `retailScriptManagerDisplayOnMinimap` over the application MiniMap |
| `destroyCarSounds` | ~Vehicle 0x311566: `delete carSounds` = CarSounds D2 0x3502a8 (StopAllSounds 0x34f3a5 first); `delete carSoundParameters` (D2 0x34f154 is `bx lr`) |
| `dropExplosionAnimator` | ~Vehicle 0x3115e6: the +952 construction reference's drop (NULL throws). First it clears the timeline callback when it is this vehicle's VehicleExplosionAnimCallback: the scene may still list the animator (a vehicle destroyed mid-explosion), and the original's callback would then run `postExplosion` on the freed Vehicle. The clear differs from the original only where the original is that use-after-free |
| `setMaterialType` | OG-234: GS3DStuff::SetMaterialType 0x2dc0a5 = `setRetailActorMaterialType` on the node (its materials' SMaterial +4 and the mesh nodes' +0x155 notification, then every child; MATERIAL_RENDERERS.md "Material type setter") |
| `timeline` (K09, closed here) / `jumpTimeline` / `setTimelineScale` / `setTimelineLoop` | OG-246: `(*node->getAnimators().begin())->getTimelineCtrl()` with no size test (grabSceneNode 0x3106c4, Update 0x313b3a / 0x313c7e) = `retailFirstAnimatorTimeline` (an empty list throws); `timeline` is its +0x10 / +0x14 (`RetailTimeline::startTime` / `endTime`), NULL is no timeline; then `jumpTo` (vt+0xc), `setScale` (vt+0x48), `setLoop` (vt+0x40); a NULL controller throws (the callers test it first). The pooled `repairGlass` (p_smoke_00) / `repairLight` (p_fire_00) roots carry their `constructScene(true)` 0x297e18 animator since the CGameFactory construction runs the tail (WORLD_LOAD.md "Factory animator tail") |
| `addPooledChild` | OG-248: grabSceneNode 0x3107b4..0x310828 `mount->addChild(pooled scene)` (vt+0x6c, ISceneNode::addChild 0x273479) = `RetailActorGraph::addChild(mount, retain(child root))`, the OG-244 nested scene edge (SCENE_GRAPH.md): the pool scene leaves its current parent (the global root, or a previous mount) and the mount's edge grabs it. A scene root with no parent edge (not a pool scene) throws before any change |

K09 rows closed here: `startExplosionAnimation` (explode 0x31312a: addAnimator(+952), setClip(0),
setLoop(false), jumpTo(startTime), callback = VehicleExplosionAnimCallback(this) =
`retailVehicleExplosionAnimCallback` -> `postExplosion`) and `removeExplosionAnimation` (repair 0x30ba0a:
vt+0x80 removeAnimator(+952)).

## RetailVehicle additions

* `radio()`: the vehicle's own OG-165 `RetailVehicleRadio` (its `savedStation` is +196, Vehicle(int) 0x30a9dc stores 0; `defaultStation` +0x128, which Load stores). It replaces a separate +196 field: `RetailVehicleRadio::saveAndStopRadio` (shared with `cleanupSounds`) writes it and `onCameraEnter` reads it. Its `carSoundMode` / `sound119Playing` are the struct's `RadioPlayback` words, the vehicle's being `soundFeed().mode` and the skid byte.
* `takeCarSounds()` / `takeExplosionAnimator()`: hand ~Vehicle's +428 owner and +952 reference to the host
  methods that delete / drop them (~Vehicle's own releases then find them empty).

## Evidence

`port/build/og193/og193_oracle.py` runs `Vehicle::_cleanupSounds` 0x3090e9 (5 cases: driver == / != GetPlayer,
the +793 skid byte) and `collada::CSceneNode::resetTransform` 0x2aed95 (a tree with SNode-less root, CSceneNode
and ISceneNode classes; recursive and not) under unicorn into `tests/world_host_vehicle_scene_original.inc`.
OG-344: `port/build/reviews/OG-344/og344_oracle.py` runs the original CustomBillboardSceneNode C1 0x2f7b3c
(CRootSceneNode C2 and setVisible as endpoints) and then vt+0xf8 through the vptr it wrote at +0x64 (the
real vtable 0x4aa228: CSceneNode::resetTransform 0x2aed95, the real ISceneNode setters as logging
endpoints) over a tree with a container, a mesh and a nested CRootSceneNode, into
`tests/world_host_vehicle_scene_billboard_original.inc`; the native billboard, its container and the
nested scene's container match bit for bit under both the Car and Game factories.
`world_host_vehicle_scene_test` compares the natively reachable cleanup cases word for word (stopDriving)
and the reset TRS bit for bit, and checks every other method over its native owner (the explosion timeline
runs to its end and calls postExplosion; a vehicle destroyed mid-explosion leaves its animator on the
scene, and the timeline's end then calls nothing).

`RetailWorldSession` composes the part (`vehicleScene()`, built after `vehiclePhysics()` and outliving the
loader) over its bindings, factories, graph, anim_ingame globals, session host EventManager, Player
slot, the application video driver's textures and the CHudManager MiniMap. The K12 callees go to the session's
`RetailWorldSound`, the texture filter to `RetailWorldSessionOwners::vehicleTextureFiltering`.

# Vehicle PhysicAttributes and the GS3DStuff vehicle step (OG-196, HOST_INVENTORY.md K45)

`world_host_vehicle_attributes.h` / `.cpp`. `RetailWorldSession` composes `RetailWorldVehicleAttributes`
(`vehicleAttributes()`, built before the K09 part, which takes it as its `RetailVehicleAttributeControllers`)
and `RetailWorldEligibleVehicles` (`eligibleVehicles()`). `RetailWorldSessionOwners::vehicleAttributes`
is gone.

## A Vehicle's PhysicAttributes

`RetailVehicleHost::createPhysicAttributes(RetailVehicle &, int count, b2Body &)` (the Vehicle argument is
new: it is CreateBody's `this`) is `RetailWorldVehicleAttributes::createPhysicAttributes`; the K08 facades
forward it. It builds `RetailWorldVehiclePhysicAttributes` over the session's step-6
`RetailHeightTerrain` and `s_world`. Before the terrain exists it throws (native adaptation: `s_PoolID`
is the shared terrain context's pool; the original allocates it lazily in the constructor). The object
is two existing native owners and nothing else:

* `RetailJumpController` over the Vehicle's Box2DUserInfo owner (`RetailVehicle::ownerIdentity`): the
  original's jump state at +52..+116. Its live counter is the owner's `currentJumpState`.
* `RetailHeightController(terrain, world, count, &body, &jump)`: +0 index (the first free `s_PoolID`
  entry), +4 body, +8 / +12 the PhysicInfo slots, with the jump composition of GetHeight.

| RetailVehiclePhysicAttributes | Original | Native |
| --- | --- | --- |
| `materialType(slot)` | PhysicInfo +0x00 (ldrh; UpdatePhysic 0x30df28..) | `state(slot).triangle.buffer` |
| `hasHeightmap(slot)` | +0x04 node != NULL | `state(slot).hasHeightmap` |
| `normal(slot)` | +0x30..+0x38 | `state(slot).normal` |
| `height(p, slot, detailed)` | `GetHeight` 0x31ff49 | `RetailHeightController::height` (jump composed) |
| `heightFrom(source, p, target)` | `GetHeightFrom` 0x320041 | `RetailHeightController::heightFrom` |
| `isPositionOnJump(p)` | `IsPositionOnJump` 0x31a67d | `RetailJumpController::isPositionOnJump`: false when byte +0x70 is 0, else `((dx*dx+dy*dy)+dz*dz) < 90000` from the +0x64 centre (ported here) |
| `jumpFlags()` | ldrb +0x71 (UpdatePhysic 0x30f588, `recordOnJump`'s bit) | `RetailJumpState::opaqueJumpFlag` |
| `setIsOnGround(slot, v)` | `SetIsOnGround` 0x319889: +0x89 = +0x88, +0x88 = v | `RetailHeightController::setGroundState` |
| `index()` | `getIndex` (+0) | `groupIndex() - 1` |
| `infoFlag84(slot)` / `setInfoFlag84` | +0x54 ldrb / strb (`_processAIFlags` 0x3126f4 / 0x312bf2) | `state(slot).randomEdge.intersectionSeen` / `RetailHeightController::setIntersectionSeen` (new) |

`heightController(attributes)` (K09 `RetailVehicleAttributeControllers`, K21 `RetailWorldAiVehicleAttributes`)
answers the controller of attributes this host built and throws for any other.

`PhysicAttributes(int, b2Body*)` 0x31b29d runs `PhysicInfo()` -> `Reset(0)` 0x319cd5 on every slot, which stores onGround =
wasOnGround = 1. So `RetailHeightController` starts every slot with 1 / 1, and the first GetHeight of a wheel slot does not
rebuild its cliff bodies (`UpdateEdgesCollisions`).

## Jump surfaces

ContactFilter::ShouldCollide's jump branch calls `owner->+24->SetCurrentJumpShape(shape)` 0x31ccf1. The
session's filter handler first asks `RetailWorldVehicleAttributes::setCurrentJumpShape(owner, shape)`:
the live Vehicle PhysicAttributes are registered by their owner identity (unregistered by their
destructor), so a Vehicle's surface lands in its own `RetailJumpController` and `isPositionOnJump`,
`jumpFlags` and GetHeight read it. Any other owner goes to the borrowed
`RetailWorldSessionOwners::jumpShape` (no other actor owns a jump controller).

## GS3DStuff::update's vehicle vector

`RetailWorldEligibleVehicles` is the function-local `std::vector<Vehicle*>` of GS3DStuff::update (.bss
0x4b6a80): `clear()` (0x2e085c), `append(vehicle)` (the s_type == 3 push_back at 0x2e0b5c of the
GameObjectManager pass), and the `RetailWorldVehicles` of `RetailWorldUpdate::advance`:
`updateFrame` = vt+0x6c `Update(int)` (0x2e08f0), `updatePhysics` = `UpdatePhysic(float)` 0x30d6c9
(0x2e093c), `synchronizePhysics` = `stepPhysic()` 0x3116dd (0x2e0976). Entries are the GameObjectManager's
shared identities; a Vehicle no shared owner holds is rejected, and a destroyed entry throws at its next use
(the original pointer would dangle).

## Evidence

`port/build/reviews/OG-196/og196_oracle.py` (the OG-108 framework) runs the original
`IsPositionOnJump` (21 cases: disabled, centre, both sides of the 300cm radius in binary32, z, offset
centres, NaN, infinity, an overflowing square, enabled byte 0xa5; the routine writes nothing),
`SetIsOnGround` (12 calls over five slots) and `PhysicAttributes(count, body)` (4 cases: NULL `s_PoolID`,
taken entries, the last entry, one slot: +0 / +4 / +0xc, the zero jump state, every slot's ground bytes,
random-edge cursor, +0x54 and cached Z) into `tests/world_host_vehicle_attributes_original.inc`.
`world_host_vehicle_attributes_test` compares them with the native objects, checks every K45 method's
live read against an independent controller of the same terrain, the jump surface through the host
(a real Box2D polygon: flag, centre, GetHeight's jump selection and the Vehicle owner's counter), the
registry lifetime and the vehicle vector. `retail_vehicle_test`'s OG-142 scenario frames (original
Vehicle execution, hashed) now step through `RetailWorldEligibleVehicles`. `retail_world_session_assets`
builds the PhysicAttributes of the 21 retail Vehicles (19 metatypes) over the retail terrain, places each
with PhysicAttributes::Init on a MATERIAL_TYPE_ROAD triangle and compares GetHeight and the four wheel
GetHeightFrom reads bit for bit with an independent controller.

# Vehicle player / mission / event host part (OG-198, HOST_INVENTORY.md K10)

`world_host_vehicle_world.h` / `.cpp`: `RetailWorldVehicleWorld`, the K10 part of `RetailVehicleHost` (the
PlayerTest statistics, ScriptManager, EventManager, Explosion and AI-target callees of UpdatePhysic /
Update / explode / immobilize / `_processAIFlags` / `isDrivenByPlayer`). The K08 facade forwards each
override of the same name to it. `RetailWorldSession` composes it (`vehicleWorld()`, after
`vehicleScene()`) over the step-9 Player, its K13 `RetailAchievementState`, the session host's EventManager
and ScriptManager state, its Explosion statics and the application Randomizer; the K15
`RetailExplosionHost` and the K21 `RetailWorldAi` are the borrowed `explosionHost` / `ai` owners.

## K10 methods

| Method | Native implementation |
| --- | --- |
| `driftFinished` / `jumpFinished` | PlayerTest::driftFinished 0x301821 / jumpFinished 0x3017ed, ported: `m = word / 100` (`__aeabi_idiv`), `m > 0` -> AchievementManager::recordDrift 0x345a31 / recordJump 0x345871 on the K13 state, then the word = 0 |
| `addDistanceDriven` | 0x301855, ported: `+472 = f2iz(i2f(+472) + d)`; `> 99999` -> `+472 = 0` and recordKmDriven 0x345ab5 (`recordKilometerDriven`, incrementStat(17, 1)) |
| `addCurrentDriftDistance` / `addCurrentJumpDistance` | 0x300e2d / 0x300e4d, ported: `+476` / `+480 = f2iz(i2f(word) + d)` (each add truncates: 0.4 per frame never accumulates, as the original) |
| `killPlayer` | explode 0x31333e / Update 0x314a88: `GetPlayer() +0xe0 = 0` = `RetailCharacter::setHealth(0)` of the Player (nothing else) |
| `raiseVehicleEvent` | EvNPCVehicle {id 0x13, type +8, vehicle +12} (cleanupTargetDetection 0x310881) = `RetailAiEvent(19, type, vehicle)` on the session's EventManager |
| `taggedKilled` / `blockingCommandsSkipped` | ScriptManager::taggedKilled 0x33cfed (`+0x60 > 0` -> decrement) / areBlockingCommandsSkipped 0x33d03d (`+0x14 > 0`) on the session host's `RetailScriptVm`; before loadScript taggedKilled throws and the blocking test is the constructor's 0 |
| `drawExplosion` / `applyExplosionDamage` | `retailDrawExplosion` (the size argument is never read: 0x32f6dd keeps only r0) / `retailApplyExplosionDamage` (the vehicle is the source) over the session's `RetailExplosionGlobals` and the K15 host |
| `canSeeLevelObject` | the K21 owner's `RetailWorldAiSight` dependency (LevelObject::canSeeLevelObject 0x317381; it uses PhysicAttributes::IntersectSegmentWithHeightMap 0x31da29) |
| `objectSpeed` | vt+0x58: `RetailVehicle::getSpeedKmh` for a Vehicle (Vehicle::GetSpeed 0x307ba5, the only override in the LevelObject vtables, the PlayerTest secondary one included), 0.0f otherwise (LevelObject::GetSpeed 0x2f1431) |
| `randomizerRand` | the application `RetailIrrlichtRandomizer::rand` (0x1e07ed) |
| `playerUnknown312` / `playerUnknown372` | the K21 `RetailWorldAiWorld` rows of the same PlayerTest words (+312 through the K04 vehicleObject and the seat view; +372 `RetailPlayer::carState`) |

`RetailPlayerObject` gains `statDistanceDriven` / `statDriftDistance` / `statJumpDistance` (+472 / +476 /
+480). PlayerTest(b2World*) 0x303834..0x303844 stores 0 in them and no other original function reads or
writes them (a scan of every `movs rN, #0xec / #0xee / #0xf0; lsls rN, rN, #1` offset in the text).

A tagged death decrements ScriptManager +0x60 once: `tagForKill(false)` and `ScriptManager::taggedKilled` 0x33cfed from
`Vehicle::Update` 0x314734 or `NPC::die`. (`RetailScriptExecution::pollTaggedKills` does the same for the hook-based script
host that only tests use; the session's host never fills its list.)

## Evidence

`port/build/reviews/OG-198/og198_oracle.py` runs the original bodies under unicorn into
`tests/world_host_vehicle_world_original.inc` (123 rows): the five statistics bodies over 9 / 14 cases each
(idiv rounding, the 99999 threshold, saturating f2iz, the 2^24 float rounding), the explode killPlayer
store, cleanupTargetDetection's EvNPCVehicle, taggedKilled / areBlockingCommandsSkipped, drawExplosion (two
sizes, one row set), applyExplosionDamage's b2World::Query bounds, both GetSpeed bodies and six Randomizer
draws. `world_host_vehicle_world_test` replays them through the production part over a real Player, K13
state, EventManager, ScriptManager state (five TagForKill commands for +0x60) and K21 owner;
`world_host_vehicle_world_assets` replays the statistics over the retail AchievementManager catalogue and
the ScriptManager rows over the retail Script table. Not replayable natively: the oracle's negative +0x60
row (no command lowers the count below 0) and the non-zero `GetSpeed` rows (+976 is the Vehicle's Update
state; the rows are checked against `getSpeedKmh`'s expression).

# The driven car in the original (OG-425)

The addresses are in `libsanangeles.so`; the ARM was read with `llvm-objdump --mcpu=arm1136jf-s`. The session runs these
functions; the chapters above name the owners.

- Input. `CDrivingControlHandler::onEvent` (0x32db4a..0x32db50) passes the throttle and steering events to:
  - `Vehicle::accelerate` 0x307d30: str +0x164, +344 |= 1, &= ~2.
  - `Vehicle::brake` 0x307d48: str +0x168, +344 |= 2, &= ~1.
  - `Vehicle::turn` 0x307d60: strb +0x150 (the positive flag), str +0x154 (the amount), +344 |= 4.
  - `Vehicle::step` 0x30c035 clears the flags after each frame.
- Bodies. `Vehicle::CreateBody` 0x30fac9 makes three dynamic bodies, none with damping:
  - the chassis;
  - a front (steered) body on a revolute joint with no limit and no motor;
  - a rear body on a prismatic joint whose translation is locked at 0.
  - Each wheel body weighs mass / 3.
- `Vehicle::Update` 0x313b01 runs once per frame:
  - It stores +976 = |v| from `sqrt` (0x313f9e).
  - Accelerating forward, the drive force is forwardForce × lerp(accelerationFactors[gear − 1],
    accelerationFactors[gear], the fraction of the current gear's speed band) × amount
    (`gear_profiles::profiles`, Vehicle.cpp 0x30b59d).
  - Accelerating in reverse uses reverseForce × amount.
  - Braking a forward-moving car uses −reverseForce × amount; other braking uses −brakeForce × amount.
  - When a forward car comes to rest it is stopped and latched (+344 |= 0x60). The brake stays off for 200 ms
    of `realTime` before S reverses.
- `Vehicle::UpdatePhysic` 0x30d6c9 runs at each fixed 1/60 s step (`GS3DStuff::update`'s loop, 0x2e09a6):
  - It applies front × 2 × driveForce to the rear body while any wheel touches the ground.
  - The force is cut while speed >= maximum, which is maxSpeed for a healthy car. In the player branch this
    cuts a brake force too, so a car held at top speed does not slow under the brake until coasting drag
    (coastDrag) takes it below maxSpeed. The AI branch keeps negative forces.
  - It applies the lateral friction impulses.
  - Steering (0x30dff2..0x30e10a):
    - turn = steeringLimit° × a′ × sign × (1 − speed / maxSpeed × steerSpeedFactor) × steerScale.
    - a′ = a^1.618034 (`powf` 0x30f246). The power is skipped when a is 0 or 1 (`fcmpeq` 0x30f236).
    - sign = +1.0 (0x30e3a4) for the positive flag, −1.0 (0x30f468) otherwise.
    - It then calls `b2Body::SetXForm(pivot, atan2(R.col1.y, R.col1.x) − turn)` on the front body. So the
      wheels turn at rest (the factor is 1 at speed 0). The chassis turns only through the joint and the
      wheels' impulses, so a car at rest does not turn.
- `Vehicle::collision` 0x313385 is reached through `ContactListener::Add`:
  - impactKmh = |projected contact velocity| × 3.6.
  - Above 10 km/h it applies damage = (int)(damageFactor × impactKmh / 100 × 90).
  - It updates the front or rear damage morph and calls `recordDamage`. The impact sound draws `lrand48`.
- Static bodies. `GS3DStuff::CreateStaticBodies` 0x2ddf79 builds one CollisionBodyDef per AddXRef'd scene
  instance: its four-vertex Plane and Jump mesh nodes. The transform node is FindAMesh's first mesh node
  without Plane or Jump in its UID. `GS3DStuff::updateVisibility` 0x2dd7e1 creates and destroys a
  definition's bodies as it becomes visible or hidden. District Plane nodes outside AddXRef'd scenes get no
  bodies in the original either.

## How a car behaves

- At rest the wheels steer to the full angle (Lincoln: 45° × 1.25 = 56.25°) and the car stays put.
- An analog amount follows the 1.618 power curve. The angle falls with speed to (1 − 0.5) of full at top speed.
- Forwards, the path bends towards the control. In reverse, the path (rear first) still bends towards the
  control and the nose swings the other way, as front wheels push it. The wheels always lean to the control's
  side.  A right control turns the steered
  body clockwise.
- The Lincoln reaches 130 km/h in gear 5. It brakes at reverseForce. S reverses only after the 200 ms stop
  latch.

A ram against a wall at full speed costs `(int)(damageFactor × impactKmh / 100 × 90)` of health:

- The Lincoln at 130.07 km/h loses 35 of 500 health (damageFactor 0.3): 15 rams.
- aPickup_00 at 135.12 km/h loses 24 of 500 (damageFactor 0.2): 21 rams.

# Cars that nobody drives (OG-435, OG-434)

Checked in the ARM build with `llvm-objdump --mcpu=arm1136jf-s` (`build/reviews/OG-435/scripts/arm_dump.sh`, dumps
in `logs/arm/`):
- Every enabled or spawned Vehicle owns its bodies in `PhysicAttributes::s_world`, visible or not:
  - `Vehicle::Load` calls CreateBody 0x30fac9 for a record with +4 & 1.
  - `Vehicle::init` 0x30fedd calls CreateBody when +632 is NULL (0x30fee8 → 0x30ff2a). `enable` 0x30bb65 and
    `OnSpawn` 0x30bbbd both run init.
  - `clean` 0x310dcd (removeAI, DestroyWheels, the user data, DestroyBody, the PhysicAttributes,
    EvVehicleDeactivated) is called from `disable` 0x310fa9 and `OnDespawn` 0x310e75.
- CreateBody's hull filter: categoryBits 8 (0x30fc06), maskBits 0xffff (0x30fc10), groupIndex = the
  PhysicAttributes index + 1 (0x30fc14..0x30fc1a). The front and rear circle caps share it. The sensor box keeps
  the default filter. The wheel bodies carry the empty filter (0/0/0), which ShouldCollide 0x31dc7d rejects.
- `InitWorld` 0x31a951: ±2000 m, no gravity, ContactListener and ContactFilter. ShouldCollide lets two hulls
  collide (mask & category both ways, different groups) when their skins' Z boxes overlap.
- `SpawnPoint::spawn` 0x3067d5: OnSpawn, SetRotation / SetPosition, PhysicAttributes::Init. A traffic group (3)
  gets setSpeed and `AIManager::addAI` (VehicleController; CopVehicleController for metatype 38). A parked
  group (11) gets no AI (cmp #0xb at 0x3069a6).
- `ContactListener::Add` 0x320351 calls `Vehicle::collision` on both cars (0x3204ee, 0x3207e4) with the contact's
  projected relative velocity and the other's category. When one is the player's car and the other has metatype
  38 (cmp #0x26 at 0x32097a / 0x320988) it raises EvPlayer {22, 4} (0x3209c2). The sensor branch's horn
  (0x3206f8 / 0x320752) needs flags344 & 0x800 (an AI-driven car).
- `Vehicle::collision` 0x313385: +511 = 0 first (0x3133b0). Above 10 km/h the damage is
  `(int)(damageFactor × kmh / 100 × 90)` (0x313506). The player's car, a 0x1000 car or a scripted kind-6 car
  records it (recordDamage); any other car takes +511 |= 1 (0x31352a..0x313532). Then any car above 10 km/h
  draws lrand48 for its impact sound (0x313544, 0x313578); only the player's car or a type-8 car plays it.
  OG-175: on that sound path a type-5 / type-8 contact also sets +511 |= 2 (0x31381c..0x313820). The bit is read
  and cleared only by MissionConditionDriveWell::evaluate (0x336e42 / 0x3370b6) and Script opcode 86 DriveBad
  (0x33c31c / 0x33c324), through RetailWorldDriveWellVehicles (SIDE_MISSIONS.md "OG-175").

- `Vehicle::Update` 0x313b01's death water (a MATERIAL_TYPE_DEATH_WATER slot with all four wheels in
  contact) sets health 0, +901 explosionFinished and +421 (with killPlayer, stopDriving, Stop,
  EvVehicleDestroyed, recordDestroyedVehicle). Every later frame takes the finished branch (fade only for an
  unnamed car; glass / light timelines reset; fire sound 119 stopped): the car never reaches the 5000 ms dead
  timer and never explodes.

# Vehicle AI (OG-441)

- `Vehicle::Update` 0x313b01 calls checkDestination and `_processAIFlags` for a car with +344 0x800. The AI turns
  towards CheckDestination's adjusted point and calls `accelerate` / `brake` on its own Vehicle; `UpdatePhysic`
  0x30d6c9 limits the AI drive to +776 and, with +344 0x10000000 (a race), scales it by
  `1 - 0.7 * turn amount` and adds `maximum * clamp(dot(player car - car, front) / 4500, -1, 1) * 0.67`.
- One AIManager singleton: `addAI(Vehicle*, state)` 0x340305 makes a CopVehicleController (kind +240 = 3), a
  VehicleController over civ_vehicle (kind 0, state 0 -> 1) or over scripted_vehicle (kind 6). The controller
  answers the car's `EvNPCVehicle` raises (event 19): civ / scripted {1, 1} -> 1 runs `getNextPoint`
  (`setCurrentWaypoint(waypoint)`, then the path's waypoint, waypoint++; past the path GetNextRandomPos(0, 1)).
  `AIManager::onEvent` 20 / 21 (EvVehicleDestroyed / Deactivated) removes the car's controller; `Vehicle::clean`
  0x310dcd runs `removeAI` first.
- `Race::addOpponent` 0x3387f9 (script 33 AddRacer, 103): +776 = km/h * 1000 / 3600, `setPathToFollow`,
  `removeAI`, `addAI(vehicle, RaceDriving = 1)` (movs r2, #1 at 0x338842), `setSpeed`, `showHighlight(0)`, the
  minimap, +344 |= 0x10000000. `Race::evaluate` 0x338891: an opponent whose path size equals its current waypoint
  has finished and takes a rank.
- `VehicleChasePlayer` 0x33afda (script 26, opcode 37): `removeAI`, `addAI(car, 8)`, the target (the player's car
  when PlayerTest +240 & 0x400 and getVehicle, else the player), +344 |= 0x400800, then
  `|= !(lrand48() & 1) ? 0x200000 : 0x100000`, and with a target +776 = +188 and 0x1000. The pursuit drives to the
  target (0x200000: target + front * 300; 0x100000: target +-200 cm by `Randomizer::rand() & 1`, drawn each frame)
  and below 1500 cm from a target slower than 30 km/h raises 24: scripted_vehicle {8, 24} -> 4 (freeze), whose stop
  raises 23 -> 11 (the driver gets out and the controller goes).
- `ContactListener::Add`'s sensor branch (0x3206f8 / 0x320752): an AI car (+344 0x800, not dead, +792 clear) whose
  sensor touches the player or the player's car calls `Vehicle::playHorn` 0x312fb9: column = lrand48() % 7, +972
  resolved from -1 by a second lrand48 (% 2), sound row {226, 239, 230, 232, 229, 244, 243} (+972 0) or
  {226, 239, 230, 232, 236, 227, 234}, +792 = 1 (only Vehicle init clears it).
- `SpawnPoint::spawn` 0x3067d5 (traffic, group 3): `setSpeed`, then `addAI(vehicle, 0)` (movs r2, #0 at 0x3069ba).

# The scene root of a car (OG-464)

- `ContactFilter::ShouldCollide` 0x31dc7d: for a node-backed body (a Vehicle's hull: Box2DUserInfo +4 is the
  CustomSkinnedMeshSceneNode CreateBody captured) the vertical interval is that node's `getTransformedBoundingBox`
  (vt+0x34). The pair collides only when the intervals overlap. A PhysicAttributes cliff strip
  (`UpdateEdgesCollisions` 0x31e99d / `AddCollisionShapes` 0x31e285: category 0, the car's group) carries its cliff
  triangle's z range; a CollisionBodyDef plane its placement box's.
- `CustomSkinnedMeshSceneNode::getTransformedBoundingBox` 0x307fc5: the local box (vt+0x30) copied to +0xd4,
  transformed by the cached absolute matrix +0x24. It updates nothing.
- The absolute is kept by Application::_Draw's `CCustomSceneManager::update` 0x2d7179: the scene root's OnAnimate
  (vt+0x14 at 0x2d71b0). The car's root is a collada `CRootSceneNode` (OnAnimate 0x29c541; +0x1d8 is 1 from the
  ctor, so `ISceneNode::OnAnimate` 0x273335 runs): for a visible node (+0x12c) without option 1, the animators,
  `updateAbsolutePosition` (vt+0xd0), then each child's OnAnimate (the skin: `CSkinnedMeshSceneNode::OnAnimate`
  0x2b25cd, the base, then the mesh's onAnimate), then +0x128 &= ~0x40. Once per frame, after GS3DStuff::update.
- The root is visible: `LevelObject::enable` 0x316f55 (+4 |= 3 at 0x316f78, vt+0x50 setVisible(1) at 0x316f96),
  `Vehicle::OnSpawn` 0x30bbbd (0x30bc04). LevelObject::Load's step 5 shows it when +4 & 3 == 3.

# One AIManager (OG-463)

- One AIManager singleton (getInstance 0x2dbae9, AIManager() 0x340129 attaches 17, 18, 20, 21): its list +4 holds the
  NPC controllers (addAI(NPC*) 0x340455), +12 the vehicle controllers (addAI(Vehicle*) 0x340305). There is no
  AIManager::update; every controller is an IEventReceiver of Application +0x38's one EventManager.
- WantedLevelManager() (world load) attaches 22, 16 and 19 (OG-278), before any controller, so one
  EventManager::raise 0x35494d reaches it first and then the controllers in attach order. Its onEvent 0x343141 runs for
  every EvNPCVehicle too (the cop counter for types 18 / 19, then the level tail, a no-op when the level is unchanged)
  and for EvNPC (subject +428 == 3 only).
- PlayerTest::startDriving 0x303ab9: SoundManager::stop(ambient), vt+0x10 setVehicle(+312) (so getVehicle answers the
  car), then EventManager::raise(EvPlayer {0x16, 9}) (0x303b04..0x303b0e), Vehicle::startDriving, hideMesh.
- PlayerTest::stopDriving 0x304701: Vehicle::stopDriving (0x3047ba), CControlManager::lock, showMesh, +240 &= ~0x400
  (0xfffffbff at 0x304884, 0x3047ee), +372 = state, then EvPlayer {0x16, 10} (0x304820..0x304828) while getVehicle
  (0x301231: +192 outside cinematics) still names the car; ScriptManager::playerDrives(NULL).
- The receivers of 9 / 10: VehicleController::onEvent 0x342585 case 22 (state 8: the pursuit's +140 player <-> getVehicle),
  GuardController::onEvent (canSeeLevelObject(getVehicle), setTarget(9 ? getVehicle : player), then +356 |= 0x80 or
  |= 0x180 and switchState(3, 19)), CivPassive / CivAgressive / Cop controllers (not on this path), the WantedLevelManager
  (escape timer = 0).

Disassembly: `build/reviews/OG-463/arm/` (startDriving.s, stopDriving.s, getVehicle.s; the Character raises in
char_player_range.s are EvNPC, not EvPlayer).

# Civilian traffic (OG-469)

Checked with `llvm-objdump --mcpu=arm1136jf-s` (`build/reviews/OG-469/scripts/arm_dump.sh`, dumps in `arm/`):
- (OG-470 corrects this order: the SpawnPoint objects are in list 0, see "OG-470" below.)
- `GS3DStuff::update` 0x2e078d, in order: SceneNodeManager::update, `SpawnPoint::UpdateSpawnCenters` 0x2e07fe, the
  GameObjectManager list-1 loop 0x2e0816..0x2e0824 (vt+0x6c: `Vehicle::Update` 0x313b01 and `NPC::Update` 0x2ffe0d,
  read from `_ZTV7Vehicle` / `_ZTV3NPC`, in list order: GameObjectManager::Add appends), `checkForDespawn` over list 0
  (0x2e0880), `PlayerTest::Update` 0x2e08a4, the fixed physics loop (`UpdatePhysic` 0x2e093c, `b2World::Step`
  0x2e095a, `stepPhysic` 0x2e0976), `Vehicle::step` 0x2e09fc, `checkPickableProximity`, `ScriptManager::update`
  0x2e0a46, `CameraManager::update` 0x2e0a5a, `TrailMgr::Update`, then `updateVisibility` 0x2e0a8e.
- `updateVisibility` 0x2dd7e1 calls `SpawnPoint::Update(dt)` 0x2dda34 for every spawn point of the visible octree
  nodes (SPAWN_POINT.md, VISIBILITY.md). `SpawnPoint::Update` 0x307781: a running timer counts down; otherwise
  `canSpawn` 0x307451 (density: at most 6 spawned objects of types 3 / 11 / 5 / 16, the per-type cap, the inner /
  outer spawn-centre distances, |dz| < 300, no close neighbour within 1000 cm for cars, the road direction test)
  then `spawn` 0x3067d5 and `resetSpawnTime` with the respawn range, or `resetSpawnTime` with the retry range.
- `spawn` 0x3067d5: `Randomizer::rand` 0x3067f6 picks the metatype (cop substitution with `r & 1` under the wanted
  limit), `getSpawnObject`, `AddGameObjectOfType`, `setSpawnType`, `OnSpawn` (Vehicle::init -> CreateBody),
  SetRotation / SetPosition, `PhysicAttributes::Init` 0x3068d2, `GetHeight` and SetPosition, then for a vehicle
  (s_type 3, 0x3068fc) the +672 node pose (0x30696c..0x306996); a parked group (cmp #0xb at 0x3069a6) stops there;
  a traffic group gets `Vehicle::setSpeed` 0x3069ac and `AIManager::addAI(vehicle, 0)` 0x3069ba (movs r2, #0). An
  NPC (s_type 5) gets `addAI(npc, 0)` 0x306966.
- `addAI(Vehicle*, 0)` 0x340305: kind (+240) 3 -> CopVehicleController (0x340398), 6 -> scripted_vehicle, 0 ->
  VehicleController over civ_vehicle with state 0 -> 1 (0x34032c), whose switchState(1) runs `getNextPoint`:
  `PhysicAttributes::GetNextRandomPos(0, 1)` 0x31cf75, one lrand48 (a second on its fallback).
- Each frame `Vehicle::Update` runs `checkDestination` and `_processAIFlags` 0x312081: within 500 cm of the
  destination it raises EvNPCVehicle {19, 1}; civ_vehicle's {1, 1} -> 1 runs `getNextPoint` again (one lrand48).
- Despawn: `checkForDespawn` 0x2dd0c1 (the outer spawn centre: 32397042 cm^2 for cars, 9000000 otherwise; the player's
  +312 / +316 / +368 car is kept) -> GameObjectManager::despawn -> `OnDespawn` 0x310e75 -> `clean` 0x310dcd, whose
  first statement is `AIManager::removeAI` 0x340671.

lrand48 / Randomizer draws of one frame, in the original's order (per stream: lrand48 and the Randomizer are separate):
1. U: the list-1 loop, objects in list order: an AI car's arrival (GetNextRandomPos lrand48), a pursuing car's
   Randomizer side (0x100000), the NPCs' own draws (fights, pedestrians' controllers).
2. PlayerTest::Update.
3. P: the physics loop: ContactListener::Add -> `Vehicle::collision`'s impact sound (lrand48 % 3 above 10 km/h),
   `Vehicle::playHorn` (lrand48 % 7, and % 2 the first time).
4. ScriptManager::update (e.g. VehicleChasePlayer's lrand48), CameraManager::update (the shake).
5. V: SpawnPoint::Update: `spawn`'s Randomizer, then the traffic car's addAI lrand48; `resetSpawnTime`'s Randomizer.

# The despawn walk, the spawn centres and GSBlockingTutorial (OG-470)

Checked with `llvm-objdump --mcpu=arm1136jf-s` (`build/reviews/OG-470/scripts/arm_dump.sh`, dumps in `arm/`):
- `GS3DStuff::update` 0x2e078d, in order: SceneNodeManager::update; CameraManager::getCamera and
  `SpawnPoint::UpdateSpawnCenters` 0x2e07fe (the camera of the last frame's CameraManager::update); the GameObjectManager
  list-1 loop 0x2e080c..0x2e0824 (vt+0x6c); s_vehicles / s_pickables cleared; the list-0 walk 0x2e0872..0x2e089a
  (continued at 0x2e0b18..0x2e0b56): for each object `checkForDespawn` 0x2dd0c1 first, then, kept and with a visible
  node, a non-vehicle's Update (vt+0x6c) at once and a vehicle (s_type 3) appended to s_vehicles (0x2e0b5c);
  `PlayerTest::Update` 0x2e08a4; the s_vehicles loop 0x2e08ec..0x2e090e (`Vehicle::Update`); the physics loop
  (`UpdatePhysic` 0x2e093c, Step, stepPhysic), `Vehicle::step`, the proximity checks, `ScriptManager::update` 0x2e0a46,
  `CameraManager::update` 0x2e0a5a, WantedLevelManager, TrailMgr, `updateVisibility` (`SpawnPoint::Update` 0x2dda34).
- Correction of OG-469's order above: the SpawnPoint objects are not in list 1. `getSpawnObject` adds them with
  `GameObjectManager::Add(obj, obj+0x28)` 0x3067b0; Add 0x31502c maps selector 0 to the list at +0x41c, 1 to +0x434,
  anything else to +0x428 (GetFirst 0x314ff4 the same). A Vehicle is in list 0: only the list-0 walk fills s_vehicles,
  which the physics loop steps. So `checkForDespawn` precedes every `Vehicle::Update` and `PlayerTest::Update` of the
  frame, and an object despawned this frame takes no Update or physics step in it.
- `canSpawn` reads the centres through `GetInnerSpawnCenter` 0x306525 (GOT 0x38d8 / 0x0bf0 / 0x2170) and
  `GetOutterSpawnCenter` 0x3064e1 (0x2b94 / 0x11c8 / 0x44e0); `checkForDespawn` reads 0x44e0 and 0x2b94 directly;
  only `UpdateSpawnCenters` writes them. Both use the frame-start centres, from the frame-start camera and the
  player's (or seated car's) z and speed.
- GSBlockingTutorial: `StateMachine::update` 0x2d6368 updates only the top state (vt+0x18);
  `GSBlockingTutorial::update` 0x2e0c89 only checks MenuManager::getDepth and pops itself; `Application::_Update`
  0x2d4a01 runs the updatables, the StateMachine (+0x40), then MenuManager::update. While the caption is up no
  GS3DStuff::update runs: no Vehicle::Update, no physics, no despawn, no spawn.

# The dismissal of a blocking tutorial and the released car's check (OG-473)

Checked with `llvm-objdump --mcpu=arm1136jf-s` (`build/reviews/OG-473/scripts/arm_dump.sh`, dumps in `arm/`):
- `Application::_Update` 0x2d4a01: the updatables, `StateMachine::update` 0x2d6368 (the top state's vt+0x18 only), then
  `MenuManager::update` 0x2e4e7d. The frame's touches reach the menus only there: `RenderFX::UpdateCursor` 0x3ef511
  (called at 0x2e4f6e) dispatches them (`RenderFX::SendEvent` 0x3ef139 at 0x3ef96e / 0x3ef9f0 / 0x3efa5c / ...) ->
  `Widgets::BlockingTutorial::OnEvent` 0x2eebc5 -> `Menus::BlockingTutorial::Notify` 0x2ea3b9 -> `MenuManager::pop`
  (0x2ea3fc). So the press frame D only pops the caption's menu, after that frame's StateMachine::update.
- Frame D + 1: `GSBlockingTutorial::update` 0x2e0c89 sees `+4 >= MenuManager::getDepth()` and calls `popState`; the dtor
  0x2e0cd1 runs showTexts, CHudManager::unlock and `ScriptManager::resume` 0x33cffd; popState runs `GS3DStuff::resume`
  0x2dc361. D + 1 still has no GS3DStuff::update (one top-state update per _Update).
- Frame D + 2 is the first GS3DStuff::update again, and its ScriptManager::update is the first to run the paused script.
- `GS3DStuff::checkForDespawn` 0x2dd0c1's branches the port did not model (`arm/checkfordespawn.txt`,
  `world_host_gs3d.cpp` `retailGs3dCheckForDespawn` ports all of them for the released car):
  - the 15000 cm keep of a live s_type-5 object with +428 == 3 and +356 & 0x200: +428 3 is the Cop NPC (AI.md, addAI by
    +428), and +356 0x200 is written only by `NPC::_detect` 0x2ff4ea (`arm/npc_detect_0x200.txt`), which NPC::Update runs
    only with +356 0x80 (CopController 0x341198 / 0x341440 and GuardController write 0x80 / 0x180);
  - the 15000 cm keep of a live s_type-3 object with +240 == 3 and +344 & 0x1000: written by `CopVehicleController`
    (switchState 0x34179a, onEvent 0x341baa) and by the script's VehicleChasePlayer (0x33b07e, a level car, not a
    SpawnPoint object);
  - s_type 12 always despawns: s_type 12 is the Rocket (world_host_contacts.h);
  - the player-car keep (+368 / +312 / +316).

# Cinematic frames and the order of list 0 (OG-477)

Checked with `llvm-objdump --mcpu=arm1136jf-s` (`build/reviews/OG-477/scripts/arm_dump.sh`, dumps in `arm/`):
- `GS3DStuff::update` 0x2e078d: SceneNodeManager::update; CameraManager::getCamera and `SpawnPoint::UpdateSpawnCenters`
  (0x2e07fe); the list-1 loop (vt+0x6c); s_vehicles / s_pickables cleared; the list-0 walk: `checkForDespawn` (0x2e0880),
  then, when the object's +0x10 node is set and its vt+0x48 answers true (0x2e0b1a..0x2e0b2a), an s_type-3 object goes
  to s_vehicles (0x2e0b5c) and any other object takes its Update vt+0x6c at once (0x2e0b44); `PlayerTest::Update`
  (0x2e08a4); the s_vehicles Update loop and the physics loop; ScriptManager::update (0x2e0a46); CameraManager::update
  (0x2e0a5a); WantedLevelManager; TrailMgr; `updateVisibility` (0x2e0a8e, whose 0x2dd7e1 part calls SpawnPoint::Update
  0x2dda34).
- No cinematic test on that path: GS3DStuff::update, updateVisibility, `SpawnPoint::canSpawn` 0x307451,
  `SpawnPoint::Update` 0x307781 and `checkForDespawn` 0x2dd0c1 call no isInCinematic. A script cinematic pushes no state:
  the pushState instantiations are GSInGameMenu, GSWeaponShopMenu, GSCarRepairMenu, GSCarRentalMenu, GSBustedMenu,
  GSBlockingTutorial (0x3391f1), GSFailure (0x33e775), GSFade (0x346cc1) and GSSideMissionMenu. UpdateSpawnCenters
  0x307101 reads CameraManager::getCamera 0x331dd5 (CameraManager +8, the camera node the scene camera drives), the node
  updateVisibility uses: in a cinematic the spawn centres follow the scene camera.
- `checkForDespawn` 0x2dd0c1: an s_type-3 object that isDead (vt+0x54, 0x2dd1b4) goes straight to the distance test
  (0x2dd1bc): a dead car takes neither the +240 3 / +344 0x1000 keep nor the player-car keep (0x2dd29c..0x2dd2c4).
- The fight NPCs are in list 0: their NPC::Update runs in the walk, before PlayerTest::Update (the player's melee input
  and reaction) and before the vehicles and the scripts. (List 0 is in Add order, not "level objects
  first": GameObjectList::Add 0x314b0c appends at the tail (+8); SpawnPoint::getSpawnObject adds the object at its spawn
  (GameObjectManager::Add 0x3067b0) and LevelObject::enable at a script Enable (0x316faa, selector 0), e.g. Script 27's
  39 / 41 Enable(LC_00 / Juan_00) mid-mission (COMBAT.md "OG-438"). A pedestrian spawned before such an Enable precedes
  the enabled NPC, one spawned after it follows, and the pedestrians themselves go in spawn order.)

# The world in cinematic frames and the dead car (OG-480)

Checked with `llvm-objdump --mcpu=arm1136jf-s` (dumps in `build/reviews/OG-480/arm/`). isInCinematic 0x33d04d has 61
call sites; none is on GS3DStuff::update's own path.
- `GS3DStuff::update` 0x2e078d has no cinematic test (see "OG-477"): in a payphone or mission cinematic it runs the list-0
  walk, `PlayerTest::Update` (0x2e08a4), every Vehicle::Update and the physics loop, then ScriptManager::update.
- `NPC::Update` 0x2ffe0d has two cinematic branches. At 0x2ffe84, in a cinematic with no controller (+0x1c 0), when
  +0x1ac != 3 and +0x164 has 0x40, it clears 0x40 and raises EvNPC 0xd. At 0x2ffea4, in a cinematic and
  !(+0x164 & 0x2800), it copies +0x5c..+0x64 to +0x68..+0x70 and skips CheckDestination. The rest of the update (the AI,
  the melee) runs.
- `PlayerTest::Update` 0x304ec9: at 0x304f46, unless +0xf0 has 0x1000, it copies +0x60.. to +0x6c.. and skips
  CheckDestination; it still calls CControlManager::update 0x304fc2, which returns at once in a cinematic (isInCinematic
  at 0x32d73e, before the combat exit, the combo window and the buffered press); 0x305228 calls _SetTarget(NULL, !inCinematic); 0x3052d6 clears +0x170.
- Vehicle::Update has no isInCinematic test (only Vehicle::onCameraEnter has one): every car drives on, the player's
  car without input.
- `ScriptManager::update` 0x33f511 executes every running Script each frame (loop 0x33f6b8..0x33f6dc); its isInCinematic
  at 0x33f65e only concerns a +0x68 timer.
- List 0 is in Add order: `GameObjectList::Add` 0x314b0c appends at the tail; `SpawnPoint::getSpawnObject` adds at the
  spawn (GameObjectManager::Add 0x3067b0) and `LevelObject::enable` 0x316faa at a script Enable.
- `Vehicle::isDead` 0x307b71 (vt+0x54) is health (+0x398) <= 0; `checkForDespawn` 0x2dd0c1 tests it (0x2dd1b4).

# The frame order in cinematic, title and FadeOut frames (OG-482)

- GS3DStuff::update 0x2e078d runs, every frame and with no cinematic, title or fade gate: the list-0 walk (fight NPCs,
  SpawnPoint objects), PlayerTest::Update 0x2e08a4, every Vehicle::Update and the physics loop 0x2e08f0..0x2e0a12, then
  ScriptManager::update 0x2e0a46 (Mission::update, the scripts, the cinematic's end), then SpawnPoint::Update 0x2e0a8e.
  So a scene's last frame is still a cinematic frame for the object pass: ScriptManager::update ends the cinematic only
  after it, and the handed-off program takes its first step after it (OG-297).
- The mission title is Mission states 1 / 2 (Mission::update 0x3365f1, inside ScriptManager::update). Mission::start
  0x3363d1 pushes no state and calls no CControlManager::lock: it calls CameraManager::setTouchScreenInputs(false),
  CHudManager::hide 0x323d69 when the HUD is visible (each HudElement's vt+0x20 hide clears flags & 3 and raises no
  release event; AnalogStick::update and the buttons take touches only with flags & 1) and playPriorityAudio(14). The
  script FadeOut (42) locks CControlManager (0x33ae90) while it runs and unlocks at its end unless in a cinematic.
  CControlManager::update 0x32d72d returns at once only in a cinematic (0x32d73e).
- NPC::Update 0x2ffe84: in a cinematic, an NPC with no controller (+0x1c == 0) goes to 0x300478: when +0x1ac (428) != 3
  and +0x164 (flags356) & 0x40, it clears 0x40 and raises EvNPC 0xd through Application+0x38's EventManager (0x35494c),
  which ends its attack. 0x2ffea4: in a cinematic with !(flags356 & 0x2800) the adjusted destination is the destination
  (CheckDestination skipped); PlayerTest 0x304f46 skips CheckDestination in a cinematic the same way. NPC::_detect sets
  flags356 0x800000 in a cinematic.
- LevelObject::enable 0x316f55 returns at once for an enabled object (isEnabled 0x31683d: +4 & 1); otherwise it takes
  the object out of its list and appends it to list 0 (GameObjectManager::Add 0x31502c). The payphone attacker Loco_00
  (shared_gameplay.gmap, type 5) has +4 0x244, bit 0 clear: it is disabled at load, so its list-0 Add is script 17's
  Enable cue in the payphone cinematic.

# OG-475: the lifetime of a DriveWell condition and the character bodies

- A `MissionConditionDriveWell` holds a raw `Vehicle*` (ctor 0x337151, `str r1, [r0, #4]` at 0x337156). The original
  deletes a Vehicle only in `GameObjectList::Clear` 0x314bb8 (vt+0x10), reached from `GameObjectManager::Clear`
  0x314fa0 and `~GameObjectList`; `GameObjectManager::RemoveAndDestroy` 0x315f05 is never reached for a Vehicle (OG-472
  review). `GS3DStuff::unload` runs `ScriptManager::unload` 0x2de94c (the Mission and its conditions deleted) before
  Clear 0x2de958; `GS3DStuff::tearDown` clears at 0x2df432 with no update after. OG-475 review: the pooled spawn
  Vehicles are also deleted by `SpawnPoint::ClearAllSpawnInstances` 0x307029 (vt+0x10 of each `s_spawnPool` slot,
  0x30703c..0x307040), called at 0x2dea24 (unload) and 0x2df4d4 (tearDown), both after Clear; the port's
  `clearAllSpawnInstances` runs `RetailGameObjectManager::destroy`, so the observer below hears those too. No condition
  reads a deleted car. `Vehicle::~Vehicle` (D0 0x311251, D2 0x311499) calls no `Vehicle::repair` 0x30b9a5.
- `GameObjectManager::despawn` 0x316579 keeps the object: a named car takes vt+0x78 `Vehicle::disable` 0x310fa9 (repair
  0x311018, `LevelObject::disable` 0x316e80 to list 2), an unnamed category 3 / 5 object vt+0x1c `OnDespawn` 0x310e75
  (repair 0x310ea4, `SpawnPoint::releaseSpawnObject` 0x306568, `GameObjectManager::Remove` 0x314f15).
- The retail opcode-72 scripts (`retail_mission_production_assets` prints the object commands between each opcode-72
  command and the script's next MissionClearConditions 68 / MissionOver 67):
  - script 2 record 71 (after 70 `WaitStolen(aLimo_00)`, so the condition holds aLimo_00) until 212 MissionOver: only
    206 `Release(aLimo_00)` (opcode 23 0x33b322: LevelObject +4 |= 0x400) touches the car. 0x400 is in
    `GS3DStuff::checkForDespawn`'s mask (0x490, 0x2dd0ce), so the original may despawn the limo by distance while the
    condition holds it: `Vehicle::disable` repairs it and the condition reads the repaired car. The player-car keep
    (PlayerTest +312 / +316 / +368, 0x2dd29c..0x2dd2c2) holds while he drives it.
  - script 45 records 101 and 174 (aLimo_00 again): only 103 / 176 `StopObject(Player)` before 104 / 177
    MissionClearConditions.
  - opcode 86 (0/113, 55/142) has no condition.
- Character bodies (not ported, see below): `Character::initPhysic` 0x2f4465 creates the Character's body at its
  position / 100 (`b2World::CreateBody` 0x2f4514): a 0.5 m circle (0x3f000000), density 1, friction 0.3, filter
  category 2 for the player (0x2f45e6) and 4 otherwise (0x2f4572), mask 0xffff, group = the PhysicAttributes index + 1,
  then `SetMassFromShapes` 0x2f45ac and its Box2DUserInfo. The `PlayerTest` ctor 0x303701 creates the player's at 0x303900
  (stored at +0xb8), category 2 (0x303956), then `SetMassFromShapes` 0x303986 and `SetMass` 0x3039a0 with mass 0.01
  (0x3c23d70a): a car pushes the player and the player cannot push a car. `Character::updatePosition` 0x2f42cd sets the
  Character's position from its body after the step (body +4 / +8 × 100, 0x2f42f6..0x2f4320, then
  `LevelObject::SetPosition`), and PlayerTest moves by body velocity (`move` 0x3026b9, `updateAnim` 0x303fe9's cliff
  push, `Stop` 0x301a3d). So a Character's walk is the Box2D integration of its body.

# The frame that starts a cinematic, PlayerTest::getVehicle in a cinematic (OG-484)

- GS3DStuff::update 0x2e078d runs the list-0 walk, PlayerTest::Update (0x2e08a4) and the Vehicle updates and physics
  (0x2e08f0..0x2e0a12) before ScriptManager::update (0x2e0a46). A frame whose script starts a cinematic (the cinematic
  lock of ScriptManager::setState, 0x33f288) has therefore run its object pass as a walking frame: isInCinematic is
  still false, the previous frame's CControlManager lock and PlayerTest's input apply, CControlManager::update runs.
- PlayerTest::getVehicle 0x301231 returns NULL when ScriptManager::isInCinematic (0x301238), the player's +0x178 byte
  is clear (0x301244) and the blocking commands are not skipped (0x301254); otherwise +0x108, the car. +0x178 is cleared
  only by PlayerTest::stopDriving (0x30471a, `strb r4(0), [r0, #0x178]`) and set again by finishedStopDriving (0x301e74)
  and setVehicle: getVehicle is NULL only in a cinematic during the player's exit door sequence.
- PlayerTest::updateCarInteraction 0x30406d has six isInCinematic tests, all of them on camera calls only:
  case 5 (0x304272) `CControlManager::enterCar(!cinematic)` 0x304282 (0x32d38c: the bool gates CameraManager::enterMode(2,
  vehicle, 0.1)); case 6 (0x30433a) gates CameraManager::goToSide 0x304616 and setTouchScreenInputs 0x304620, and
  (0x30437c) `_SetTarget(NULL, !cinematic)` 0x30438e; case 14 (0x304438) `_SetTarget` 0x30444a (its setTouchScreenInputs
  (false) 0x3043b6 is unconditional); case 9 (0x3044fe) gates enterMode(0) 0x30463a and setTouchScreenInputs 0x304644,
  and (0x304556) `_SetTarget` 0x304568 before exitCar(true) 0x304574. _SetTarget 0x301260 with NULL clears +0x108 and
  calls CameraManager::enterMode(0, player, 0.3) when the camera mode is 1, or when the bool is set and
  !(flags240 & 0xfe); then Lock::setTarget(NULL).
- The getVehicle reads in the world frame (Vehicle::Update / collision / explode / disable, ContactListener::Add's
  GetPlayer()->getVehicle()): recordVehicleSpeed, recordOnJump, the race chase limit (flags 0x10000000), killPlayer on
  the explosion, the destroyed vehicle's leave, collision sound and recordDamage (`playerVehicle == this || flags344 &
  0x1000 || +240 == 6`, else +511 |= 1).
- Every city Vehicle record (the mission cars) has +4 0x244, bit 0 clear: disabled at load. Its list-0 place is
  therefore its script Enable (LevelObject::enable 0x316faa -> GameObjectManager::Add appends; an Enable of an enabled
  object returns at once, isEnabled 0x31683d). allscripts.gmap's car Enables (opcode 21): 17 7 aLincoln_00, 18 6
  aHummer_00, 19 6 / 20 7 aPimpCarF_00, 25 6 / 26 9 / 27 7 aHummer_00, 26 41 aCooper_00, 29 21 aPimpCarF_00, 30 127
  aCooper_00, 31 6 aVan_00, 33 8 aLincoln_00, 33 86 aPimpCar_00, 36 78 / 37 70 aPickup_00  (scripts 21..24, 34, 35 and 43 enable further cars). A SpawnPoint car is the list-0 object of its
  spawn (SpawnPoint::getSpawnObject's Add).

# OG-486: ScriptManager::unload and the DriveWell destroy guard

## Original logic

llvm-objdump --mcpu=arm1136jf-s of the pinned libsanangeles.so (`build/reviews/OG-486/arm/`); GOT words resolved
through the R_ARM_RELATIVE slots (GOT base 0x4b0048).

- `GS3DStuff::unload` 0x2de919 has one caller: `Menus::Map::Update` 0x2ebc2a (the in-game menu's confirmed quit to the
  main menu, after the popState loop and `SoundManager::endCutscene`). Its first steps: `CControlManager::lock` 0x32d1bd
  on Application +0x48 (0x2de92a), `ScriptManager::getRace()->reset()` 0x3386c9 (0x2de936: per opponent
  `displayOnMinimap(false, true)`, `showHighlight(-1)`, `setPathToFollow(NULL)`, +0x158 &= ~0x10000000; the player
  checkpoint `displayOnMinimap` and vt+0x78), `AIManager::clean` 0x2de944, then `ScriptManager::unload` 0x33fcb0
  (0x2de94c) and `GameObjectManager::Clear` 0x314fa0 on s_gom (0x2de958).
- `ScriptManager::unload` 0x33fcb0, in order:
  - 0x33fcb2..0x33fcdc: `AnimObject::SetAnim(-1)` 0x3493d9 on +0x34 (vehicle name), +0x2c (cinematic bars), +0x38
    (cinematic character), +0x30.
  - 0x33fce0..0x33fcf4: `ScriptManager::s_playerTest` (GOT 0x1ea0, = `GS3DStuff::playerTest`): vt+8 (the PlayerTest D0
    0x30362d) when set, then `s_playerTest = NULL`. GS3DStuff::unload later only stores `playerTest = NULL`
    (0x2dea1c..0x2dea22); the D0 stores nothing into `PlayerTest::s_player`.
  - 0x33fcf6..0x33fd04: Race +0x44 vt+4 (Race D0 0x338691: operator delete only), +0x44 = NULL.
  - 0x33fd02..0x33fd12: Mission +0x3c vt+4 (Mission D0 0x335f91: `Mission::clearConditions` 0x335c65 runs vt+4 of
    each of the +0xe4 conditions at +0xc4 and sets the count to 0; then the +0xbc arrays, +0x78 vt+4 and the AnimObjects
    +0x4c / +0x20), +0x3c = NULL.
  - 0x33fd10..0x33fd44: `SafeDelete<Script>` 0x33e955 of each of the +8 scripts (Script D2 0x339385:
    `ScriptManager::cleanCommand` per command, then its arrays; no world call), delete[] +0, +0 = NULL.
  - 0x33fd46..0x33fd76: +8 = 0, `s_me` = 0, `s_fadeIntensity` = `s_fadeTime` = -999, `s_failure` = `s_failureTime` =
    `s_raceTimer` = `s_raceTimeSeconds` = 0. It touches no cinematic state (+0x10), Revive (+0x40), skip button,
    pause flag, HUD or MiniMap marker.
- So on the unload path no condition exists when Clear (and `SpawnPoint::ClearAllSpawnInstances` 0x307029, 0x2dea24)
  frees the cars.
- `GS3DStuff::tearDown` 0x2df419 never calls it: `AIManager::clean` 0x2df426, Clear 0x2df432, then
  `ScriptManager::tearDown` 0x33fda9 (0x2df442: frees the skip button, the AnimObjects, the sprites, the Race, the
  Mission and the scripts, and resets no static; `s_playerTest` is left naming the PlayerTest that 0x2df4d8 deletes).
  Its Clear meets the Mission's conditions alive, with raw Vehicle pointers that nothing reads again: tearDown's only
  caller is `Application::Quit` 0x2d4cd0, reached from `appDeinit` 0x2d2706 (JNI nativeDone) and from
  `Menus::MainMenu::Update` 0x2ea722, which calls `nativeExit` right after. The process exits; no state is reused.

## Port

- `RetailWorldSession::beginUnload` (world_session.h) selects the GS3DStuff::unload teardown. `ApplicationWorld::quitToMainMenu`
   (application_world.cpp) calls it right before `quit()` releases the session; Application::Quit's path keeps the tearDown default.
- `~RetailWorldSession` on the unload path, after the popState loop: `CControlManager::lock`, the K37 `raceReset`
  (Race::reset), `AIManager::clean`, then `unloadScriptManager`: the four K29 AnimObjects `setAnim(-1)`, then
  `RetailSessionHost::unloadScriptManager` (retail_session.cpp): `s_playerTest` = NULL, the Race, the Mission
  (`retailMissionClearConditions` through the K30 host first: the condition D0s, so a DriveWell condition's
  `~MissionConditionDriveWell` runs here), the scripts (the VM's ManagerState holds `s_me`, the fade and race statics;
  the next loadScript's VM starts from the values the original stores) and `s_failure` = 0; the K37 Race view goes too.
  Then GameObjectManager::Clear and the remaining (tearDown-order) steps.
- `RetailGameObjectManager::setDestroyGuard` (asked by
  `preflightDestroy`, before any unlink: RemoveAndDestroy, every list Clear preflight, the spawn pool, the Weapons)
  is bound to `RetailWorldSession::levelObjectDestroyGuard`: outside the GS3DStuff::tearDown Clear it throws
  `std::logic_error` for a Vehicle that a live `MissionConditionDriveWell` slot reads (`driveWellHeld`: the K37 facade's
  live adapter of the car, `RetailWorldDriveWellVehicles::find`, against each undeleted DriveWell slot's
  `RetailDriveWellSlot::vehicle`). A mid-session RemoveAndDestroy of a held car therefore throws and changes nothing; on
  the unload path the guard finds no live condition (the Mission is gone); on the tearDown path it lets Clear free a
  held car, as the original does, and any later read of that car throws (OG-472, `RetailDriveWellVehicleOf::live`).
  The objects in no list (the manager's destructor, which no preflight reaches) are checked at their D2 through
  `setDestroying`; a refusal there aborts (`retailTeardownAbort`). Once MissionClearConditions has deleted the
  condition, a destroy is allowed and the adapter's next read throws.

## Deviations (OG-486)

- `ScriptManager::unload` deletes `s_playerTest` (the PlayerTest) before the Clear. The port releases its Player at
  GS3DStuff::tearDown's place (after `SpawnPoint::ClearAllSpawnInstances`) and only stores `s_playerTest = NULL`. In the
  original the destructors of that Clear read `PlayerTest::GetPlayer`, whose `s_player` still names the freed PlayerTest.
  The port does not reproduce reads of freed memory.
- `s_failureTime` has no native field (nothing reads it in the port); the store is not modelled.
- GS3DStuff::unload's later steps still run in GS3DStuff::tearDown's order (WORLD_LOAD.md).
- The tearDown path's condition D0s run with the K30 host's members (no `Mission::clearConditions` call).
- `MissionConditionSetUsUpTheBomb` keeps its Vehicle as a script handle through the facade (`vehicleExplode`), not a raw
  pointer; the guard covers DriveWell only.

Test: `retail_world_session_assets` (`retailLoadedTeardown`).

# People and cars

## Persistent Character bodies (OG-485)

- `PlayerTest(b2World*)` 0x303701: `new PhysicAttributes(1, NULL)` 0x3038c4 (+0x1c), `b2World::CreateBody` 0x303900
  (stored at +0xb8) with the def's allowSleep +0x28 = r9 = 1 (0x3038f8), a circle of radius 0.5, density 1, friction 0.3
  (0x3e99999a), category 2 (0x303956), mask 0xffff (r1 = -1 at 0x303796, stored 0x303862), group = the PhysicAttributes
  pool index + 1 (0x303960..0x303966), `SetMassFromShapes` 0x303986, then `SetMass` 0x3039a0 with {0.01 (0x3c23d70a),
  the shape centre, the inertia +0x7c}.
- `Character::initPhysic` 0x2f4465 (an NPC at its Enable: `Character::enable` 0x2f19d9 -> vt+0x7c `NPC::init` 0x2fdaad,
  which calls it when +4 has bit 0 or 0x80): `new PhysicAttributes(1, NULL)` when +0x18 is NULL (0x2f45ea), `CreateBody`
  0x2f4514 at `GetPosition() / 100` (0x2f44e4 / 0x2f44fc) with allowSleep 0 (0x2f4502), the same circle, category 4
  (0x2f4572; 2 for `GetPlayer()+4`, 0x2f45e6), mask 0xffff, group = index + 1 (0x2f4580), the filter kept at +0x32..+0x36
  (0x2f4596..0x2f45a4) for `resetCollisions`, `SetMassFromShapes` 0x2f45ac and the Box2DUserInfo {the Character,
  FindAMesh(sceneNode)} at body +0x90 (0x2f45d8).
- `Character::disable` 0x2f19b9 -> vt+0x80 `Character::clean` -> `cleanPhysic` 0x2f2fe1 (delete the user data, DestroyBody
  0x2f300c); `NPC::Update` 0x2ffe0d releases a dead NPC's body once its animation is -1 (0x2fffe0..0x30001a).
- `Character::updatePosition` 0x2f42cd: the Character's position is body +4 / +8 x 100 (0x2f42f6..0x2f4304) with the
  scene Z (`LevelObject::SetPosition` 0x2f4320). `NPC::Update` calls it as `NPC::UpdateSceneNode` 0x2fffce (0x30042a when
  down) after zeroing the live NPC's body velocities (0x2ffef4..0x2ffefc: the angular +0x48, then the linear +0x44 /
  +0x40) and `Character::updateAnimation` 0x2f3489, whose root-motion store wakes a body for a non-zero velocity (the
  inlined `b2Body::WakeUp` at 0x2f37cc..0x2f37d6: flags &= ~0x8, sleepTime = 0) before +0x40 / +0x44. The wait branch
  zeroes the linear velocity too (0x30023c).
- `GS3DStuff::update` 0x2e078d: after the fixed physics loop (0x2e0910..0x2e09b6) the player's body velocity is zeroed
  (+0x44 then +0x40, 0x2e09c4 / 0x2e09c6) and, unless the player sits in the car `getVehicle` answers (+240 & 0x400,
  0x2e09ce), `PlayerTest::UpdateSceneNode` 0x2e0ad2 reads the body; then the `Vehicle::step` loop and
  `ScriptManager::update` 0x2e0a46.
- `Character::getInVehicle` 0x2f390d calls `removeCollisions` 0x2f2b69 (each shape with a mask gets a zero filter,
  Refilter) at the entry's start; `Character::Update` calls `resetCollisions` 0x2f3091 (the saved filter, Refilter) once the
  exit clips are over (0x2f4116..0x2f4154); `switchCombatAnimation`'s 164 end calls it for an NPC.
- `ContactListener::Add` 0x320351's characterVehicle (ported in retail_contacts.cpp): car speed > 18, no +196, not dying
  or dead, the player's +372 guard (0x320404), the impact direction, `CControlManager::lock` (the player) or the NPC's
  `SetTarget(car)`, +196 = the car, `Character::hitByCar` 0x2f6299, and `PlayerTest::onObjectKilled` 0x304c05 for an NPC the
  player's car killed. `Character::hitByCar`: nothing while +236 has 0x10000; under 50 km/h max / 3 x 0.29999998 (the
  player) or max x 0.29999998 and clip speed 1, else max / 3 or max and speed 2; `applyDamage(damage, car, true)`
  (`PlayerTest::applyDamage` 0x30142d skips the armour with the flag); clips 19 / 18 / 17 / 20 / 21 by direction; the player
  sets +384 and plays `lrand48() % 100 < 50 ? 151 : 129`; an NPC dies at no health and `NPC::setHitByCar(true)` 0x2fef75.

## Pedestrians as Box2D bodies and a car hit (OG-442)

- `SpawnPoint::spawn` 0x3067d5 takes a pool object (`getSpawnObject`: `GameObjectManager::Add` appends it to list 0),
  then calls vt+0x18 `OnSpawn`, `SetRotation`, `SetPosition`, `PhysicAttributes::Init`, `GetHeight`, `SetPosition` again,
  and for s_type 5 `AIManager::addAI(npc, 0)`. Every tag-5 metatype constructs a plain `NPC` (ctor 0x2fe3c9, `NPC::Load`
  0x2fdcfd; OBJECT_FACTORY_COVERAGE.md).
- `NPC::Load` 0x2fdcfd: LevelObject::Load's +4 (the record's objectFields[0]), then the 11-word Structs::NPC tail: +428
  (record +0x48), +0xd8 maximum and +0xdc current health (record +0x60, 0x2fdd20..0x2fdd2a), the faction, the cash drop,
  the weapon type. The spawn pedestrians' metatypes are mostly +4 0x244 (bit 2: `NPC::applyDamage` applies), maximum
  health 100, +428 0 / 1 / 2 / 3 / 6 and a cash drop (`scripts/metatypes.py` in build/reviews/OG-442).
- `Character::OnSpawn` 0x2f2bb5: `setAnimation(-1, 1.0)`, +4 |= 2, `LevelObject::OnSpawn` 0x317819 (+4 |= 0x81), the
  node and shadow shown, then vt+0x7c `NPC::init` 0x2fdaad. `NPC::init` runs `Character::init` 0x2f1715 (health =
  maximum health, +4 &= ~0x10, +236 = 0) and `SetWeapon`, then **`Character::initPhysic` 0x2f4465 because +4 has bit 0
  or 0x80 (0x2fdac2..0x2fdace)**, then zeroes +312, +196, +236, +348, +340, +344, +356 and sets +352 = -1. So every
  SpawnPoint pedestrian has its circle body from its spawn: category 4, mask 0xffff, group = its own PhysicAttributes'
  index + 1, `SetMassFromShapes` (OG-485's NPC body).
- `GameObjectManager::despawn` 0x316579 (from `GS3DStuff::checkForDespawn` 0x2dd0c1): s_type 5 / 3 raise event 0x12;
  without +0x1c, vt+0x1c `NPC::OnDespawn` 0x2fee69 -> `Character::OnDespawn` 0x2f2a0c (LevelObject::OnDespawn,
  ResetPhysicInfo, setVehicle(0), +4 &= ~2, nodes hidden, vt+0x80 `NPC::clean` 0x2fd869: removeAI, `Character::clean` ->
  `cleanPhysic` 0x2f2fe1, DestroyBody), then `SpawnPoint::releaseSpawnObject`.
- `NPC::Update` 0x2ffe0d: alive, the body's angular (+0x48) and linear velocities are zeroed (0x2ffef4..0x2ffefc) before
  `Character::updateAnimation`'s root velocity, and `NPC::UpdateSceneNode` 0x2fffce reads the body back
  (`Character::updatePosition`). A spawn pedestrian has no path (`NPC::getPathToFollow` +300: only a script's
  `setPathToFollow` stores one; `NPC::goToNextPoint` walks to `GetNextRandomPos` points without it).
- The car hit (`ContactListener::Add` 0x320351's characterVehicle, OG-485), NPC side:
  - `NPC::SetTarget` 0x3009d1 (vt+0xdc): a cop (`NPC::isCop` 0x2fd635: metatype 48, 49, 111, 161, 162) without a
    vehicle seat whose +260 is NULL draws `lrand48() % 5` for a new target: 2 plays 79, 4 plays 64, 0 plays 97 (the
    SoundManager +140 bracket around `playEx`); then +260 = the target; with +356 & 0x2800 a NULL target clears both bits
    and a car target leaves them.
  - `Character::hitByCar` 0x2f6299 calls vt+0x84 `NPC::applyDamage(amount, the car, true)` 0x2fed91: only with +4 bit 2
    (0x2fed96), +0xdc -= amount (no clamp), then `NPC::notifyAttacked` 0x2fed45: `SetTarget(source)` and
    `EventManager::raise(EvNPC {16, 9, the NPC})`. Then the clip (vt+0xa0 `setAnimation`), vt+0xa8 `NPC::die(false)`
    0x2ff01d at no health, and `NPC::setHitByCar(true)` 0x2fef75 (+356 |= 0x400, vt+0xb8 `setVehicle(NULL)`,
    `AchievementManager::recordRanOverPed` 0x345a49).
  - `NPC::die` 0x2ff01d: `Character::die` 0x2f2d95 (follow and lock reset, the 175 / 86 death clip with +4 0x2000 /
    0x4000, the blood puddle, `AchievementManager::recordDeath`), EvNPCDeath 17, EvNPC 19 with +356 0x200, EvNPC 14,
    +356 &= ~0x2df, `equipWeapon(false, false)`, the weapon drop (`dropsOnNPCDeath`) and `Item::drop(16, ...)` of the cash.
  - `PlayerTest::onObjectKilled` 0x304c05 for an NPC the player's car killed: +428 0: `lrand48() % 2 == 1` plays 93;
    1 / 2: `% 3` 1 plays 83, 2 plays 71; 3: `% 2 == 1` plays 77; then `EvPlayer(22)` with +8 = +4 & 0x80 ? (+428 == 3 ?
    7 : 0) : 1.
- `Character::setDestination` 0x2f2105 (`ContactListener` Add / Persist's retarget against an ownerless body): the
  destination and the squared limit, stores only.

## A car hit and a shot on a pedestrian, to the end (OG-489)

- **NPC::Update 0x2ffe0d:**
  - 0x2ffeac: Character::Update 0x2f405d. With health 0 and neither +236 0x4000 nor 0x2000, it calls vt die(true).
  - 0x2ffee4..0x2ffefc: the velocity reset (OG-487). With +356 0x80, 0x2ffeea branches to 0x300470, which calls
    NPC::_detect 0x2ff181 and branches back to 0x2ffeec. The reset at 0x2ffeec..0x2ffefc runs either way.
  - 0x2fff04..0x2fff0a: alive and Character::isDown 0x2f1581 (-1 after a clip, or 162) jumps to 0x3002ce:
    - NPC::UpdateCarPosIfUnderWheel 0x2fe785, then +448 += elapsed.
    - Under the car (NPC::isUnderCar 0x2fde51 over the +196 car): past 999 ms, vt+0x84 applyDamage
      (int(getMaxHealth() x 0.29999998f), +196, true) and +448 = 0.
    - Not under it and not in 164 (0x30072c): +196 = 0. Past 2999 ms, setAnimation(164, 1, false, false, false) and
      +448 = 0.
    - Every branch returns to 0x2fff0c, so a clip set there takes its first update in the same frame.
  - 0x2fffe0: dead, with a body, at animation -1: the body's user data is deleted, then DestroyBody and
    Character +0xb4 = 0.
  - 0x2fff0c: with a clip, Character::updateAnimation. At the clip's last frame, NPC::switchAnim 0x2fd995:
    Character::switchAnim, then on 83..85 goToCombatIdle with +356 0x40 or the idle with 4, and on 96 the idle. If +4
    bit 1 is clear, Update returns.
  - 0x2fff34 / 0x3007f4: an unnamed NPC, dead and down, runs the fade. +420 += elapsed, then
    alpha = int(+420 / 3000.0f x -255 + 255), clamped to 0..255. Below 255: SetMaterialType 25 and SetAlpha. At 0:
    GS3DStuff::forceDespawn 0x2db721, which is GameObjectManager::despawn 0x316579.
  - 0x300428: down: NPC::UpdateSceneNode. If +196 is set, +448 = 0. Then it returns before the AI part.
  - 0x300206: +356 0x400 skips the AI branches.
- **NPC::clean 0x2fd869** (`NPC_clean.txt`) stores +420 = -5000 (0x2fd884). A dead pedestrian lies 5 s, then fades
  for 3 s.
- **NPC::die 0x2ff01d** (`NPC_die.txt`, retailNpcDie):
  - Character::die 0x2f2d95.
  - EvNPCDeath, EvNPC 19 (with +356 0x200), EvNPC 14.
  - +356 &= ~0x2df.
  - equipWeapon(false, false). A Weapon whose +4 has bit 8 (Weapon::dropsOnNPCDeath; the Beretta's 0xb) is dropped by
    Item::drop(metatype, position, 0) and removed; the position's y then += 50.
  - Cash above 0: Item::drop(16, position, cash).
- **Character::die 0x2f2d95** (`retailCharacterDie`, shared now with RetailCharacter::die):
  - die(true) plays 175 (86 with +236 0x08000000) and sets 0x2000; die(false) sets 0x4000.
  - The blood puddle (b_isBloodOn).
  - AchievementManager::recordDeath 0x345ba5 records the +428. It asks NPC::isCop only for +428 5 and 6 (0x345bd8).
- **Item::drop 0x2fc851** (`Item_drop.txt`): CreateGameObjectFromMetatype of the remapped metatype
  (retailItemDropMetatype: 8 -> 9, 16 stays), SetPosition, +104 = amount when non-zero, unlock, and the GOM Item list.
- **Character::switchCombatAnimation 0x2f5250** (`Character_switchCombatAnimation.txt`), on the 164 end of an NPC: the
  specific idle (getSpecificAnimation(165): context 1 36, context 2 42), resetCollisions, and setHitByCar(false): EvNPC 21
  and +356 &= ~0x400.
- **Character::shoot** (`Character_shoot.txt`) runs CastRay. A Character owner gets shooted: applyDamage, then
  NPC::notifyAttacked, which calls SetTarget(shooter) and raises EvNPC 9, and the 84 / 85 flinch (162 while down).
- **Vehicle::getCollisionRect 0x30ae3d** stores the four +0x58 words of every body shape into the same corners, so the
  last shape's corners survive. Vehicle::initPhysic creates the hull, the two caps and the sensor, and CreateShape
  prepends, so the list ends with the hull.

## A car hitting a person who fights (OG-487)

- **ContactListener::Add 0x320351** characterVehicle (OG-442, retail_contacts.cpp): for an NPC, `SetTarget(car)` (vt+0xdc),
  +196 = the car, `Character::hitByCar` 0x2f6299, and `PlayerTest::onObjectKilled` 0x304c05 when the player's car killed it.
- **NPC::SetTarget 0x3009d1**: the cop alert (NPC::isCop 0x2fd635 over `LevelObject::GetMetatype` 0x316a51, the metatype
  `GetMetatypeFromName` 0x315a41 gave the NPC's name) while +260 is empty, then +260 = the object (a Vehicle is a
  LevelObject of s_type 3) and the +356 0x2800 clear.
- **Character::hitByCar 0x2f6299** (`Character_hitByCar.txt`): `getMaxHealth` (an NPC's is NPC::Load's record +0x60,
  0x2fdd20), damage max x 0.29999998 under 50 km/h (clip speed 1) or max (speed 2), `applyDamage(damage, car, true)`,
  the clip by direction (jump table 0x2f62e2: 0/1 19, 2 18, 3 17, 4/5 21, 6/7 20; 8 none), NPC::die(false) at no health,
  then `NPC::setHitByCar(true)` 0x2fef75 (+356 |= 0x400).
- **NPC::applyDamage 0x2fed91**: only with +4 bit 2, health -= amount, then **NPC::notifyAttacked 0x2fed45**:
  SetTarget(source), EvNPC 9.
- **NPC::Update 0x2ffe0d**: dead (+236 0x6000) it still updates the clip and returns at the down test; +356 0x400 returns
  before the AI part (0x300206); the down part (0x2fff04 / 0x300428) as OG-489 lists: +196 set zeroes +448, past 999 ms
  under the car `applyDamage(max x 0.3, car)`, past 2999 ms the 164 get-up; the 164 end (switchCombatAnimation) runs
  resetCollisions and setHitByCar(false): EvNPC 21, +356 &= ~0x400. GuardController::onEvent 21 retargets the player
  (or the player's vehicle while riding).
- **NPC::die 0x2ff01d** (retailNpcDie, OG-489) and **AchievementManager::recordDeath 0x345ba5** (isCop for +428 5 and 6).
- **PlayerTest::switchAnim 0x303bb9** (`PlayerTest_switchAnim.txt`): over switchCombatAnimation's false, the jump table at
  0x303c0c (213 words, literal 0x303f34): 17..21 go to 0x303cc0, vt+0xa0 `setAnimation(-1, 1.0f, false, false, false)`,
  then the tail 0x303cac: PlayerTest +0xf0 (Character +236) &= ~0x200 (mask literal 0x303f40). **PlayerTest::Update**
  0x3053f6..0x305444: at animation -1 with health, 164.
- **Vehicle::shooted 0x308e81**: dead returns; else `Vehicle::applyDamage` 0x30a2e1; the Lock billboard byte when the lock
  names the car. **Vehicle::isDead 0x307b71** (health +0x398 <= 0), **getMaxHealth 0x307b61**, **getHealth 0x307b69**.
- **Vehicle::OnDespawn 0x310e75** calls **Vehicle::repair 0x30b9a4** (0x310ea4: health = getMaxHealth, 0x30ba6e..0x30ba78):
  a pooled car that left the world is alive at its maximum health.
- Mission scripts poll the NPC's health for 0 (no ScriptManager EvNPC listener exists in functions.tsv), so a fight NPC a
  car killed ends its mission objective by the same test as one the player beat.

# Items, the fade of a body and the blood puddle (OG-490)

- `Item::drop(int, vector3d, int)` 0x2fc851: the drop remap 0x2fc860..0x2fc8f4 (`retailItemDropMetatype`), then
  GameObjectManager::CreateGameObjectFromMetatype 0x2fc896, AddGameObjectOfType 0x2fc8aa, Item::SetPosition (vt+0x40,
  0x2fc8b6), the amount (`strh +104` 0x2fc8be, only when non-zero), `+4 |= 0x101` 0x2fc8c0..0x2fc8c8,
  GameObjectManager::Add(item, 1) 0x2fc8ce, Item::unlock 0x2fc8d4 and vt+0x18 0x2fc8de. NPC::die (`retailNpcDie`)
  drops the weapon when Weapon::dropsOnNPCDeath (and lifts the cash drop 50 on y), then the cash Item 16 of the NPC's
  cash amount.
- `Item::Update` 0x2fc749: LevelObject::Update. Unlocked: the camera distance squared against 25000000 (0x2fc848). A
  shown Item (`+4` bit 1) farther away hides (Item::hide 0x2fc519: list 1); a hidden one at that distance or nearer
  shows (Item::show 0x2fc56d: the tail of list 0, Item::grabSceneNode 0x2fcbdd). Locked: the +0x60 timer against +0x5c,
  then Item::unlock 0x2fc7fe. Type 3 (badge) locks when the global at 0x2fc81c has a zero +8 (0x2fc82a).
- `Item::grabSceneNode` 0x2fcbdd: the pooled model, the collectible_glow billboard (CGameBillboardFactory pool), the
  model's animation and the billboard placed at the model's `collectible_glow_dummy` node.
- `GS3DStuff::update` 0x2e078d: the list-1 loop (the next object read after the call), the pickable vector cleared, the
  list-0 walk (GS3DStuff::checkForDespawn 0x2dd0c1; a visible object's update; `+4 & 8` joins the pickables), and at its
  end `GS3DStuff::checkPickableProximity` 0x2deba1: a 300 box in a car (`PlayerTest +240 & 0x400` and a vehicle), else
  100, around the player; Item::pickup for each Item in the box.
- `Item::pickup` 0x2fcff9: `if (!unlocked()) return; if (isUsable()) { add(); playPickupSound(); lock(); }`.
  Item::isUsable 0x2fc495, Item::add 0x2fca3d (cash: PlayerTest::addCash, the "+$" message, the dropped-cash
  achievement; health, armour; weapons through the WeaponManager), Item::playPickupSound 0x2fcef9, Item::lock 0x2fc67d
  (`+4 |= 0x100`, dropSceneNode, GameObjectManager::RemoveAndDestroy).
- `GS3DStuff::checkForDespawn` 0x2dd0c1: `+4 & 0x490`; 0x800 despawns at once; else the distance from the outer centre
  (s_outterCenterCiv) against the type's limit.
- `Character::loadBloodObjects` 0x2f18b5: SceneNodeManager::findOrCreatePool("./blood_puddle.bdae", 8, CGameFactory).
- `Character::showBloodPuddle` 0x2f2cd9 (from Character::die 0x2f2d95 when blood is on): the grab, SetMaterialFlag 2 / 4
  / 16, addChild under the Character's root, visible, the first timeline's setLoop(false), setPosition(0, 0, -13).
- `Character::removeBloodPuddle` 0x2f172d (Character::clean 0x2f3039, NPC::clean 0x2fd869): hidden, removeChild; the
  node is not returned to its pool.
- `NPC::Update` 0x2ffe0d, the dead branch at 0x3007f4: alpha = +420 from -5000 over 3000 ms, then forceDespawn.
  GS3DStuff::SetMaterialType 0x2dc0a5 (type 25 on every material of the root's subtree, the puddle child included) and
  GS3DStuff::SetAlpha 0x2df34d (material 0 of each mesh node).

# Weapon items (OG-493)

- `Item::pickup` 0x2fcff9 (OG-490): unlocked, `Item::isUsable` 0x2fc495 (types 0 and 4..9 always), `Item::add`,
  `Item::playPickupSound` (4..9: sound 143), `Item::lock`.
- `Item::add` 0x2fca3d, the weapon cases (amount = `ldrsh +0x68`): 4 addWeapon(1) addAmmo(0) 0x2fcb1a; 5 (3, 1)
  0x2fcb2e; 6 (4, 2) 0x2fcb42; 7 (5, 3) 0x2fcb56; 8 (7, 4) 0x2fcb6a; 9 (8, 5) 0x2fca8e.
- `Item::addWeapon` 0x2fc941: `Application::GetInstance()+0x50` getWeaponInList(id, -1) 0x2fc954, Weapon::isLocked.
  Locked (0x2fc9ca): Weapon::unlock 0x330835, then with getWeaponLimitedTo(-1) == -1 (`adds r0, #1; bne`) the current
  weapon's type against the picked weapon's type (`cmp; bge`), and when below, or (second getCurrentWeapon) when the
  current type is 9, `Application+0x4c` CHudManager::switchWeapon(int)(type) 0x2fca04. Unlocked: for id 1 the second
  weapon 2 (0x2fc96e), for id 5 weapon 6 (0x2fca0a); a NULL or unlocked second returns; a locked one is unlocked and
  the same switch test runs, still comparing against the first weapon's type (r7), switching to the second's type.
- `Item::addAmmo` 0x2fc909: setAmmo(type, getAmmo(type, -1) + amount, -1).
- `CHudManager::switchWeapon(int)` 0x323d19: getWeaponInList(id, -1), `+0xb8` AnimatedButton::setWeaponAnim(type),
  WeaponManager::swapWeapon(id) 0x33197d (current = id; swapWeapon 0x3318e5: setRHWeapon, the left hand's removeAll for
  a single gun, reloadRocket for type 7, setLHWeapon for a double / two-handed weapon or Fists), `+0x9c` Ammo::setWeapon.
- `Weapon::unlock` 0x330835: AchievementManager::recordWeapon(type, false) (stat 28's bit), toggleWeaponSelector(true)
  for a type other than 0, `+0x79 = 0`. `Weapon::lock` 0x330465: recordWeapon(type, true), `+0x79 = 1`.
- `GS3DStuff::load` 0x2dfb15 step 9: `WeaponManager::init` 0x3312cd (both contexts' ten Weapons by
  CreateGameObjectFromMetatype of {50, 8, 41, 0, 128, 155, 42, 123, 130, 11}, Fists unlocked, the ammunition zeroed,
  toggleWeaponSelector(false)) and `WeaponManager::setPlayer` 0x331141. GS3DStuff::unload's `WeaponManager::clean`
  0x3311e9 deletes the Weapons.
- Revive (death, 0x338c41): `WeaponManager::lockAllWeapons` 0x3319a1 and `CHudManager::switchWeapon()` 0x3238ad
  (nextWeapon(1)), as `RetailRevive` already calls them.

# Guns of the player (OG-496)

- `PlayerTest::attack` 0x305a1d, its gun tail 0x305a5a..0x305ae4: without Character +240 0x04000000 and not the first
  call, `Character::ready(speed)` 0x2f26ad and return. A locked target (+0x162) not in front
  (`PlayerTest::isFacingTarget` 0x3025cd: XY dot > 0.9) returns. Otherwise `PlayerTest::shoot(speed, first)`, with
  speed 2.0 for the first call and 1.0 after it.
- `PlayerTest::shoot` 0x303b6d: `Character::shoot(this + 4)` 0x2f55d1. When it fires, `EventManager::raise(EvPlayer(22,
  2))` (Application +0x38) and return 1.
- `PlayerTest::switchAnim` 0x303bb9: when `switchCombatAnimation` returns false, the jump table at 0x303c0c sends 50,
  51, 52, 53, 89, 140, 141, 165, 55, 59, 64 and 73 to the common tail 0x303cac (+0xf0 &= ~0x200). The gun combat idles
  take the tail 89 takes.
- `PlayerTest::Update` 0x304ec9 calls `Character::checkForWeaponReload` 0x2f207d at 0x30510a, on foot after
  CControlManager::update. With the gun's clip at 0 or less and its ammunition type held (getAmmo > 0, category 8), it
  runs `Weapon::reload(false, ammo)` 0x330bf9 and the reload clip (setReloadAnimation: types 1 / 5 -> 51, looped).
- `COnFootControlHandler`, the gun branches. `handleAttackReleased` 0x32e69d: +0x1c = combatTimestamp (0x32e6e2).
  `handleAttackPressed` 0x32e76d: +0x1c = 0, +0x2e = 0, +0x20 = the old combatTimestamp (0x32e78e..0x32e79a), then the
  Fists path without the buffered press. `handleAttackHeld` 0x32e6f9 (gun only): combatTimestamp = now, +0x2e once now
  >= +0x20 + 500, then with unknown12 set handleStickReleased(true) and PlayerTest::attack(true), else attack(false).
  `CControlManager::update` 0x32d72d's gun part (0x32d836..0x32d844): with +0x1c set and either now >= +0x1c + 250 or
  +0x2e, it sets unknown12 and clears +0x1c. VirtualButton raises Pressed on the first touched frame and Held on each
  frame after it.
- `CHudManager::limitToWeapon` 0x323cdd: `WeaponManager::limitToWeapon(id, -1)` 0x331495 (0x323cf2), then
  `CHudManager::switchWeapon()` 0x3238ad (0x323cfa). For id != -1 (lsrs 0x323cfe) it grays out the +0xb8 (0x323d06)
  and +0xbc (0x323d10) AnimatedButtons. Script command 80 (0x33a67c) is limitToWeapon(weapon). Command 81 (0x33a64c)
  and the script end's actionWeaponLimit are limitToWeapon(-1) unless `WeaponManager::getWeaponLimitedTo` 0x3311d1
  is -1.
- `WeaponManager::setWeapon` 0x331821 hangs the gun scene from r_h_weapon-node / l_h_weapon-node
  (getRHWeaponNode / getLHWeaponNode).

# Victims of an explosion (OG-427)

- `Vehicle::explode` 0x31325a: `Explosion::applyExplosionDamage(world, pos, 700, 800, this)`.
- `Explosion::applyExplosionDamage` 0x32f769: an AABB of (pos -/+ radius) / 100 (0x32f7a0..0x32f7d6), `b2World::Query`
  0x32f7e4 with room for 100 shapes; per returned shape its body's user data (the LevelObject), skipped when NULL or the
  source (0x32f80e); amount = (int)(damage * clamp((radius - |victim - source|) / radius, 0, 1)) (0x32f874..0x32f8d0,
  sqrt over the 3D GetPosition difference); then vt+0x84 applyDamage(amount, NULL, true). There is no de-duplication:
  a LevelObject with N shapes in the box is damaged N times  (a car has 6 shapes). Category 5 with +236
  0x10000 and health <= 0 takes the dead-in-vehicle branch (0x32f8fe).
- `NPC::applyDamage` 0x2fed91: only with +4 bit 2 (0x2fed96 `lsls #0x1d`), +0xdc -= amount unclamped (0x2fed9a..0x2feda0),
  then `NPC::notifyAttacked` 0x2fed45(source): with a NULL source no SetTarget (0x2fed56 `cmp r1, #0; beq`), then
  `EventManager::raise` EvNPC {0x10, 9, this}.
- `Vehicle::applyDamage` 0x30a2e1: with +4 bit 2, or with the driver (+0x2b8) the player (GetPlayer()+4), health
  (+0x398) -= amount.
- The pedestrian's death: its next NPC::Update runs Character::Update's death test (health <= 0 without +236 0x4000 /
  0x2000), then NPC::die (EvNPCDeath, recordDeath, Item::drop).
- A wrecked Vehicle's chain explosion: `Vehicle::Update` 0x313b01's dead timer, `hasNode(repairLight) && isDead()` and
  deathTimer > 4999 (literal 0x1387 at 0x313d44), then explode().

# The weapon button and Ammo (OG-497)

- `COnFootControlHandler::handleWeaponSwitched` 0x32e588 (onEvent's type-6 Released): `PlayerTest::GetPlayer`, then
  `PlayerTest::switchWeapon(false)`.
- `PlayerTest::switchWeapon(bool unarmed)` 0x3016b4: returns at once with +0x1f8 set (Revive's `lockSwitchWeapon`).
  Otherwise `CHudManager::switchWeapon(0)` 0x323d18 (unarmed) or `CHudManager::switchWeapon()` 0x3238ac, then
  `WeaponManager::getCurrentWeapon`, `Character::switchWeapon(this + 4)` 0x2f28ec, and with a target at +0x108 of
  LevelObject::s_type 5, `NPC::notifyTargeted(true, Character)` 0x2fedac. Last, `getWeapon()->show()` (Weapon::show
  0x3303d0).
- `CHudManager::switchWeapon()` 0x3238ac: `WeaponManager::nextWeapon(1)` (the next unlocked weapon in list order,
  under the weapon limit, usable from a car when seated), then the +0xb8 AnimatedButton's `setWeaponAnim(type)`,
  `WeaponManager::swapWeapon` and +0x9c `Ammo::setWeapon`.
- `Character::switchWeapon` 0x2f28ec: from one of the combat clips it tests (0x59, 0x32, 0x37, 0x3b, 0x49, 0x40, 0x60,
  0x36, ...), +0xec |= 0x400000 and `goFromCombatToIdle`; that clip's end (54 / 58 / 63 / 71 / 80 / 96 -> 165) runs
  `Character::ready` for the new weapon while bit 22 is set, and clears it.
- `NPC::notifyTargeted` 0x2fedac: reads the current weapon first; targeted: NPC +312 = the character and
  `EvNPC(16, isGun || isProjectile ? 3 : 4, npc)`.
- `Weapon::show` 0x3303d0: for a gun or projectile, the +0x10 scene node's `setVisible(1)` (and +0x6c for a dual).

# Dual and two-handed guns (OG-498)

- metatypes.gmap (Structs::Weapon flags, read by the retail loader): DoubleBeretta 41 (type 2, double, clip 24, ammo 0,
  damage 40, 6 shots/s), DoubleUzi 42 (type 6, double, clip 128, ammo 3, damage 30, 9/s), AK47 0 (type 3, two-handed,
  clip 64, ammo 1, damage 30, 9/s), Shotgun 128 (type 4, two-handed, clip 8, ammo 2, damage 100, 1/s, range 1000),
  Sniper 130 (type 8, two-handed, clip 5), RPG 123 (type 7, two-handed, clip 1).
- `Weapon::isDouble` 0x330389 (+0x58 bit 0), `isTwoHanded` 0x330391 (+0x58 bit 2), `isGun` 0x330399 (types 1..6 and 8).
- `Character::goToCombatIdle` 0x2f2581 (2 / 6 -> 59, 3 / 4 -> 73), `Character::ready` 0x2f26ad (from
  getSpecificAnimation(165) only: 2 / 6 -> 142, 3 / 4 -> 146), `Character::shoot` 0x2f55d1 (from 59: 2 -> 62, 6 -> 61;
  from 73: 3 -> 78, 4 -> 77; its idle cases 165 / 166 / 169), `setReloadWeaponAnimation` 0x2f1f9d (2 / 6 -> 60, 3 -> 76,
  4 -> 75), `switchCombatAnimation` 0x2f517d (61 / 62 -> shoot then 59, 77 / 78 -> 73, 142 / 146 readyThen 59 / 73,
  60 / 75 / 76 -> goToCombatIdle, 63 / 80 -> getSpecificAnimation(165)), `goFromCombatToIdle` 0x2f27c9 (59 -> 63,
  73 -> 80). These are the functions the port already shares (retail_character.cpp, retail_character_reload.cpp).
- `Character::getSpecificAnimation` 0x2f1a31: in context 0 (PlayerTest), vt+0xd8 getWeapon (PlayerTest::getWeapon: the
  WeaponManager's current weapon) of type 7 gives the rocket clips, else `isTwoHanded` gives 165 -> 166, 188 -> 189,
  202 -> 203, 0 -> 205, ... (0x2f1a76..0x2f1a92 and the following blocks). PlayerTest's own idle and run therefore use
  move_idle_armed2handed 166 / move_run_armed2handed 189 with a two-handed weapon.
- `Weapon::shoot` 0x331021: type 2 (0x331036) alternates: with +0x58 bit 1 the second gun's flash and trace, bit 1
  cleared; otherwise the main gun's, bit 1 set; one round each. Type 6 (0x33103a) shows both flashes, two traces, two
  rounds. Every other type: the main gun, one round, one trace (the Shotgun has no pellet spread).
- `WeaponManager::setWeapon` 0x331821: the gun under the right hand node, and for `isDouble` (0x33189e) the second gun
  (Weapon +0x6c) under the left hand node.
- `Item::addWeapon` 0x2fc941: a Beretta (1) or Uzi (5) Item with that gun already unlocked unlocks the dual (2 / 6) and
  switches to it when no limit is set and the current weapon's type is below the gun's (0x2fc96e / 0x2fca0a).
- The sniper: `COnFootControlHandler::onEvent` 0x32ed5d sends the attack press with weapon type 8 or 9 to
  `CControlManager::lock` + `enterSniping(true)` 0x32d299 (0x32eeac..0x32eed2), not handleAttackPressed; and
  `PlayerTest::attack` 0x305a1d with type 8 / 9 runs only `Weapon::isReady`, then needs CameraManager mode 4 (the sniper
  camera) for `PlayerTest::snipe` 0x30577d (type 9: photo). The projectile (7) goes through Character::shoot's
  shootProjectile (Rocket::launch).

# CivPassiveController and NPC::flee (OG-501)

- `SpawnPoint::spawn` 0x3067d5: for an s_type-5 object, after OnSpawn and `PhysicAttributes::Init`,
  `AIManager::getInstance()->addAI(npc, 0)` (0x306966). `AIManager::addAI` 0x340455 switches on NPC +428: 0 a
  CivPassiveController on civ_passive, 1 / 2 CivAgressiveController, 3 CopController, 5 GuardController, 6 a
  CivPassiveController on npc_scripted (initial 0 becomes 1; 5's 3).
- `CivPassiveController` 0x340c75: state 1 runs `NPC::goToNextPoint(false)`; attaches 16 and 22. `onEvent` 0x340cd5
  walks the transition table (`NPCController::onEvent` 0x34228d: EvNPC 16 whose subject is its NPC): civ_passive 0 / 1 on
  6, 7, 8, 9, 21 -> 5, on 2, 3 -> 4; 4 on 4, 8, 9, 21 -> 5; 5 on 9, 21 -> 5, on 13 -> 1; ... EvPlayer 9 / 10 act only in
  state 8. `switchState` 0x340b6d: 1 goToNextPoint(cond == 21), 2 wait(2), 4 freeze, 5
  `NPC::flee(getPhysicAttributes()->GetNextRandomPos(0, 0, GetPosition()))` (0x340bb4: bl 0x31cf74, bl 0x2fea78).
- `NPC::flee` 0x2fea79: returns when `isDead` (vt+0x54 `Character::isDead` 0x2f1f1d: +236 0x4000 or 0x2000, set by
  NPC::die); +356 = (+356 & ~0x1c) | 0x400004; `setDestination(point, 100)`; `Character::runToLocation` 0x2f3fa5 (returns
  when isDead or isDown; +236 mode 4, turnToward, setAnimation(getSpecificAnimation(188), loop, root motion): 39
  civil_man_run in context 1, 44 civil_woman_run in 2); 34 -> 35; without +356 2 `SoundManager::playEx(+240 ? 91 : 65)`;
  +356 |= 2.
- `NPC::Update` 0x2ffe0d: the movement branch 0x300504 (+356 & 3 without 0x400 / the attack bits): turnToward, +149 = 1,
  the arrival below the limit squared: +356 &= ~3, NPC::Stop unless 0x400000 (flee keeps the run going), |= 0x4000,
  EvNPC 1. Then 0x30029a (after the AI part, or at once with 0x400): +356 & 4 with the current clip
  getSpecificAnimation(165): +356 |= 0x8000, `NPC::goToNextPoint(false)` (0x3002c8).
- `NPC::goToNextPoint` 0x2fe085: `NPC::getNextPoint` 0x2fdff1 (no path: `GetNextRandomPos(0, 0, GetPosition())`), then
  +356 |= 0x400000 and `NPC::goToLocation` 0x2fd479 (0x8000: `NPC::runToLocation`, setMovementMode & 0xffffbfe2 | 2; else
  walkToLocation & 0xffffbfe1 | 1; setDestination(point, 100)); no point: &= ~0x400000, goToIdle.
- `PhysicAttributes::GetNextRandomPos` 0x31cf75: OG-441's `RetailRandomPosition::next` (one lrand48 roll per call, the
  PhysicInfo[0] random-edge cursor; with no usable neighbour in mode 0 `GetRandomDestination` over the sidewalk).
- `ContactListener` Add / Persist (OG-442): an eligible NPC's (+428 0 / 1 / 2, no path) retarget against an ownerless body
  calls `Character::setDestination` and, with +356 & 4, re-issues `Character::runToLocation` (reissueRun).

# The explosion of a wreck after 5000 ms (OG-509)

- `Vehicle::Update` 0x313b01: 0x313b16..0x313b1e +901 (explosionFinished) -> the finished branch; 0x313b20..0x313b24 a
  NULL +28 name -> 0x313ba6, the fade (fadeTimer += elapsed, alpha 255 - 255 * t / 3000, `GS3DStuff::SetMaterialType(scene,
  25)`, `SetAlpha(scene, alpha, 0)`, alpha 0 -> +4 |= 0x800). Then 0x313c32 `ldr [r7, #0x380]` (+896 repairLight) non-NULL
  and vt+0x54 isDead: +0x39c (+924) += elapsed, `cmp` with the literal 0x1387 (4999), `bl` 0x314a34 (explode) past it
  (0x313c5e / 0x313c60); then setVisible(light, true), `SetMaterialFlag(light, 2, true)` 0x313c78, the first animator's
  timeline jumpTo((start + end) * 0.5) and setScale, `playEx(119, loop)` 0x313ccc unless +792 skid or +421, and the
  repairGlass (+816 / 0x330) words.
- `Vehicle::grabSceneNode` 0x310499: with the model's `dummy_p_smoke_00-node` the p_smoke_00 / p_fire_00 pool nodes
  (CGameFactory pools of 5 that grow on demand: a grab never fails) at +816 / +896, glass flag 2 off and type 25, light
  type 13.
- `Vehicle::explode` 0x3130a1 (retail_vehicle_explosion.h, OG-323 / OG-356): +900, the +344 highlight, flag 2 off, the
  burned colour 0xff231919 on the scene and the interior, the +952 animator added to the scene (0x31312a) with its
  timeline started (callback VehicleExplosionAnimCallback 0x30a2d1 -> postExplosion 0x30a2ad: +900 = 0, +901 = 1,
  immobilize, hideWheels), health 0, killPlayer for the player's car, `playEx(110)`, `Explosion::drawExplosion(GetPosition,
  {50, 50, 50})` 0x32f6dd (loadExplosion's one global node: setVisible, setPosition, flag 2 off, timeline jumpTo(start),
  `s_cameraShakeTimer = 1000.0f`, literal 0x447a0000 at 0x32f764), `Explosion::applyExplosionDamage(this, position, 700,
  800)` 0x31325a, stopDriving / Stop, EvVehicleDestroyed (AIManager removes the car's VehicleController), stopSiren,
  cleanupTargetDetection, +421, hideHighlight, `AchievementManager::recordDestroyedVehicle` 0x3132c2.
- `SpawnPoint::spawn` 0x3067d5's tail 0x306904..0x306916: `LevelObject::GetMetatype`, then `delete[]` of +28 and +28 = 0:
  every SpawnPoint object is unnamed, so its wreck fades; the named level cars (the Cooper, the race rival) do not.
- `GS3DStuff::checkForDespawn` 0x2dd0c1: a dead car goes to the distance part, where +4 0x800 (0x2dd10e) despawns at once.
- Wanted level: `WantedLevelManager()` attaches EvPlayer 22, EvNPC 16 and EvNPCVehicle 19 only; EvVehicleDestroyed (20)
  reaches only AIManager. Destroying a car changes no wanted level itself; the blast's EvNPC 9 of a hurt pedestrian
  reaches the WantedLevelManager as for any NPC (OG-427).
- Occupants: a traffic car has a driver NPC only while the player opens its door and pulls him out (OG-686, MISSIONS.md), so
  otherwise no occupant dies or ejects here.

# A wreck as drawn: fire, smoke, the explode animation (OG-511)

- `Vehicle::grabSceneNode` 0x310499: `SceneNodeManager::findOrCreatePool` / `grab` 0x322388 (a pool that grows on demand:
  constructScene when empty) for p_smoke_00 (+816) and p_fire_00 (+896) under the model's `dummy_p_smoke_00-node`, then
  `SetMaterialFlag(smoke, 2, false)`, `SetMaterialType(smoke, 25)`, `SetMaterialType(fire, 13)`, both invisible, their
  timelines not looping. Every car whose model has the dummy gets its own two nodes.
- `Vehicle::Update` 0x313b01 (`RetailVehicle::update`): dead (`hasNode(repairLight)`
  and isDead) -> fire setVisible(true), `SetMaterialFlag(fire, 2, true)` 0x313c78, jumpTo((start + end) * 0.5), setScale 1,
  sound 119; smoke setVisible(true), middle. Health ratio in (0, 0.3) -> smoke flag 2 off, visible, middle. Otherwise
  jumpTo(start), setScale 0 on both (setVisible is not called: a car repaired above 30 % keeps a visible smoke node, held at
  its start, where the BirthRate track is 0). The finished branch (+901): jumpTo(start) on both. The dead branch runs every
  frame, so a burning car's nodes sit at their timelines' middle plus one frame.
- `GS3DStuff::SetMaterialType` 0x2dc0a4 / `SetMaterialFlag` 0x2dc0ec recurse through getChildren and set every node whose
  vt+0x98 getMaterialCount is non-zero; `collada::CParticleSystemSceneNode::getMaterialCount` 0x2a7c04 answers +0x18c, the
  count of the materials prepareMaterial pushed (1: the scenes' one bound material).
  So explode's `SetMaterialFlag(scene, 2, false)` reaches both pool nodes (the dead branch sets the fire's again the same
  frame) and the fade's `SetMaterialType(scene, 25)` turns the fire node (13) into 25.
- `GS3DStuff::SetColor` 0x2ded04 / `SetAlpha` 0x2df34c act only on node types 'daem' 0x6d656164 / 'daes' 0x73656164 and
  stop there; the particle node's getType 0x2a6254 is 'daep' 0x70656164. The burned colour 0xff231919 and the fade's alpha
  do not reach the particles.
- `GS3DStuff::SetVisibility` 0x2dc038: setVisible (vt+0x50) on every node with materials, recursing into all children.
  `Vehicle::hideWheels` 0x3090b0 calls it with false on +0x2a4..+0x2b0, the four wheel nodes (`wheel_*-node`), so their
  whole mesh subtrees are hidden. `postExplosion` 0x30a2ad: +900 = 0, +901 = 1, immobilize, hideWheels.
- `Vehicle::explode` 0x3130a1 adds the +952 anim_car_explode animator to the car's own scene (0x31312a); in the original
  that scene is the drawn car. Its 18 bindings: position / rotation on root-node, the four wheel nodes and the front doors,
  CVisibility on `wheel_*-node1`.
- `Explosion::loadExplosion` 0x32f668: one global p_explosion_00 node (constructScene, flag 2 off, flag 0x10 on, type 13,
  invisible, added to the scene manager's root), built at the first `drawExplosion` 0x32f6dd and kept: it belongs to the
  world, not to any car.

# Sniper mode (OG-504)

- `COnFootControlHandler::onEvent` 0x32ed5d: an attack press with weapon type 8 or 9 calls `CControlManager::lock` and
  `enterSniping`. It does not call PlayerTest::attack.
- `CControlManager::enterSniping` 0x32d299: CHudManager::sniping 0x323abd, Character::goToCombatIdle (64),
  `CameraManager::enterMode(4, player, 0.3, 0)`, the SniperControlHandler becomes the active handler. The tutorial
  12422 / 12423 (0x3086 / 0x3087) is pushed once (static `s_sniperTutorial`, Application tutorials on; a menu stack that
  is not empty is popped first with popAll).
- `CControlManager::exitSniping(bool)` 0x32d45d: lock, CHudManager::walking, Character::goFromCombatToIdle, optionally
  `CameraManager::enterMode(0)` (the current FPSCamera's exit, which calls exitSniping(false) again), back to the on-foot
  handler, unlock.
- `CControlManager::update` 0x32d72d: returns in a cinematic. With the sniper handler active it leaves sniper mode on
  PlayerTest +240 0x4000 / 0x2000, health <= 0 or isDown (`exitSniping(!inCinematic)`).
- `FPSCamera::enter` 0x333f71: CHudManager::sniping, `_SetTarget(0, false)`, PlayerTest::hideMesh (+0xf0 |= 0x800),
  CControlManager::unlock. `FPSCamera::exit` 0x3340c1: exitSniping(false), showMesh, setFOV(50).
- `PlayerTest::Update` 0x304f92: with the mesh hidden it skips the reload check, the lock block, updateAnim and the floor.
- `SniperControlHandler` 0x32f391 / 0x32f201 / 0x32f0e9..0x32f18d: the attack button (+0x7c) presses / holds / releases
  call handleAttackPressed (CControlManager::enterCombat, PlayerTest::attack), the exit sight button (+0x78) release
  calls exitSniping(true), the keys zoom (FPSCamera::zoom), aim (incVerticalAngle) and turn (SetRotation).
- `PlayerTest::snipe` 0x30577d: the ray from position + 75 z along the camera's look (range from the Weapon),
  castRay(detailed), blood splash, Weapon::snipe (one round, the bullet trace), objectShooted, the target's health,
  onObjectKilled, the reload, raisePlayerEvent(2).
- `PlayerTest::switchAnim` 0x303bb9: jump table 0x303c0c (`cmp #0xd4; bhi 0x303cac`). Own cases are 1, 2, 3, 4, 7..23,
  26, 28, 30..33, 54, 58, 63, 96, 190, 193, 198, 204, 207 and 212. Every other id goes to the common tail 0x303cac
  (+0xf0 &= ~0x200).
- `Menus::Tutorial::Notify` 0x2ea33d: pop(true) on the widget's action 1, sound 210. `Tutorial::Show` 0x2ea435: sound 213.

- Weapon 8 comes from scripts 46, 51, 65 and 66 (Item 130 -> 131: addWeapon(8), addAmmo(5)), from script 42's GiveWeapon(8)
  (79) and LimitToWeapon(8) (80, CHudManager::limitToWeapon 0x323cdd -> switchWeapon), from script 61's LimitToWeapon(8), and
  from the weapon shop (`{2500, 0x000800a3, 0x3043, "sniper", 1}`).

## OG-523: the aim sign and limits

W adds +1 degree and lowers the sight; the limits are +30 / -55. The original does the same.

- **Keys.** In SniperControlHandler::onKeyboardEvent 0x32f201, the jump table at 0x426a74 is indexed by key - 0x25.
  'W' (0x57) and 38 go to 0x32f2e6, which calls incVerticalAngle(+1.0f) (0x3f800000 at 0x32f378). 'S' (0x53) and 40 go
  to 0x32f2d8, which calls incVerticalAngle(-1.0f) (0xbf800000 at 0x32f374). `RetailSniperControlHandler` maps the same
  keys to the same deltas.
- **Limits.** FPSCamera::incVerticalAngle 0x333db9 adds the delta when it is > 0 and the angle is < 30.0f (0x41f00000),
  or when it is < 0 and the angle is > -55.0f (0xc25c0000). Both comparisons are strict, and the angle can overshoot a
  limit by less than one delta. `RetailFpsCamera::incVerticalAngle` uses the same tests.
- **Rotation.** FPSCamera::update 0x3344f5 sets the eye to GetPosition + scene z axis * 75 (0x42960000). It then
  calls fromAngleAxis 0x27b345 (GOT +0xea0) with 0.017453292 (0x3c8efa35) * verticalAngle and GetRight (vt+0x38),
  then normalize 0x1c8d11 (GOT +0x27a8). It computes the look-at as (rotation * GetFront (vt+0x3c)) * 300
  (0x43960000) + GetPosition through operator*(vector3d) 0x251d99 (GOT +0x19fc). `RetailFpsCamera::update` makes the
  same calls, in the same order, on the same objects.
- **Execution.** The OG-126 oracle (`retail_camera` test, `scenario_fps`) runs the original FPSCamera code under
  unicorn. Its drags move verticalAngle in both directions, and the test compares the port's verticalAngle and lookAt
  with the original's bit for bit after every update.
- **Why W lowers the sight.** Retail behaves the same way. The look-at starts from the owner's position, which is 75
  units below the eye, so at angle 0 the sight points down (pitch -75 over 300). A positive angle about GetRight
  points it further down. Levelling the sight
  takes about -14 degrees.

# OG-419: a SpawnPoint car that spawns inside the collision

- Box2D is the shipped 2.0.1 build. Its constants match the port's copy:
  - `b2ContactSolver::SolvePositionConstraints` 0x3f5519: C = baumgarte x clamp(separation + b2_linearSlop 0.005
    (0x3f5860), -b2_maxLinearCorrection 0.2 (0x3f5864), 0); done when the deepest point is above -1.5 slop (0xbbf5c28f).
  - `b2Island::Solve` 0x3f82a9 passes b2_contactBaumgarte 0.2 (0x3f85ec) in each of the step's iterations (10, see
    RetailWorldUpdate).
  - The sleep tolerances are 2.0.1's: 0.5 s (0x3f000000), 0.01^2 (0x38d1b717) and (2/180)^2 (0x3901742e).
- `Vehicle::CreateBody` 0x30fac9 uses the default b2BodyDef (+0x28 allowSleep 1, +0x29 isSleeping 0, +0x2a / +0x2b 0):
  the body is awake. The port's car never sleeps, because UpdatePhysic applies its forces each step.
- `SpawnPoint::spawn` 0x3067d5 places the car with SetRotation (vt+0x48), then SetPosition (vt+0x40), then
  `PhysicAttributes::Init` 0x3068d2 and GetHeight 0x3068de.
  - `Vehicle::SetPosition` 0x30bc4d runs `LevelObject::SetPosition` 0x316861 (the root's setPosition and its own
    updateAbsolutePosition), then `b2Body::SetXForm` 0x3f0cd9, then ResetBodyPosition, then `b2World::Refilter` of each
    shape.
  - SetXForm ends in `b2BroadPhase::Commit` 0x3f131c, so new pairs reach `b2ContactManager::PairAdded` 0x3f46d9 at once.
- PairAdded asks `ContactFilter::ShouldCollide` 0x31dc7d once. A refused pair becomes `m_nullContact` and is not asked
  again while the proxies overlap; only Refilter or a new proxy asks again.
  - The car's interval in the vertical test is its skin node's `getTransformedBoundingBox` 0x307fc5: the cached
    absolute. Only the scene root walk in Application::_Draw moves that absolute.
  - At the spawn the absolute is still the load pose's: the local box (PorscheBlack z 13.3..142.9 cm, the opening
    Lincoln 21.7..148.2 cm).
  - The other body's interval:
    - a Plane: -999999..placement top outside `insideRetailHeightRectangle`, the placement box inside it;
    - a Jump: the lowest..highest of its four words (a Jump that is being entered is never solid);
    - a PhysicAttributes local cliff (category 0, the car's own group): its strip's Z.

So the original pushes a spawned car out only when the pair was accepted at the spawn, that is when the load-pose box
meets the body's interval. In that case the position solver moves the car straight back along the face's normal and
leaves b2_linearSlop of overlap. The car takes no damage, because the contact's projected speed is 0.

## The retail level (all 182 parked points)

| Point | SpawnPoint | Inside | Interval (cm) | Spawn pair | Result |
| --- | --- | --- | --- | --- | --- |
| 175 | SpawnParkedCar_21 | Jump, 40.1 cm | 761.3..899.5 | refused | stays |
| 182 | SpawnParkedCar_28 | own local cliff, 41.1 cm | -57.5..-4.1 | refused | stays |
| 183 | SpawnParkedCar_29 | own local cliff, 79.2 cm | -58.4..-5.4 | refused | stays |
| 184 | SpawnParkedCar_30 | own local cliff, 32.8 cm | -57.0..-4.2 | refused | stays |
| 185 | SpawnParkedCar_31 | own local cliff, 54.0 cm | -57.3..-4.6 | refused | stays |
| 709 | SpawnParkedCarBH_26 | own local cliff, 3.5 cm | 2501.7..2861.7 | refused | stays |

- The table uses PorscheBlack (metatype 116) at every point.
- Two points, 189 and 2746 (both named SpawnParkedCar_35), are clear at their authored heading.
- The basketball-court lot (182..185) overlaps no Plane. The cars there stand inside their own local cliff strips
  (`RetailHeightController::updateEdges`), so the original keeps them nose-in, and the port does the same.
- Point 175: each frame, `GS3DStuff::updateVisibility` 0x2dd7e1 destroys the bodies the camera does not see and creates the ones
  it sees again (DestroyBody 0x2ddada). A Jump body created again asks ShouldCollide again (b2BroadPhase::CreateProxy commits at
  once), this time with the car's moved box (781..911 cm against 761..899 cm). A parked car's velocity is 0, so the pair is
  accepted. So the car stays inside only until the Jump next leaves and re-enters the view, and is pushed out after that.

# OG-545: PlayerTest +368, the target the player walks to

Every `[PlayerTest, #0x170]` access (`movs rN, #0xb8; lsls rN, #1`, scan over 0x2d0000..0x360000:
`arm/scan_0x170_all.txt`; the hits in Vehicle sound / gear code are Vehicle +368, `gear`, not PlayerTest):

| Function | Access | What |
| --- | --- | --- |
| `PlayerTest::PlayerTest` 0x3037a8 | write 0 | constructor |
| `PlayerTest::initMoveTo` 0x300dc1 | write | +368 = vehicle (`str r1, [r0, r3]; bx lr`) |
| `PlayerTest::onTargetCancelled` 0x301584 | write 0 | after Stop and setTouchScreenInputs(true); then flags240 &= ~0x1000 |
| `PlayerTest::onTargetReached` 0x3017ca / 0x3017e0 | read, write 0 | justStoleCar(+368), +372 = 1, +368 = 0, flags240 &= ~0x1000 |
| `PlayerTest::initDriving` 0x30192c.. | read, write | NULL: +368 = +312 then goBehind(+368); else +368 = 0, +312 = 0 |
| `PlayerTest::Update` 0x3052cc / 0x305340 | read, write 0 | the move-to block: in a cinematic with +377, +368 = 0; else EvNPCVehicle(10, +312) once (flags240 0x1000), then `+312 && !+368->isDead()` (vt+0x54) -> moveTo(+368) / onTargetReached, else onTargetCancelled |
| `Script::executeCommand` 0x33b82e | write 0 | the WaitCheckpoint tail (+368 = 0, +312 = 0, flags240 &= ~0x1000) |
| `Vehicle::~Vehicle` D2 0x3114ee (D0 0x3112a6) | read | == this -> 0x311674: `initMoveTo(0)`, `stopMoving(false)`, flags240 &= 0xffffefff |
| `Vehicle::disable` 0x310ff0 | read, write 0 | == this -> +368 = 0 |
| `Vehicle::OnDespawn` 0x310ef0 | read, write 0 | == this -> +368 = 0 |
| `Vehicle::_processAIFlags` 0x312ce4 | read | `isDrivenByPlayer`: car = +312 ? +312 : +368; car == this && +372 |
| `CopVehicleController::onEvent` 0x341ccc | read | EvNPCVehicle 23: +312 ? +312 : +368 == the car && +372 -> no crew |
| `GS3DStuff::forceDespawn(int)` 0x2dc3e4, `checkForDespawn` 0x2dd2a2 | read | the player-car keep (+368 / +312 / +316) |
| `GS3DStuff::checkVehicleProximity` 0x2dc8d6 | read | +312, else +368: CHudManager::nearCar / notNearCar |

`Script::executeCommand` 0x33bdf2 (`str r2, [r4, r3]` after +360 / +364) stores the third float of a GetPosition copy
into another object, not PlayerTest. `PlayerTest::stopMoving` 0x3019c9: flags240 bit 2 -> setAnim(getSpecificAnimation(
198)), else bit 1 -> setAnim(getSpecificAnimation(212)), (loop 0, force 1, mirror 0, speed 2.0f fast / 1.0f); then
flags240 is read again and becomes (flags240 asr 8) lsl 8 | 1.

So the vehicle host must expose: `playerMoveTarget` (+368 as the Vehicle it names: NULL, the car, or an object that
equals no Vehicle; every reader only compares it with `this`), `playerStopMovingTo` (~Vehicle's three statements) and,
for disable / OnDespawn, the disable host's `playerClearMoveTarget` (+368 = 0).

## OG-594: PlayerTest::moveTo and the move-to block

The original clears an ActorGetIn's +368 in `PlayerTest::Update` 0x3052cc..0x305354: +368 set -> in a cinematic with
+377 -> +368 = 0 (0x305652); else EvNPCVehicle(10, +312) once (flags240 0x1000); +312 set and +368 alive (vt+0x54) ->
`moveTo(*+368)` 0x302361 and, when it returns true, `onTargetReached` (+368 = 0, +372 = 1); otherwise
`onTargetCancelled` 0x301569 (PlayerTest::Stop vt+0xc, setTouchScreenInputs(1), +368 = 0, flags240 &= ~0x1000).

`moveTo` (`build/reviews/OG-594/arm/PlayerTest_moveTo.txt`): GetPosition; both door dummies' absolute positions (+316,
+320); each planar length `(dx*dx + dy*dy) + 0.0f` through `sqrt` in double (the left one narrowed at once, the right one
at its first use); `isDoorClear(false, +184)` then `(true, +184)`. Right door when it is clear and (left farther, or left
blocked); else the left door when clear; else `initDriving(true)` and false. +324 = the door. Within 30 cm (fcmple):
the door's absolute transformation copied, setAnim(getSpecificAnimation(165), 1, 1, 0, 1.0f), and orientTowards(-front
row elements 4..6) is returned. Farther: setAnim(getSpecificAnimation(188), 1, 1, 0, 1.0f), destination = the door's
absolute position, orientTowards(GetPosition - adjustedDestination), facing = GetFront, false.

Port: `RetailPlayer::moveTo`, `onTargetCancelled` and `updateMoveTo` (retail_player.cpp). `RetailPlayerObject::update` runs them.
`retail_player` replays 57 original executions; `world_host_player_frame` (`moveToWorldSession`) runs the body over a loaded car.

In the session the Player answers `moveTo` with `RetailPlayerObject::moveToVehicle`:

- `doorPosition`: ISceneNode::getAbsolutePosition 0x273b3d of +316 / +320 (AbsoluteTransformation elements 12..14).
- `isDoorClear`: RetailVehicle::isDoorClear with the Player's collisionBody (PlayerTest +184).
- `doorFront`: ISceneNode::getAbsoluteTransformation 0x272875 (`adds r0, #0x24`), elements 4..6.
The ISceneNode vtable (0x490830, address point +0x1c) holds 0x272875 at vt+0x38 and 0x273b3d at vt+0xb8, and
functions.tsv has no other getAbsolutePosition / getAbsoluteTransformation. setDestination / adjustedDestination /
stop / setAnim / GetPosition / GetFront are this Player's own Character state, and orientTowards / EvNPCVehicle /
isDead go to the K05 part as before. A NULL +316 / +320 is the original NULL dereference (0x3023a6 / 0x3023b6).
tests/world_host_player_frame.cpp (`moveToWorldSession`) runs the body over a Vehicle loaded through the non-pooled
scene block: the far, near, blocked and no-clear-door cases, and the block's EvNPCVehicle, arrival and dead-car cancel.

# OG-606: Vehicle::Load's +316 / +320 door words

Vehicle::Load 0x30ff41, non-pooled block (s_nodePoolID == 0xff), 0x3101d6..0x3101f8:
- `ldr r0, [r7, #0x10]` (the vehicle's +16 scene), `bl getSceneNodeFromUID` (0x3101de) with the GOT-relative literal
  0x310344 (0xfff6f578 -> 0x41f5c0 "dummy_door_front_left-node"); `str r0, [r7, #0x13c]` (+316) at 0x3101e8.
- The same with 0x31034c (0xfff6f594 -> 0x41f5dc "dummy_door_front_right-node") at 0x3101ee; `str r0, [r7, #0x140]`
  (+320) at 0x3101f8.
- No NULL test: a missing dummy stores NULL.

Vehicle::setupSceneNode 0x309b28 / 0x309b36 reads the same two literal words (0x309cec / 0x309cf4), so pool words
3 / 4 are the same lookups. grabSceneNode copies them into +316 / +320 at 0x3104dc..0x3104ea.

`retailVehicleDoorNodeUid(left)` (retail_vehicle.h) is the one pair of UID strings, and `RetailVehicle::loadDoorNodes(scene)` is the
two statements. `loadUnpooledScene` runs it. A pooled car takes the same words from `grabSceneNode`.

# OG-615: Character::CheckDestination of the player

- PlayerTest::Update 0x304f42..0x304f5a: `isInCinematic`; 0 goes to 0x304f58, else `flags240 & 0x1000` (`lsls r1, r3,
  #0x13; bmi`) goes to 0x304f58 and the rest to 0x305050. 0x304f58: `adds r0, r7, #0x4; bl 0x2f2134`
  (Character::CheckDestination on the Character at PlayerTest +4). 0x305050..0x30505a copies +0x60..+0x68 to
  +0x6c..+0x74 (adjustedDestination = destination; +0x78 untouched).
- Character::CheckDestination 0x2f2134 calls the three-output LevelObject::canGoToPoint 0x317fb4 with Character +0x5c.
  True: +0x74 = 1, adjusted = the destination. False: +0x74 = 0, adjusted = canGoToPoint's output (WORLD_LOAD.md OG-612).
- canGoToPoint 0x31821a..0x318220 reads the PhysicAttributes index at query time: `ldr r3, [r4, #0x18]; ldr r3, [r3];
  adds r3, #1` (r4 = the Character, so PlayerTest +0x1c) against a category-0 shape's group.
- PlayerTest(b2World*) 0x3038ba..0x3038c8: `new PhysicAttributes(1, NULL)` stored at +0x1c, before `b2World::CreateBody`
  (0x303900); 0x303960..0x303966 gives the circle the group `[+0x1c]->[0] + 1` (categoryBits 2 at 0x303956). The player
  has its PhysicAttributes from construction, so CheckDestination never runs without them. Character::initPhysic does
  the same for the NPCs (0x2f4580..0x2f458a; allocation at 0x2f45ea when +0x18 is NULL).

# The order of PlayerTest::Update

The next sections record facts of the original that the port follows. The session runs `RetailPlayerObject::update`, which has one
PlayerTest and one Character word (+0xf0), as the original.

## OG-627, OG-628: PlayerTest +312 is stored by checkVehicleProximity

- GS3DStuff::checkVehicleProximity 0x2dc715 is the frame's +312 store: NULL at 0x2dc8a4, the nearest car with a clear
  door at 0x2dc928. GS3DStuff::update calls it once, at 0x2e0c00, after PlayerTest::Update 0x2e08a4 and the physics loop
  (b2World::Step 0x2e095a), only while +372 is 0 (0x2e0a2a) and the player is not in a vehicle: flags240 0x400 clear
  (0x2e0a1a), or set with the Character getVehicle (vt+0xbc, 0x2e0b98) NULL. The feed's `inVehicle` is that test.
  The .so's other +312 writers are outside that store: PlayerTest::PlayerTest, PlayerTest::initDriving's press branch
  (0x30197c, NULL), Script::executeCommand, ScriptManager::moveObject and Vehicle::disable / OnDespawn / ~Vehicle.
- PlayerTest::Update 0x304ec9 writes no +312: its three +312 accesses (0x304fec, 0x3052fe, 0x305336) are loads, and every
  register-offset word store in it resolves to another field (arm/findings.txt lists them).

- GS3DStuff::update reaches its one GS3DStuff::checkVehicleProximity call (0x2e0c00) this way. 0x2e0a1a..0x2e0a20 tests
  PlayerTest flags240 (+0xf0) bit 0x400. Clear: on to 0x2e0a24. Set: 0x2e0b90 calls vt+0xbc on the Character subobject
  (this + 4) at 0x2e0b98; non-NULL skips the call (0x2e0b9e -> 0x2e0a36), NULL returns to 0x2e0a24. 0x2e0a2a..0x2e0a34
  then tests +372 (0xba << 1): 0 goes to 0x2e0bfa and the call at 0x2e0c00; anything else skips it.
- vt+0xbc is PlayerTest::getVehicle: the secondary (Character-in-PlayerTest) vtable of _ZTV10PlayerTest 0x4aaf30 has its
  address point at 0x4aaf6c (offset-to-top -4 at 0x4aaf64), and 0x4aaf6c + 0xbc = 0x4ab028 holds 0x30121c, the
  non-virtual thunk (`sub r0, r0, #4`, then PlayerTest::getVehicle 0x301231). That getVehicle returns +0xc0 (the vehicle
  word) except in a cinematic with +376 clear and no blocking commands skipped, where it returns NULL
  (RetailPlayer::getVehicle).

## OG-632: PlayerTest::getVehicle at GSFailure, the death test and Script::rewind

- GSFailure::update 0x2e20dd: 0x2e21c4 GetPlayer, 0x2e21c8..0x2e21d0 flags240 (+0xf0) `lsls #0x15` / `bmi` (0x400),
  then 0x2e21d4..0x2e21dc `ldr r2,[r2,#4]; movs r3,#0xbc; adds r0,#4; ldr r3,[r2,r3]; blx r3`: vt+0xbc of the Character
  subobject (this + 4). Non-NULL reaches enterMode(2, PlayerTest::getVehicle(), 0.0f, 0) (0x2e21fa); NULL goes to
  0x2e22f8 (mode 0).
- PlayerTest::Update 0x304ec9's death test: 0x30507c `lsls #0x15` on flags240, set goes to 0x305706..0x30570c, the same
  vt+0xbc call on r6 = this + 4; non-NULL selects die(false) (0x305714), NULL returns to 0x305082 (the +384 test).
- Script::rewind 0x3399f1: 0x339be2 Vehicle::isDead, 0x339c02 PlayerTest vt+0x1c (getVehicle) == the object, 0x339c1a
  flags240 & 0x400 == 0x400, 0x339c1e..0x339c26 the same vt+0xbc call; NULL goes to 0x339bea (Vehicle::disable),
  non-NULL to 0x339c32 (+4 |= 0x400).
- vt+0xbc of the Character-in-PlayerTest vtable is the thunk 0x30121c (`sub r0, r0, #4`) to PlayerTest::getVehicle
  0x301231 : +0xc0, except NULL in a cinematic with +376 (+0x178) clear and no blocking commands skipped.

When the words differ: getVehicle and the plain word disagree only with 0x400 and the vehicle word set while +376 is
clear, in a cinematic without skipped blocking commands. +376 has three writers in the .so (the ctor 0x3037b4,
stopDriving 0x30471a = 0, finishedStopDriving 0x301e74 = 1), stopDriving clears 0x400 with +376, and PlayerTest::Update
calls finishedStopDriving whenever +372 is 0 with +376 clear (which drops the vehicle word). So the state needs
updateCarInteraction case 5 to seat a player whose stopDriving has not been finished (a re-entry started before the next
Update, e.g. right after teleportTo from a seat) and lasts until the next PlayerTest::Update.

## OG-633, OG-636: the hidden-mesh path

- 0x304f92 tests PlayerTest +0xf0 bit 0x800 (`lsls r1, r3, #0x14`). Set, 0x304f98..0x304fbe (the scene / shadow
  node hiding behind +0xc0) and then CControlManager::update 0x304fc2. The +336 store 0x3051c2, the move-to block
  0x3052c8 and the +372 dispatch 0x305354 are on the on-foot path 0x305104 only.
- The bit's only writers are PlayerTest::hideMesh 0x300d85 (`orrs` 0x800) and showMesh 0x301595 (`ands` 0xfffff7ff).
  Their only callers in the .so are startDriving 0x303b26, stopDriving 0x3047cc, FPSCamera::enter 0x333fa6 / exit
  0x3340de and SniperControlHandler::onKeyboardEvent's debug keys 0x32f29c / 0x32f290. Neither address is stored
  anywhere else (only .dynsym / .symtab hold it), so nothing calls them indirectly.
  Two more stores reach the bit, and both zero the whole word, so 0x800 and 0x400 go together:
  PlayerTest::Respawn 0x304a2e (+0xf0 = 0) and
  Character::init 0x2f1728 (Character +0xec = PlayerTest +0xf0 = 0; vt+0x7c, which PlayerTest does not override).
  Every other store to PlayerTest +0xf0 / Character +0xec in the .so keeps bit 0x800.
- startDriving is called only by CControlManager::enterCar (0x32d3ac). enterCar runs only in updateCarInteraction
  case 5 (0x304282). In that case, after enterCar: CControlManager::unlock 0x304288, setAnimation(-1) (vt+0xa0
  0x3042a4), +372 = 0 (0x3042ac), +0xf0 |= 0x400 (0x3042b4), setVehicle, setDriver.
- stopDriving: Vehicle::stopDriving 0x3047ba, CControlManager::lock 0x3047c6, showMesh 0x3047cc, SetPhysicInfo, +0xf0
  &= 0xfffffbff (0x3047ee), then +372 = the state (6; 9 above 18 speed; 7 or 14 from the scripts / Character) at
  0x30480e. finishedStopDriving 0x301df9 writes neither bit (it reads 0x400 at 0x301e2c for exitCar).

So, frame by frame (each PlayerTest::Update one test at 0x304f92):

- Entering: the move-to block's onTargetReached (+372 = 1), then dispatches 1 (Vehicle::openDoor, the open-door clip),
  3 (the enter clip), and the switchAnim states 2 / 4, all with the bit clear. The close-door clip's switchAnim leaves
  5. The next Update dispatches 5 with the bit still clear. Its enterCar sets 0x800 (and the case 0x400). Every later
  Update while seated takes 0x304f98: no dispatch, no move-to block.
- Leaving: the exit press (CDrivingControlHandler, its own touch entry) calls stopDriving, which clears 0x800 and 0x400
  and stores 6 (or 9). The next Update is on foot: dispatch 6 (openDoorFromInside, the exit clip), 8 until the clip
  ends, 7 (finishedStopDriving). The jump-out (9 / 10 / 11) and the thrown-out (14 / 15 / 16) are the same. So every
  seat-in and exit door clip is dispatched with the bit clear. Only the seated frames between case 5 and stopDriving
  skip the dispatch. There +372 is 0 and +376 set (finishedStopDriving left it, stopDriving clears it with 0x400), so
  the skipped dispatch would have done nothing. The move-to block has no target either (onTargetReached cleared +368).

## OG-639: Character::setAnimation refuses while the bit is set

- PlayerTest::hideMesh 0x300d85 stores first (`orrs` 0x800 into +0xf0 at 0x300d8e), then calls the +0xb4 scene node's
  vt+0x50 setVisible(false). showMesh 0x301595 is the same with `ands` 0xfffff7ff (0x30159e) and setVisible(true).
- Character::setAnimation 0x2f1d91 tests the bit first: 0x2f1db4..0x2f1dbc `ldr r3, [r0, #0xec]; lsls r2, r3, #0x14;
  bmi 0x2f1e4a`, and 0x2f1e4a returns 0. The -1 clear (0x2f1dbe -> 0x2f1e74), the repeat test (0x2f1dc6) and the
  deferral all come after it. Character +0xec is PlayerTest +0xf0 (Character sits at PlayerTest +4).
  setNextAnimation 0x2f1f35 has the same test (0x2f1f3a / 0x2f1f3c) before its +0xf4 store (0x2f1f40).
- Every Character::setAnimation on the player is the vtable call: the PlayerTest's Character vtable (address point
  0x4aaf6c) has 0x2f1d91 at vt+0xa0 (0x4ab00c; arm/vt_PlayerTest.txt). updateCarInteraction case 5 (0x304294..0x3042a4),
  PlayerTest::setAnim 0x3018e2, Character::Stop 0x2f1d58, Character::goToIdle 0x2f1d18, Respawn 0x304bbc / 0x304bd0 all
  load +0xa0. The only direct `bl` is Character::Character's 0x2f330c.
- Case 5 runs enterCar 0x304282 (-> startDriving -> hideMesh 0x303b26), unlock 0x304288, then setAnimation(-1) at
  0x3042a4. So that -1 is refused: the clip switchAnim's case 1..4 selected (Vehicle::getSeatedAnimation, 25 for a low
  car, 24 for a high one) stays Character +0x7c while seated. stopDriving's showMesh 0x3047cc clears the bit before
  case 6 / 9 store their exit clips (accepted).
- updateAnim 0x303fe9's only caller is PlayerTest::Update 0x30539a, on the on-foot path (0x304f96 `b 0x305104`). So
  no updateAnim (no Character::updateAnimation, no switchAnim) runs while the bit is set, seated or sniping.

## OG-637: the place of the +336 store

PlayerTest::Update stores +336 at 0x3051c2 (0x30519c..0x3051c2: getRealTime() - +332, __aeabi_ui2f, / 1000.0f). That is after the
reload 0x30510a and the 0x8000 turn, and before the stick moves and the lock block 0x3051f0, whose orientTowards 0x3056d0 reads
it. +332 is stored only on the on-foot path (0x30541c).

# OG-661: ~Vehicle over the Player's own car

Vehicle D2 0x311499 (llvm-objdump --mcpu=arm1136jf-s of the pinned libsanangeles.so), between the target's minimap
removal and DestroyWheels, with the Vehicle whole (scene, bodies, PhysicAttributes):
- 0x3114d6..0x3114e0: `GetPlayer()` non-NULL, then `getVehicle() == this` (vt+0x1c, 0x301231). If equal, 0x311690:
  stopDriving(7, true) 0x304701, setVehicle(0) (vt+0x10), +312 = 0, setLastUsedVehicle(0) 0x301ebd.
- 0x3114e6..0x3114f0: `+368 == this`, read after that block. If equal, 0x311674: initMoveTo(0), stopMoving(false),
  flags240 &= 0xffffefff.

Both are pointer compares: nothing is read through the Player's words before they match. stopDriving then reads the car
through +188: the seat position, the rotation, the PhysicInfo and GetSpeed.

GS3DStuff::tearDown 0x2df419 and GS3DStuff::unload 0x2de919 both reach it through GameObjectManager::Clear 0x314fa0,
while the Player's +188 / +368 still name the car. In tearDown the PlayerTest is deleted later (0x2df4d8..0x2df4e8).

Native: a word is an identity over a weak reference, which expires with the car's last owner, before its destructor runs.
- RetailVehicle::beginDestruction is D2's start, up to and including the Player's block. The world session calls it from
  GameObjectManager's setDestroying, right before the last owner lets go. Nothing runs between it and the destructor, so
  the original's order is kept.
- It compares through RetailVehicleHost::playerVehicleIs and playerMoveTargetIs. The K09 rows compare identities
  (RetailPlayerObject::getVehicleIs, with getVehicle's cinematic NULL, and moveTargetIs). A word
  left dangling by a car that died hidden in a cinematic, as the original leaves it, is only unequal to the next car.
  RetailPlayerObjectWords::object and require still throw for every dead object.
- The destructor runs it for a Vehicle nobody began. If the Player names that Vehicle, the process ends with the reason.
- A host that holds plain pointers (some fixtures) keeps the default rows, which compare them.

Tests: tests/world_host_player_vehicle.cpp `og661` (the seat; +368; both; the seat in one car and +368 on another; an
unrelated car; the cinematic's dangling words; the words inside the destructor) over the production Player, words, K06
and K09 rows. tests/world_session.cpp retailSeatedTeardown (a car destroyed while the world runs, unload, tearDown).

# OG-689: a police officer getting out of his car as an explosion victim

An officer has Character +236 bit 0x10000 from getOutOfVehicle 0x2f4ead (0x2f4ede) until exitVehicle 0x2f6001.

- applyExplosionDamage 0x32f769 has no check before its loop. Each owner takes vt+0x84 applyDamage (0x32f81c). Only a
  category 5 owner goes on: +236 bit 0x10000 (0x32f8ea..0x32f8f0) and vt+0x50 getHealth <= 0 (0x32f8f2..0x32f8fc). A survivor
  has only taken the damage.
- The dead one: +4 &= ~2 (0x32f8fe..0x32f906); with a scene node (+16), the scene's and the shadow's (+176) setVisible(false)
  (0x32f90c..0x32f91e); not the player and Lock's target: Lock::setTarget(NULL) (0x32f920..0x32f93c). Bit 0x10000 is not
  touched.
- His next NPC::Update: Character::Update 0x2f405d calls NPC::die (health <= 0): setAnimation(175), +236 0x2000, the puddle (a
  child of the hidden scene node), recordDeath, the drops, EvNPCDeath. canAnimationBeInterrupted 0x2f148d refuses the exit
  clip and 175 alike, so Character::setAnimation 0x2f1d91 stores 175 as the next clip (0x2f1ee8..0x2f1f04): the exit clip
  plays to its end, hidden, and switchAnimation 0x2f6af1 then takes 175 in place of exitVehicle. The next Character::Update's
  tail (0x2f40e6..0x2f4164), +256 set and the clip none of 13..16: +236 &= ~0x400, resetCollisions, setVehicle(NULL),
  +256 = 0. exitVehicle never runs: no positionAtDoor, no CopController (addAI(npc, 8)), no mobilize: his car stays
  immobilized. Bit 0x10000 goes at the slot's next Character::init (+236 = 0).
- NPC::Update with +4 bit 2 clear returns after the clip's advance (0x2fff2e..0x2fffd2); after the clip the body goes
  (0x2fffe0), then the 5000 ms and the 3000 ms fade, forceDespawn, and SpawnPoint::releaseSpawnObject returns the slot. He
  stays hidden all the time; the next OnSpawn shows the slot's object again.

# OG-546: the doors of a car

- Vehicle::Load 0x31017e..0x3101d4 constructs the animators of the Car record's two door libraries (+768 / +772), stores them at
  +760 / +764 and adds them to the scene root. A NULL one is dereferenced by its drop.
- openDoor 0x313a7d ("car_open_door") and openDoorFromInside 0x3139f9 ("car_exit_car"): the closed word (+1002 / +1003) = 0,
  toggleInterior(true), enableSkinning(true), enableBackfaceCulling(false), setDoorAnim 0x30a52d (clip, scale = the record's
  doorAnimationScale, callback) and sound 122.
- closeDoor 0x30a58d: the transition word and "car_close_door". doorTransitionCallback 0x313955 at the end of a close or exit
  clip: the closed word = 1 and onDoorClosed 0x3138d5: with both doors closed the interior and the skinning go off and the
  culling on; sound 113. An open clip is held at its end.
- Vehicle::Update closes an open door above 10 km/h; OnDespawn 0x310e75 (repair 0x30b9a5) closes both without a sound.

Port: `RetailVehicle` holds the two door animators. The Limo's body skin has 96 vertices without influences; they are nonfinite
once skinned (SKINNING.md "Zero-weight vertices"), so their triangles are not drawn while a door is open.

# OG-703: the seated player

- PlayerTest::startDriving 0x303ab9 calls hideMesh 0x300d85 at 0x303b26 without a test, so the player is drawn in no car he
  drives. An NPC who opens the door shows him (Character::openVehicleDoor 0x2f5046).
- switchAnim 0x303bb9 turns nobody between the entry clip and the close-door clip. UpdateSceneNode 0x302685 keeps the rotation
  (updatePosition(GetRotation())), so it is fixed in the world: when an NPC opens the door of a car that has turned since the
  entry, the player is shown out of line with the seat until stopDriving 0x304701 turns him to the car.

# OG-691: the wheel nodes

`Vehicle::Load` 0x30ffb5 binds the four wheel nodes +676..+688 by UID (`wheel_front_left-node`,
`wheel_front_right-node`, `wheel_back_left-node`, `wheel_back_right-node`; `RetailVehicle::bindSceneNodes`) and turns those
nodes. The mesh hangs below one of them.

Three kinds of model name the mesh node below the wheel node differently:

- `car_ford150.bdae` and `car_ford150_green.bdae`: `wheel_front_*-node1_PIVOT`.
- `car_cooper.bdae` and `car_cooper_green.bdae`: `wheel_*-node_PIVOT`.
- `car_plymouth_flames.bdae`: the right rear wheel is `wheel_back_left-node2`, a second mesh under the left wheel's node.

# OG-710: a driver who has left the car (deviation)

Opening the door of a car could end the retail session with "Character::positionInVehicle 0x2f4a79: Character +188 is NULL".

Vehicle +696 (the driver) and Character +188 (the car) name each other from `Vehicle::setDriver` 0x308e49 and `setVehicle` on.
The original writes +696 in the constructor and in setDriver only, and the two part like this:

1. The Player starts to open the door of a traffic car. `Vehicle::initializeDriver` 0x30a8bd shows its driver, so that he stands
   in list 0 as an object of his own, and the opening is broken off (the Player is hit, or walks away).
2. The driver is despawned by distance on his own (`GameObjectManager::despawn` 0x316579). `NPC::OnDespawn` clears his +188.
   Nobody touches the car's +696.
3. The car is despawned later. `Vehicle::OnDespawn` 0x310e75 stores 0x800000 in +344, so bit 0x800 ("an AI drives it") goes, and
   leaves +696 as it is.
4. `SpawnPoint::spawn` 0x3067d5 takes the car from the pool as a parked one. Without 0x800, initializeDriver does not call
   `resetDriver` 0x30a1fd, which would have made a new driver. It reads +696 and calls `positionInVehicle` 0x2f4a79 for a man
   whose +188 is NULL: a NULL dereference at 0x2f4a8c.

The original has no rescue: under unicorn, initializeDriver with that state faults at 0x2f4a8c, and with 0x800 it does not.

The port lets the word go when the seat ends for good. `retailGameObjectDespawn` releases a despawned Character from every Vehicle
that names him, and a despawned Vehicle from a driver who does not sit in it (`retailDespawnReleaseDrivers`,
world_host_vehicle_driver.h). The readers that dereference the driver as a man in the car read `retailVehicleSeatedDriver`: the
Player, or an NPC whose +188 is this car. A driver who stays in the word without his seat (disabled, or thrown out by a Player who
does not sit yet) is therefore nobody to them, where the original dereferences his NULL +188. The readers that only test the word
keep the original's answer for him. A car whose AI goes on after its driver's despawn then has no driver, like a traffic car whose
door nobody opened: initializeDriver makes one when it needs him.

| Reader of +696 | Original | Port |
| --- | --- | --- |
| `Vehicle::initializeDriver` | 0x30a8d6, 0x30a8e4 | releases an absent driver first, after resetDriver's step |
| `Character::getInVehicle`, `throwOutDriver`, `openVehicleDoor`, `exitVehicle` | 0x2f3954, 0x2f4d16, 0x2f5038, 0x2f6184 | the seated driver; the tests "is it I" (0x2f4f4a, 0x2f6030) read the word |
| `NPC::Update`, `NPC::attackTarget` (is the target car driven?) | 0x3004d0, 0x2ff996 | the word |
| `ScriptManager` relocating the last used car | 0x33f2d6 | the word |
| `Character::show`, `switchMoveAnimation`, `LevelObject::canSeeLevelObject` | 0x2f473c, 0x2f66a0, 0x2f6968, 0x317760 | the word: they compare it |
| `PlayerTest::updateCarInteraction` 12, `switchAnim` 1 to 4 and 22 / 23 | 0x3040a8, 0x303c7e, 0x303cee | the word; the door's step has run initializeDriver just before, and a despawn in between clears it |
| `VehicleController` state 11, `CopVehicleController::onEvent` | 0x3426f2, 0x341bde | the word: they compare it, or remove the man |
| `Vehicle::disable`, `~Vehicle`, contacts | 0x311082, 0x3114e0, 0x320922, 0x320940 | the word, for the Player only (OG-661, OG-693) |
| `Vehicle` sounds, stopDriving, applyDamage, UpdatePhysic, stepPhysic, shoot | 0x3090f4, 0x309194, 0x30a2fc, 0x30f19a, 0x30f5b8, 0x311bd6, 0x310936, 0x310bd8 | the word, for the Player only |
| `COnFootControlHandler::onKeyboardEvent` (debug keys) | 0x32eb5a to 0x32ec78 | not ported |

Tests: tests/world_host_npc.cpp (`absentDriver`, the driver despawned before and after the car, a pooled car, and the door of a car
whose driver is absent) and tests/world_host_npc_combat_binding.cpp (an absent driver is nobody to throw out).

## What a collision costs a car (OG-756)

The port and the original agree. `ContactListener::Add` 0x320351 calls `Vehicle::collision` 0x313385 for each car of a new
contact, whatever is on the other side: a wall (type -1), a prop, another car (3), an NPC (5) or the player on foot (8).
A contact that only persists costs nothing.

1. The impact is the contact's relative velocity along its normal, so a car that slides along a wall is hardly hit.
2. Its length / 1000 * 3600 is the impact in km/h (+128). At 10 km/h or less nothing more happens.
3. `amount` = damage factor (Structs::Car +208, 0.2 to 0.4 in the cars met so far) * km/h / 100.
4. Except against people, `amount` is added to the front or rear deformation weight (at most 1), and
   `int(amount * 90)` is taken from the health. Against people both are 0.
5. A car whose four wheels are on the ground gets a kick on its springs. Above 10 km/h there is a sound, heard only for the
   player's car or when the player is hit.

There is no exception for mission cars, for scripts or for the invulnerable player: those belong to `Vehicle::applyDamage`
0x30a2e1 (shots and explosions). The health falls below 0 too. The stages that follow (glass and smoke below 0.3 of the
health, fire and the explosion 5 seconds after 0) are `Vehicle::Update`'s, OG-109.

An ordinary car (500 health, factor 0.2) loses 9 at 50 km/h and 18 at 100 km/h, so it takes many hits to destroy one.

The automated runs of script 86 (drive badly) showed 500 health all the time because of the check itself:
`ScriptCheck::keepMissionObjects` (session_script_checks.cpp) refills a car that `ProtectCar` (70) names every 10 frames, so
that traffic cannot fail the mission. Without the refill the same run goes from 500 to 374. The script does not depend on
it: opcode 86 takes 5 of its 1000 points for each health lost between two updates, and a health that goes up costs nothing.
MISSIONS.md "OG-748" says what the refill leaves unproven.

`retail_vehicle_test` replays 360 contacts that the original ran through both functions in one piece
(`tests/retail_vehicle_og756_original.inc`, written by `port/build/reviews/OG-756/arm/og756_chain.py`), and drives a car into
a wall through Box2D: each contact costs exactly the formula, and standing at the wall costs nothing.

More rows (`tests/retail_vehicle_og756_review_original.inc`, written by
`port/build/reviews/OG-756/review/arm/review_oracle.py`), all from the original's code in unicorn:

- 280 contacts with both cars of a car-to-car contact, speeds around the limits 10, 30 and 60 km/h, both orders of the bodies,
  sensors, and people who are hit for the first time (`hitByCar`, its direction, the target and the control lock);
- `Vehicle::applyDamage`: it takes health only if +4 bit 2 is set (nobody drives the car) or if the driver is the player;
- `Vehicle::Update` up to `CheckDestination`: smoke, fire, the 5 seconds, the explosion, and the wreck that fades in 3 seconds
  if the car has no name.

A last case drives a car into a wall until it is a wreck: 36 collisions, smoke at 139 of 500, fire at 0, the explosion after
5 seconds of fire, and nothing but contacts takes health from it. `retail_physics_test` compares 700 random pairs with
`ContactFilter::ShouldCollide` 0x31dc7d.

## The wreck of a car that was never repaired (OG-536, deviation)

The fade timer (+960) of a wreck without a name counts up in `Vehicle::Update` 0x313b01. The wreck fades from 0 to 3000 and is then
gone. `repair` 0x30b9a5 (also called by `enable`, `disable` and `OnDespawn`) and `OnDespawn` 0x310e75 store -5000, so such a wreck
lies for 5 seconds first. The Android constructor 0x30a955 does not store the word, and `OnSpawn` 0x30bbbd does not call `repair`.
A traffic car in its first life therefore fades from whatever its memory held. The port cannot copy that.

The port starts at -5000. It is the only value the game ever stores there, and the constructor of the iPad version stores it too.
Every wreck without a name now lies for 5 seconds and fades in 3. `--car-damage-smoke-test` shoots a car in its first life and
checks both times.

## Other places in the original's code

- `Vehicle::CreateBody` 0x30fac9: the chassis is a box of half width MaxX / 100 between MinY + MaxX and MaxY - MaxX of the
  model's bounding box (0x30fb62..0x30fc0a), with a circle at each end.
- +511 bit 0 (set by a collision, not for the player's car): `UpdatePhysic` skips the drive (0x30decc) and damps the wheel bodies (0x30eefc..)
  until the motion is below 0.001, then Stop and +511 = 0 (0x30efe6..0x30eff2). `Vehicle::Update` sets a speed below 0.1 to
  0 (0x314080..0x3140b6), but not while the bit is set.
- `Vehicle::Update` applies +984 and +988, the axes of the driving keys, again in every frame (0x313dc8, 0x313de2).
- `Vehicle::Load` chooses the shadow block at 0x3100f2 by the pool id in the metatype's table (`!= 0xff`).
- `EvPlayer` 22 with the value 4 (a rammed police car): `WantedLevelManager::onEvent` 0x343141 jumps by the table 0x432a58 to
  0x343266, which sets the wanted level to 1 when it is 0.
- `WaitEscape` asks `Vehicle::isDead` (0x33be1c..0x33be28) before the distance: a wrecked car ends the wait at once (0x33a1f4).
- `PlayerTest::Update` stores +336 = delta / 1000 at 0x304fa8. `updateAnim` calls `switchAnim` at 0x30405a, and `updateAnim` runs only on
  the path on foot (0x30539a). `handleEnterCarPressed` 0x32e5d9 calls `initDriving(true)` at 0x32e5e2.
- `GS3DStuff::updateVisibility` reads `CameraManager::getCamera()` at 0x2dd82a..0x2dd83c.
