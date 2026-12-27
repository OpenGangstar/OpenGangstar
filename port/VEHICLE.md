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
  OG-356: `explode` is `retailExplodeStageVehicle` (retail_vehicle_explosion.h) over the vehicle itself,
  the driver the CityRender mission car (vulkan.cpp `CityMissionCarExplosion`) also runs: RetailVehicle
  is the `RetailStageExplodeHost` (+900 gate `exploding`, every callee owned, `call` runs one of the
  eleven callees in call-site order: stage, highlight344, effects, applyExplosionDamage, stopDriving,
  raiseVehicleDestroyed, stopSiren, cleanupTargetDetection, exploded (+421), hideHighlight,
  recordDestroyedVehicle) and the `RetailVehicleExplosionStage::Host` (`immobilize`, `hideWheels`) of
  the one static `RetailVehicleExplosionStage::postExplosion`.
  OG-424: the CityRender mission car now owns every callee on its timer path: its Vehicle +344
  (`CityMissionCarExplosion::flags344`, Vehicle(int)'s 0x800000; bits 16 / 27 / 14 have no writer on
  that car), `applyExplosionDamage` through `retailCityApplyExplosionDamage`
  (retail_mission_car_explosion.h: the CityRender LevelObjects as victims, a scratch
  PhysicAttributes::s_world for the query) and EvVehicleDestroyed, whose one receiver (AIManager)
  holds no controller of a CityPlayback car. MISSIONS.md "OG-424".
  OG-426: with the player in the car the timer's explode runs the effects' driver death (health = 0, then
  PlayerTest::getVehicle 0x301231 == this -> PlayerTest +0xe0 = 0, 0x3131e2..0x313346; `cityPlayerVehicleIsPlaybackCar`)
  and PlayerTest::applyDamage's seated branch for the body where the player got in: the car's own
  `applyDamage` 0x30a2e1 (`CityVehiclePose::applyDamage`, health below the effects' 0, before stopDriving) and
  AchievementManager::recordDamage (stat 18). The death fails the mission in any script. MISSIONS.md "OG-426".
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

Already answered by other parts: `timeline`, `startExplosionAnimation`, `removeExplosionAnimation` (K08
`RetailWorldVehicleScene`, OG-193 / OG-246) and `playSound` (K12 `RetailWorldSound::vehiclePlaySound`,
OG-199). Still explicit throws naming the original: the door rows (`setDoorSoundSuppression` +904,
`isDoorOpened` 0x307e59, `doorInTransition` +1004 / +1005, `closeDoor` 0x30a58d with setDoorAnim 0x30a52d
and doorTransitionCallback 0x313955: the door state's writers openDoor 0x313a7d / openDoorFromInside
0x3139f9 / Vehicle(int) 0x30a955 are unported), `setBodyTexture` (no native material texture setter),
`loadScene` / `finishLoadScene` / `removeShadow` (the non-pooled Load 0x30ff41 block) and
`characterLastHitVehicles` / `playerLastHitVehicle` (Character +196, the K23 contact record; OG-200).

`RetailHeightController::initializeSelected` is no longer a second copy of `init`: both are the private
`selectTriangle` (validate, s_heightmap node, triangle, translated vertices, normal, cache,
UpdateEdgesCollisions(slot)); `initializeSelected` also sets changed (+0x3c), `init` does not.

Evidence: `port/build/reviews/OG-197/cont/og197_cont_oracle.py` (unicorn over the retail library, OG-108
framework) -> `tests/world_host_vehicle_lights_original.inc`: `_resetLights` 5 cases, selectLights 6,
lightsOff 3, siren 5, enableSkinning 3, the 0x30e948 test 7 and the light mount stretch 4.
`world_host_vehicle_physics_test` compares the mount positions bit for bit and checks the rows' NULL /
open behaviour; `retail_world_session_assets` enables two retail Vehicles (both complete enable:
`_resetLights`, the K08 edges, CreateBody; Vehicle::clean then returns the K45 registry to empty), applies the K09 methods to one and the matching original call stream to the
other's car_light_00 / car_light_01 / cop_lights pools (selectLights 3 / 1, lightsOff, siren on twice,
off, `_resetLights`: 268 original event words) and requires identical visibility, material type / flag
words and timeline time / scale / loop; then enableSkinning on the retail +324 skin and setLightMounts
on the retail dummy_light nodes.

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
slot, the application video driver's textures and the CHudManager MiniMap; the K12 and texture-filter
callees are `RetailWorldSessionOwners::vehicleSceneSound` / `vehicleTextureFiltering`. The rig facades
of `tests/world_session.cpp` / `tests/world_host_player.cpp` forward the K08 rows to it; the retail step-5
setupSceneNode / Load reaches (constructAnimator, animatorTimeline, texture, rootRecord,
sceneOperations, gameFactory, carSoundCallbacks) are production.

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

Fix found by the oracle: `PhysicAttributes(int, b2Body*)` 0x31b29d runs `PhysicInfo()` -> `Reset(0)`
0x319cd5 on every slot, which stores onGround = wasOnGround = 1. The native constructor used to clear both
flags on slots >= 1 (that is `ResetPhysicInfo`, `reset()`), so a Vehicle's wheel slots had
wasOnGround = 0 after CreateBody's `SetIsOnGround(1..4, true)` and their first GetHeight would rebuild
their cliff bodies (`UpdateEdgesCollisions`), which the original does not. `RetailHeightController` now
leaves every slot 1 / 1. No production controller had more than one slot before.

## Jump surfaces

ContactFilter::ShouldCollide's jump branch calls `owner->+24->SetCurrentJumpShape(shape)` 0x31ccf1. The
session's filter handler first asks `RetailWorldVehicleAttributes::setCurrentJumpShape(owner, shape)`:
the live Vehicle PhysicAttributes are registered by their owner identity (unregistered by their
destructor), so a Vehicle's surface lands in its own `RetailJumpController` and `isPositionOnJump`,
`jumpFlags` and GetHeight read it. Any other owner goes to the borrowed
`RetailWorldSessionOwners::jumpShape` (no other production actor owns a jump controller).

## GS3DStuff::update's vehicle vector

`RetailWorldEligibleVehicles` is the function-local `std::vector<Vehicle*>` of GS3DStuff::update (.bss
0x4b6a80): `clear()` (0x2e085c), `append(vehicle)` (the s_type == 3 push_back at 0x2e0b5c of the
GameObjectManager pass), and the `RetailWorldVehicles` of `RetailWorldUpdate::advance`:
`updateFrame` = vt+0x6c `Update(int)` (0x2e08f0), `updatePhysics` = `UpdatePhysic(float)` 0x30d6c9
(0x2e093c), `synchronizePhysics` = `stepPhysic()` 0x3116dd (0x2e0976). Entries are the GameObjectManager's
shared identities; a Vehicle no shared owner holds is rejected, and a destroyed entry throws at its next use
(the original pointer would dangle). The pass that fills it (GetFirst(0), checkForDespawn 0x2dd0c1, the
scene node and vt+0x48 tests) belongs to the unported rest of GS3DStuff::update.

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

## Remaining

The retail load does not reach CreateBody: GSLoading still stops at step 9 (since OG-246: WeaponManager::init's\r
CColladaDatabase::constructNode("./gun_rpg.bdae", ...) 0x2971c9), and
a retail Vehicle's `enable` -> `grabSceneNode` 0x310499 passes its GS3DStuff::SetMaterialType 0x2dc0a5
calls (OG-234), the K09 `_resetLights` 0x30805d (OG-197 continuation), the K08 `addPooledChild`
edges (OG-248), CreateBody and the K09 enableSkinning / backface culling / interior tail: when driven
directly (retail_world_session_assets) it completes. The rest of GS3DStuff::update (the GameObjectManager pass,
the shared `RetailWorldStepState`, the timestamp commit) has no production caller yet. Character
PhysicAttributes still have no jump controller (the borrowed `jumpShape`).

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
| `canSeeLevelObject` | the K21 owner's `RetailWorldAiSight` dependency (LevelObject::canSeeLevelObject 0x317381; PhysicAttributes::IntersectSegmentWithHeightMap 0x31da29 is unported) |
| `objectSpeed` | vt+0x58: `RetailVehicle::getSpeedKmh` for a Vehicle (Vehicle::GetSpeed 0x307ba5, the only override in the LevelObject vtables, the PlayerTest secondary one included), 0.0f otherwise (LevelObject::GetSpeed 0x2f1431) |
| `randomizerRand` | the application `RetailIrrlichtRandomizer::rand` (0x1e07ed) |
| `playerUnknown312` / `playerUnknown372` | the K21 `RetailWorldAiWorld` rows of the same PlayerTest words (+312 through the K04 vehicleObject and the seat view; +372 `RetailPlayer::carState`) |

`RetailPlayerObject` gains `statDistanceDriven` / `statDriftDistance` / `statJumpDistance` (+472 / +476 /
+480). PlayerTest(b2World*) 0x303834..0x303844 stores 0 in them and no other original function reads or
writes them (a scan of every `movs rN, #0xec / #0xee / #0xf0; lsls rN, rN, #1` offset in the text).
vulkan.cpp's `CityRender` jump distance (`jumpDistanceCm` / `longestJumpMeters`) is a second owner that
OG-151 deletes.

ScriptManager +0x60 has a second, hook-era decrementer: `RetailScriptExecution::pollTaggedKills`
(retail_mission.cpp), run at the start of every `RetailScriptExecution::tick` / `execute`, which calls
`RetailScriptVm::taggedKilled` once for each `taggedTargets` name its `RetailMissionHooks::actorKilled`
reports dead. The two cannot both fire today: no production `RetailVehicleHost` / `RetailNpcHost` forwards
to K10 / K29 yet (only the test rigs), and vulkan.cpp ticks its own local `RetailScriptExecution` objects,
never the session host's `scriptExecution` (RetailSessionHost only freezes / unlocks it). OG-151 must not
combine them: once the session's ScriptManager is ticked with `actorKilled` hooks AND a production facade
forwards Vehicle::Update 0x314734 / NPC::die to `taggedKilled`, one tagged death decrements +0x60 twice.
The native path (the Vehicle / NPC tag bit, `tagForKill(false)` + `taggedKilled`) is the faithful one;
`pollTaggedKills` / `taggedTargets` must then be deleted (or the session tick given no `actorKilled`).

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

# The CityRender player car through the original Vehicle (OG-425, OG-428)

Before OG-425 the default Play path (CityRender, switch off) drove its car with `CityPlayback::drive`'s native
scaffold: a yaw rate, a speed integrator over the decoded drive words, `CityVehiclePose::shiftGears` and
`applyWallImpact` against `CityTerrain::walls`. The scaffold is gone. The car is now a `RetailVehicle`, the
same port the retail session runs (sections above), and `city_vehicle_physics.{h,cpp}` binds it to CityRender.
There is one vehicle physics implementation.

## The original model

All addresses are in `libsanangeles.so` (sha256 b322b642…86ea8a). The ARM checks used
`llvm-objdump --mcpu=arm1136jf-s` (`build/reviews/OG-425/scripts/arm_dump.sh`, dumps in `logs/`).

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
  bodies in the original either. The default path still uses them as `CityTerrain::walls`, for walking only.

## The port

- `CityVehiclePhysics` (one per `CityVehiclePose`):
  - `Vehicle(int)` plus `Vehicle::Load` of the actor's Structs::Car record (objectType 3) over the actor's
    model and skins, built with CCarFactory node classes.
  - CreateBody in the CityTerrain heightmap context's `PhysicAttributes::s_world`. `InitWorld` 0x31a951 runs
    with the game's ContactListener and ContactFilter.
  - `advance` applies the input as `CDrivingControlHandler` does, then:
    - `CityVehicleWorld::updateActive`;
    - `RetailWorldUpdate::advance` (Update, then the fixed UpdatePhysic / Step / stepPhysic loop);
    - `step`, then the trail manager update.
  - It reads the pose back: position, yaw = the chassis angle, speed signed by `getVelDirec`, the gear, the
    health, the steering angle, airborne.
- `CityPlayback::stepVehiclePhysics` (city_view.cpp) creates the Vehicle at the car's first frame. It then
  reconciles other owners' writes to the pose:
  - a moved pose is a teleport (SetRotation / SetPosition / Stop / PhysicAttributes::Init);
  - a speed set to 0 is `Vehicle::Stop` 0x309ead;
  - a health or deformation change is another owner's damage or repair;
  - any other speed write throws, because the original has no speed setter.
- The statistics callees (distance, drift, jump, km, speed, damage) go to the playback words. vulkan.cpp
  passes the finished drifts to `AchievementManager::recordDrift`.
- `retailVehicleGearCount` / `retailVehicleGearAcceleration` / `retailVehicleGearShiftKmh` expose the
  captured gear-profile words to the tests.
- Removed scaffold: `CityVehiclePose::shiftGears`, `applyWallImpact`, `onRamp`, `verticalSpeed` and
  `collisionDamageScale`. The pose's `v6EngineRpm` and `updateLights` stay.

Host callees are bound only where CityRender owns the state. Anything else throws `logic_error`
("OG-425: … is not reached …"); the default path never reaches those callees.
- Sounds go through `RetailAudio` (null: no device, nothing plays).
- `lrand48` is the application stream.
- The material types (water, cliff, death water) are the heightmap's nav_mesh_arrays.bin buffers, as
  `PhysicAttributes::LoadArrays` leaves them (retail: road 1, sidewalk 0, park 5, building 2, intersection 4,
  cliff 3, water 6, death water 7), not the pre-LoadArrays .data image (the review found park treated as cliff).
- `killPlayer` (death water, explosion effects) sets the playback's player health to 0, and
  `recordDestroyedVehicle` reaches `AchievementManager::recordDestroyedVehicle` through the renderer. The city's
  79 death-water triangles border its water and cliff triangles, so a car can reach them. OG-434: the pose
  carries the Vehicle's +901 (`CityVehiclePose::explosionFinished`), so updateExplosion no longer explodes the
  finished car 5000 ms later (see "OG-435" below).
- `realTime` is the playback clock.
- The doors come from the Vehicle's own words.
- `hasLightMounts` is false and there is no timeline. `constructAnimator` returns NULL (loadExplosion
  accepts it).
- The radio and car-sound hooks are documented no-ops: CityRender's own radio and V6 engine own those.
- `~Vehicle`'s EvVehicleDestroyed has no CityRender listener. `playerMoveTarget` is NULL, because CityRender's
  PlayerTest names the car by its object word. OG-545 ("OG-545" below) lists the +368 readers and writers, ports the
  retail side of the binding (`RetailPlayer::initMoveTo` / `stopMoving` / `stopMovingTo`) and gives the CityRender
  wiring as a follow-up.

Deviations (documented, not fabricated):
- The car loads unpooled: the record's +4 & 0x200 is cleared, because the default path has no scene pools.
- The car loads enabled. CityRender holds a pose only for a car its scripts enabled (Enable
  0x33b490 / OnSpawn). Vehicle::enable's repair and shadow belong to the pose. OG-464: +4 |= 3, the bits
  LevelObject::enable 0x316f55 sets (0x316f78), so Load's step 5 shows the scene root as enable does (before OG-464
  +4 |= 1 left the root hidden; see "OG-464" below).
- There is no visibility octree for static bodies. A CollisionBodyDef has bodies while the box of its bodies'
  polygons (world space) meets the 9000 cm square around the car (the camera far plane, GS3DStuff::load), tested
  each frame before the physics loop. The original keeps only the definitions in the camera's view, so behind the
  camera the port holds bodies the original does not. (Review: the box first held only the body positions, but
  the largest Plane reaches 98 m from its body, beyond the square.) Creating all 1455 Plane and 11 Jump
  bodies at once overflows Box2D's 1024 broad-phase proxies, which throws.
- The steering angle the pose shows is the revolute joint angle wrapped to (−180°, 180°]. SetXForm writes an
  atan2 angle while the chassis keeps SetRotation's, so the two can differ by a full turn.

## Behaviour now (all of it the original's)

- At rest the wheels steer to the full angle (Lincoln: 45° × 1.25 = 56.25°) and the car stays put.
- An analog amount follows the 1.618 power curve. The angle falls with speed to (1 − 0.5) of full at top speed.
- Forwards, the path bends towards the control. In reverse, the path (rear first) still bends towards the
  control and the nose swings the other way, as front wheels push it. The wheels always lean to the control's
  side. The OG-421 sign is kept: a right control still turns the steered body clockwise.
- The Lincoln reaches 130 km/h in gear 5. It brakes at reverseForce. S reverses only after the 200 ms stop
  latch.
- The car collides with the Plane and Jump bodies around it. `CityTerrain::walls` no longer stop the car.

OG-419 (Box2D depenetration of a car that spawns inside the collision) is covered under "OG-419" below. The car is a
Box2D body against Box2D static bodies with the original position correction, and no CityRender code pushes it out of walls.

## OG-428: pickup rams

`tests/city_vehicle_steering.cpp` rams a static Plane at full speed. The loss matches
`(int)(damageFactor × impactKmh / 100 × 90)`:
- The Lincoln at 130.07 km/h loses 35 of 500 health (damageFactor 0.3): 15 rams.
- aPickup_00 at 135.12 km/h loses 24 of 500 (damageFactor 0.2): 21 rams.

The original formula gives the same 24, so 21 full-speed rams wreck the pickup.

In the cp36 step:
- The 22 m run from rest hits at 61.6 km/h and loses 10.
- The short run-ups after backing off hit at 20–25 km/h and lose 3–4 each, which would be some 125–170 rams
  from 500 health.

The scaffold took about 90 rams of 5 at that wall.

## Evidence

`city_vehicle_steering_test --assets` (ctest `city_vehicle_steering_assets`) runs on the retail opening car (the
Lincoln) and on a flat synthetic heightmap. Every expected value comes from the record's tuning and the gear
profiles:
- turn at rest (±1, 0.5);
- the steering curve at six speeds;
- one first-gear frame's gain (forwardForce × lerp(f0, f1) × 2 / the bodies' mass per step, 2 %);
- the top speed and the last gear;
- the inert brake at top speed;
- a full brake frame below it (reverseForce × 2 / mass per step, 3 %);
- the full-speed ram for the Lincoln and the pickup;
- the OG-421 controls (10 controls × 5 headings: the path's turn and the wheels' lean).

`city_collision_test --vehicles` (ctest `city_collision_vehicles`) runs the door-sound and vehicle-camera
fixtures on the same car.

# Every CityRender car in the player car's world (OG-435, OG-434)

Before OG-435 only the CityPlayback car had a Vehicle. The race rival, the Cooper's car and the SpawnPoint traffic
and parked cars were CityRender poses with no body, so the player's car drove through them.

## The original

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
- OG-472: character bodies. The +511 |= 2 path needs a contact between a CityVehicleWorld car and a body whose
  Box2DUserInfo owner is category 5 (NPC) or 8 (the player). The CityVehicleWorld has none, so the path does not
  run in the city. Adding them was evaluated and not done, because it is not local and it moves pins:
  - The bodies would have to persist. The original creates them once: `Character::initPhysic` 0x2f4465 (a
    0.5 m circle, filter category 2 for the player and 4 otherwise) and the `PlayerTest` ctor 0x303701 (both call
    `b2World::CreateBody` 0x3ffd3d). `meleeRayWorld` (city_view.cpp) builds the same bodies only for one ray and
    destroys them afterwards. CityPlayback keeps no Character body between frames, and the player's
    PhysicAttributes (`CityPlayerPhysicAttributes`) has no supplied body.
  - Pedestrians are not NPC objects: CityPedestrianWalk (OG-345) stands in, and their addAI(npc, 0) controllers
    (0x306966) are not ported. Only the fight NPCs and the player are Characters in the CityRender path.
  - `RetailContactListener::Add` (retail_contacts.cpp) runs `characterVehicle` for a car / character pair, which
    needs host methods the vehicle world leaves unreachable (city_vehicle_physics.cpp `Impl`): `npc`, `character`
    (lastHitVehicle, playerWord372), `front`, `right`, `speed`, `dying`, `health`, `setTarget`,
    `lockPlayerControls`, `hitByCar` (NPC / PlayerTest), and `playerOnObjectKilled`. `Persist` / `Result` also
    call `retargetNpc`, which needs `npc`, `destination`, `setDestination` and `runToLocationBase`.
  - Each such contact runs `Vehicle::collision` on the car. Box2D pushes the car apart from the body. The +511
    word and recordDamage change, and above 10 km/h lrand48 is drawn for the impact sound (0x313544 / 0x313578).
    That draw moves the application lrand48 stream, which is pinned in the matrix (cp31 lrand48). The player's
    body would also touch the CityPlayback car at every door entry and exit.
  - So this needs: persistent Character bodies kept in step with the CityPlayback pose and the fight NPCs, every
    contact-host method above, and evidence of the original draw order for the matrix cases whose car meets a
    character.
- +511 bit 0 makes `UpdatePhysic` skip the drive (0x30decc) and damp the wheel bodies (0x30eefc..) until the
  motion is below 0.001, then Stop and +511 = 0 (0x30efe6..0x30eff2). `Vehicle::Update` skips its speed < 0.1
  zeroing while the bit is set. VehicleController::onEvent has no collision event: the AI car just loses its
  drive until the Stop.
- OG-434: `Vehicle::Update` 0x313b01's death water (a MATERIAL_TYPE_DEATH_WATER slot with all four wheels in
  contact) sets health 0, +901 explosionFinished and +421 (with killPlayer, stopDriving, Stop,
  EvVehicleDestroyed, recordDestroyedVehicle). Every later frame takes the finished branch (fade only for an
  unnamed car; glass / light timelines reset; fire sound 119 stopped): the car never reaches the 5000 ms dead
  timer and never explodes. `RetailVehicle::update` already matched; CityRender's pose did not.

## The port

- `CityVehicleWorld` (city_vehicle_physics.cpp) holds every `CityVehiclePhysics` of its world in creation order,
  one `RetailWorldUpdate` and the world clock. The constructor no longer refuses a second car.
- The CityPlayback car's `advance` runs the world's frame: its input, the static bodies around it, then
  Update / the fixed UpdatePhysic–Step–stepPhysic loop / step / trails over every car, as GS3DStuff::update's
  eligible vector. Every car reaches the frame's lrand48 stream, SoundManager and statistics.
- The contact host resolves any car's owner: `vehicle`, `collision`, `jumpShape` and the dead / metatype reads.
  `playerVehicle` / `playerOwner` come from the driving car. `raisePlayerEvent4` reaches
  `CityPlayback::playerEvent`, which vulkan.cpp binds to `city.wanted.onEvent({22, 4, 0})` (empty: it throws).
- `CityVehicleBody` (city_view.h) is the Vehicle of a car that is not the CityPlayback car. `attach` loads it in
  the terrain's world (static bodies first, Vehicle::Load enabled, the record's health), `moverFrame` / `follow`
  run the adapter below, `frame` reads the pose.
  - SpawnPoint cars (`SpawnPose::body`): attached at their first `updateCitySpawns` frame. Traffic (group 3)
    follows CityAmbientDrive; parked (group 11) is the Vehicle alone. Despawn destroys it with the slot.
  - A parked car the player enters (`bindCitySpawnPlaybackCar`) hands its Vehicle to the CityPlayback car (same
    Vehicle, health and damage words). Switching to another parked car hands the old one back to its slot.
  - The race rival (`CityRace::rivalBody`) and the Cooper's car (`CityRender::locoCooperBody`): since OG-441 the
    original vehicle AI drives them (below, "OG-441"); before it they followed the race path / `pursueCityVehicle`.
- OG-434: `CityVehicleFrame::explosionFinished` carries +901. `stepVehiclePhysics` copies it into
  `CityVehiclePose::explosionFinished`; `updateExplosion` returns for it and `damageEffect` shows nothing.
  bindRetailScriptWorld's `vehicleExplosionFinished` (WaitKilled) reads it, and `vehicleExploding` treats it as
  +421.

### The follower adapter (deviation)

In the original the traffic cars, the rival and the Cooper are driven by the vehicle AI (accelerate / turn on
their own Vehicle). Since OG-441 the rival and the Cooper are (below); the traffic cars still follow
CityAmbientDrive through this adapter. `CityVehiclePhysics::follow` keeps those movers and gives the Vehicle the motion:
- Each frame, after the mover, SetRotation / SetPosition place the Vehicle at the mover's pose (no Stop, so
  Vehicle::Update's speed is the car's), PhysicAttributes::Init runs when the ground triangle changed, and the
  chassis and wheel bodies get the mover's velocity over the frame as one rigid motion (v + ω × r). The world's
  next frame steps them with the other cars, so contacts see a moving car and Vehicle::collision gets its real
  relative speed.
- The follower holds `accelerate(0)`: the AI's drive state (VehicleController keeps its car accelerating) with no
  force, the mover supplying the motion. Coasting, Vehicle::Update's speed < 0.1 rest (0x314080..0x3140b6, reading
  the last stepPhysic's motion) would zero the bodies' velocity before every step.
- After the world's frame a follower is held when:
  - +511 bit 0 is set (Vehicle::collision above 10 km/h on a non-player car): the Vehicle brakes alone through
    UpdatePhysic's stop-drag, as the original's AI car loses its drive;
  - it is dead;
  - its hull touches a Vehicle that is not a following car (the player's car, a parked or held car), by Box2D's
    narrow phase at the current transforms. This stands in for the AI's obstacle braking: a mover must not push
    the car through another.
- A held car is not placed. The caller's pose takes the Vehicle's. When the hold ends the mover starts from the
  Vehicle's pose (a traffic car picks its way again), and the velocity restarts from zero.

Differences that follow from it (documented, not fabricated):
- A later contact's Vehicle::collision clears +511 first (0x3133b0), as in the original, so the bit rarely
  survives a multi-point ram; the touch rule is what holds most rammed cars.
- A touch below 10 km/h does no damage (the original's rule) but still holds the follower while it touches.
- No AI: flags344 0x800 stays clear, so the sensor horn and the AI's own reaction never run. The cop metatype's
  EvPlayer 4 is raised.
- A follower that hits a static Plane above 10 km/h is marked and held like any other car.
- A spawn car destroyed by rams (health 0) is held and stays where it stopped: CityRender has no explosion for a
  SpawnPoint car (open; the player's car and the mission car keep theirs).
- ~~A SpawnPoint car that stops being the CityPlayback car because a mission car was bound gets a new Vehicle.~~ It
  goes back to its slot with its Vehicle (OG-441); a level car is kept by name (OG-579, MISSIONS.md).
- `~Vehicle` (CityVehicleBody reset) stands in for OnDespawn / disable's clean: both destroy the bodies.
- Pedestrians are not bodies of this world (out of scope). In the original an NPC has its own PhysicAttributes
  body (Character::cleanPhysic 0x2f2fe1 destroys it) and ContactListener::Add's NPC branch runs for car hits.

## Evidence (OG-435)

`city_vehicle_steering_test --assets` adds, on the flat heightmap with the Lincoln as the player's car and
aPickup_00 as the other car:
- death water (OG-434): +901 set, and 500 more frames (8000 ms) of `updateExplosion` leave the car unexploded
  with no smoke or fire;
- ram a parked car broadside from 30 m: both cars lose exactly `(int)(damageFactor × kmh / 100 × 90)` of their
  own impact, both reach Vehicle::collision, the parked car is pushed, the player's car never passes its centre
  line;
- ram a traffic car crossing at 8 m/s: both damaged by the formula, the follower is held, then follows its mover
  again once the player's car is gone;
- a traffic car at 2 m/s against a parked car: no damage, held, stops short of it;
- a traffic car at 36 km/h into a parked car: both damaged (the follower's bodies carry the mover's velocity),
  held against it;
- (review) ram a parked car whose GetMetatype is 38 (the pickup's record given the cop metatype): ContactListener::Add
  raises EvPlayer {22, 4} through `CityVehicleCallees::raisePlayerEvent`; the same ram into the pickup raises nothing.
  In the game the receiver is WantedLevelManager::onEvent 0x343141, whose EvPlayer jump table (0x432a58) sends
  state 4 to 0x343266: wanted level 1 when it is 0, else unchanged.

Review (OG-434): the death-water branch kills the driver without `exploded`, so vulkan.cpp's player-death failure
test (ScriptManager::update's s_failure 5, which does not depend on the script) also accepts the car's +901. Before
OG-434 that death failed the mission only through the 5000 ms explosion.

`build/reviews/OG-435/scripts/mutations.py` (`logs/mutations.txt`) catches all ten mutations: other cars not
registered (the world then steps no car), the world stepping only the advancing car, Vehicle::collision for the
driving car only, followers never held, no hold on touch, no mover velocity, a stale placement after the hold, a
coasting follower, OG-434's explode gate and the +901 read.

# The original vehicle AI on the default Play path (OG-441)

Before OG-441 the race rival and the Cooper's car were OG-435 followers: CityRender movers (CityRace's path walk,
`pursueCityVehicle`) moved their poses and the Vehicle followed. The vehicle AI itself was already ported (OG-113 /
OG-142: the controllers in retail_ai, `Vehicle::_processAIFlags` 0x312081, `checkDestination` 0x309429,
`setSpeed` 0x30bccd, GetNextRandomPos 0x31cf75, `Race::addOpponent` / `evaluate` for the world session) but nothing
bound it to CityRender's cars.

## The original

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

## The port

- `CityVehicleWorld::Impl::Ai` (city_vehicle_physics.cpp) is the vehicle half of AIManager for one CityRender world:
  a `RetailEventManager`, `RetailAiEventManagerBinding`, `RetailAiManager`, one `RetailAiVehicleBinding` per AI car
  and the `RetailAiWorld` / `RetailAiVehicleBindingHost` / `RetailRandomPositionSource` callees. Deviation: the
  original has one AIManager for every AI object; CityRender's fight AI (CityFightAi, OG-415/423) keeps its own.
  (Resolved by OG-463: one AIManager, see "OG-463" below.)
- Host callees bound for every car of the world: `raiseVehicleEvent` (EvNPCVehicle to the controllers),
  `vehicleDestroyed` (EvVehicleDestroyed: removeAI), `objectSpeed` (the target's GetSpeed: Vehicle km/h, 0 for the
  on-foot player), `randomizerRand` (`CityVehicleCallees::randomizer`, the application Randomizer),
  `playerVehicle` (the world's driving car, so the race limit reads the player's car), and the contact host's
  `playHorn` (`retailVehicleHornSound`, retail_vehicle.h, now shared with world_host_contacts).
- `CityVehiclePhysics::raceOpponent` / `racePathFinished` (Race::addOpponent's Vehicle part / Race::evaluate's
  opponent test), `chasePlayer` (VehicleChasePlayer's Vehicle part), `spawnTraffic` (SpawnPoint's traffic part),
  `removeAi`, `aiState`, `placePlayer`, `worldFrames`, `worldAiControllers`.
- The on-foot target is a LevelObject whose scene is the root node of the player's model path (the AI reads only
  its absolute position and that it has a scene node), placed at the CityRender player pose each frame.
- vulkan.cpp:
  - Script 33: the rival's body is attached without the follower; the race's first frame runs `raceOpponent`
    (`script33RivalPath`, `script33RivalSpeedKmh`). `CityRace::update` keeps Race::evaluate's player checkpoint
    progression and takes the rival's current waypoint and finish from its Vehicle. OG-458's lost race is unchanged.
  - Script 26: the Cooper's body is attached without the follower; the escape program's first frame runs
    `chasePlayer` with the application lrand48 stream (the one draw opcode 37 makes, consumed by the hand-off
    before OG-441). Its pose is its Vehicle's while it has one, after the escape program too (Release despawns it).
  - `stepAiVehicleWorld`: GS3DStuff::update steps every Vehicle each frame. A frame in which the CityPlayback car
    did not step the world (no Vehicle for it, or drive() skipped) is stepped by the AI car's own advance (no input).
  - `bindMissionVehicle`: a SpawnPoint car the player drove keeps its Vehicle (health, damage) in its slot when a
    mission car takes the playback car's place (before OG-441 the slot re-created it with the record's health).
- `pursueCityVehicle` is gone.

## Deviations and open items

- The Cooper carries no driver NPC object (CityRender holds Loco only as the Cooper's occupant): the AI's
  `driverNpc` answers NULL, so state 11 only stores the state and the Cooper stays stopped by the player. The
  original's driver gets out and fights (VehicleController::switchState(11)).
- Traffic: since OG-469 the civilian SpawnPoint traffic is driven by its VehicleController (see "OG-469" below).
  Traffic cars of kind 3 (cops) are still CityAmbientDrive through the OG-435 follower: they need the
  CopVehicleController's WantedLevelManager, `spawnNPCInVehicle` and sight test (`canSeeLevelObject`, flags344
  0x2000), which this AIManager half does not bind (they throw `unreachable`).
- A wrecked SpawnPoint car does not explode: `Vehicle::Update`'s 5000 ms dead timer runs only when
  `hasNode(repairLight)`, which CityRender's Vehicle host answers false (its effects are CityVehiclePose's, which a
  SpawnPoint car does not have). (OG-509: ported, see "OG-509".)
- `EvPlayer` 9 / 10 (the player getting in / out, VehicleController::onEvent 22 retargeting a state-8 pursuit) is
  not raised by CityRender; `CityVehicleWorld::raisePlayerEvent` is the entry for it. (Resolved by OG-463.)
- Frame size (OG-441 review, resolved by OG-464): the rival left the course at waypoint 30 / 31 in 100 and 250 ms
  frames. That was a port deviation (the hull's ContactFilter box stayed at the load pose, so the cliff strips of the
  hill road did not stop it), not frame-size behaviour of the original; see "OG-464" below. It now finishes in 33,
  50, 66, 100, 150 and 250 ms frames, and the smoke drives the race in 100 ms frames.
- The on-foot horn (ContactListener::Add 0x320752, the other body GetPlayer() + 4) cannot fire: CityRender's
  vehicle world has no body for the player on foot, so only the player's car meets an AI car's sensor.

## Evidence (OG-441)

`city_vehicle_steering_test --assets` (flat heightmap; the fixture heightmap now has the eight LoadArrays material
buffers GetNextRandomPos needs):
- race rival (aPimpCar_00, kind 6): RaceDriving controller, +344 0xc00 | 0x10000000, +776 = 100 km/h, first
  destination the first waypoint; each later destination the current waypoint; passes each waypoint within 500 cm;
  finishes (Race::evaluate's test); faster with the player ahead than behind (the race limit); its destruction
  removes its controller;
- chase on foot (aCooper_00, kind 6), for both side bits: one lrand48, state 8, +344 0x401800 | side, +776 = +188,
  the on-foot player as target; 8 -> 4 -> 11 and a stop within 1500 cm; Randomizer draws only for 0x100000;
- chase by car: the target is the player's car; the Cooper closes from 200 m; its sensor plays the horn once and
  resolves +972;
- traffic (the pickup record as kind 0): one lrand48, civ_vehicle state 1, 0xc00, +776 = maxSpeed / 5, moving.

`build/reviews/OG-441/scripts/mutations.py` (`logs/mutations.txt`) records the mutations the test catches.
The live smoke (script 33) checks the rival is Race::addOpponent's RaceDriving Vehicle and drives the retail
course (since OG-464: past waypoint 33 of 60 in 100 ms frames); script 26 checks the Cooper chases the player.

# The CityRender car's scene root walk (OG-464)

OG-441's review found the script 33 rival leaving the course near waypoint 30 / 31 in 100 and 250 ms frames
(z ~1100 -> ~2800 cm, then out of the Box2D world at y ~-200000). Cause: a port deviation in the ContactFilter's
vertical test, not frame-size behaviour of the original.

## The original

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

## The port before OG-464

- `CityVehiclePhysics` loaded the car with +4 |= 1 only, so Load's step 5 left the root hidden, and no CityRender
  code walked the car's scene. The skin's absolute stayed at the load pose (z 0): the hull's ContactFilter interval
  was 24.1..140.7 cm wherever the car was (logged at waypoint 31, car z ~1300 cm).
- A cliff strip or a static plane above z ~140 cm therefore never collided with any CityRender car (rival, Cooper,
  player). At waypoint 30 / 31 (around (5000, -51500), the hill road beside a cliff wall: strips 856.7..3137.8 cm)
  the 100 ms rival turns late (its controls change once per frame), its front-right wheel crosses into the wall's
  near-vertical cliff triangle (3:9129, normal z 0.004), GetHeight 0x31ff49 on that triangle answers 2028 / 3018 cm,
  the wheel is clamped up, all four contacts clear (airborne), `GetHeightFrom` copies slot 0's cliff triangle into
  the wheel slots (their UpdateEdgesCollisions rebuilds drop the wall strip), and the hull, never stopped by the
  strip, drives into the wall and onto its top (2774.9 cm). The 33 / 50 / 66 / 150 ms rivals happen not to touch it.
- Not the cause: the ground tracking (GetHeight, the triangle walk, the strips: OG-015 / OG-196 oracles), the
  collision mesh (the wall is a cliff triangle fan with its strips built as ported) and the Box2D step (fixed 1/60 s;
  only Vehicle::Update's controls see the frame size). In the trace the strip existed (owned by slot 4) while the
  hull reached it; ShouldCollide rejected the pair on the stale interval (24.1..140.7 vs 856.7..3137.8).

## The port now

- `CityVehiclePhysics` loads the car with +4 |= 3 (LevelObject::enable's bits), so the root is visible.
- `CityVehicleWorld::Impl::step` ends with each car's `RetailActorGraph::animateRoot(now)`: the scene root walk
  (`RetailActorSceneNode::onAnimate`, the ported ISceneNode::OnAnimate) after the frame's physics and trails, as
  _Draw follows GS3DStuff::update. The hull interval follows the car (996.2..1162.6 cm at the same spot).
- Deviation kept: the walk covers the CityRender cars' own scene graphs only (each car owns a RetailActorGraph);
  CityRender draws the cars itself.
- Timing (OG-464 review): the lag matches. Vehicle::stepPhysic updates only the root's absolute
  (`updateAbsolutePosition(false)`), so frame N's pair creation (ShouldCollide, in b2World::Step) reads the skin
  absolute from frame N-1's walk, in the original and in the port. Deviation kept: Application::Update 0x2d50f1
  calls _Draw only when the state stack's top is unchanged (0x2d5168) and _Draw returns early unless
  StateMachine::isDrawable (0x2d4ff2). On those frames the original skips the walk and the next frame's box is two
  frames old. The port walks after every CityRender world frame.

## Evidence (OG-464)

- Frame sweep, player parked at the start (`build/reviews/OG-464/scripts/diag.py`, logs/sweep*): the rival finishes
  all 60 waypoints in 33 (2378 frames), 50 (1567), 66 (1189), 100 (948), 150 (698) and 250 ms (583) frames.
- `city_vehicle_steering_test` "elevated wall": on a plane 10 m up the CityRender car's root is visible with
  +4 & 3, the skin's transformed box stays at the car each frame, and the car hits a wall whose Z extent covers it
  (before OG-464 it drove through).
- The script 33 smoke drives the rival in 100 ms frames past waypoint 33.
- `build/reviews/OG-464/scripts/mutations.py` (`logs/mutations.txt`).

# One AIManager for the CityRender session (OG-463)

Before OG-463 CityRender had two AIManagers: the fight NPCs' (CityFightAi, OG-423: its own EventManager and
RetailAiManager) and the vehicle half (CityVehicleWorld::Impl::Ai, OG-441: another EventManager and RetailAiManager).
The EvPlayer raises (PlayerTest, ContactListener::Add) went straight to `CityRender::wanted.onEvent`. The OG-441 review
found nothing diverging then, but asked for one manager before EvPlayer 9 / 10 or cop traffic.

## The original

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

## The port

- `CityAiManager` (city_vehicle_physics.h): one RetailEventManager, a WantedLevelManager forwarder attached first for
  22 / 16 / 19 (`wanted`, bound by vulkan.cpp's `bindCityAiManager` to `CityRender::wanted.onEvent`; EvNPC's +428 through
  the NPC side), then the RetailAiManager, and one RetailAiWorld:
  - PlayerTest from the installed `Player` (`PlayerScope`): GetPlayer() + 4 is the manager's one LevelObject
    (OG-441's on-foot target moved here, its scene adopted by the first pursuit); +240 & 0x400 is the CityPlayback car's
    occupancy (as MeleeNpc's seat); getVehicle is the CityPlayback car's Vehicle while `CityPlayback::playerHoldsCar`
    answers (vulkan.cpp binds cityPlayerVehicleIsPlaybackCar, the native PlayerTest's word with the car clips).
  - npc / vehicle lookups from the side that holds the object; GetPosition of the player (and of his car while he is
    seated) from the NPC side's MeleeNpc (as OG-423 read it), of a car from its Vehicle; lrand48 from the side's
    application stream.
- `CityPlayback::ai` owns it (created at the first use; copies share it, `detachedCopy` gives the copy a fresh one, still
  refused while a controller exists). `CityFightAi` is its NPC side: its controllers go into the manager's NPC list and
  its EvNPC raises through the manager's EventManager. `~CityFightAi` (clearFightOpponents) removes only its NPCs'
  controllers (NPC::clean's removeAI), not the vehicle list.
- `CityVehicleWorld::bindAi` makes a world the vehicle side of the playback's manager (stepVehiclePhysics, and vulkan.cpp
  before raceOpponent / chasePlayer / stepAiVehicleWorld via `CityPlayback::bindAiWorld`). A world never bound creates a
  manager of its own whose PlayerTest is its driving car (unit tests). A world whose cars hold controllers cannot be
  rebound (logic_error).
- `CityPlayback::AiScope` installs the playback as PlayerTest (and the fight NPCs' scope) for every AI call;
  `CityPlayback::raisePlayerEvent` raises EvPlayer through the manager. vulkan.cpp's `raiseCityPlayerEvent` is now the
  one EvPlayer path: CityPlayerCarHost::raisePlayerEvent (RetailPlayer::startDriving's 9, stopDriving's 10, the
  applyDamage 8, ...), ContactListener::Add's 4 (`playback.playerEvent`) and PlayerTest::Respawn's 0xb.
- NPC::disable 0x2fec29 calls AIManager::removeAI(NPC*) (0x2fec50) for an enabled NPC. CityRender disables a fight
  body with its `CityFightOpponent::disabled` word at many sites, so `CityFightAi::removeDisabled` drops those
  controllers at the playback's next outermost AI call (`ScopeGuard`), before any AI event of that call. With one
  manager an EvPlayer reaches every NPC controller, so a dead guard's GuardController would otherwise get it.
- EventManager::attach 0x354861 and detach 0x35488d only queue. refresh 0x3548d9 (raise's first call) applies the
  detaches and then the attaches, so a receiver attached and detached between two raises stays in its group. The
  original has the same queue and deletes the controller: removeAI(Vehicle*) 0x340671 / removeAI(NPC*) 0x3407e5 call
  the deleting destructor (vt+4, 0x340692 / 0x340804), whose detaches only queue (VehicleController 0x342a14: 19, 22).
  The original survives this because the binary has 88 calls of EventManager::raise 0x35494d (NPC::Update,
  NPC::_detect, Vehicle::_processAIFlags, CControlManager::update, the touch controls, ...). A controller's queued
  attach is applied long before the controller goes.
  This EventManager is raised only by the AI events the port has. A controller created and gone between two of them
  (in cp26_3 the guard's GuardController and the Cooper's VehicleController, attached and removed again before the
  player's entry) was left dangling, and the next EvPlayer called the deleted controller (an access violation). The
  manager's binding therefore applies the queue at each detach (`refresh`, which does nothing inside a raise). This is
  a deviation; see "Deviations and open items".
- The fight adapter translates identities: the player's MeleeNpc token is the manager's player object to the
  controllers (Npc::target), and the player object or his car is the player's token to MeleeNpc (setTarget,
  attackTarget, canSeeLevelObject), as MeleeNpc's player stands for his seat (OG-423's World answered getVehicle with
  the player's token).

## Deviations and open items

- Refresh before detach (port only, OG-463 review): `CityAiManager::Impl::Binding::detach` runs EventManager::refresh
  0x3548d9 before queueing the detach; the original detach 0x35488d only queues. Outside a raise this applies the
  pending detaches and attaches at the detach instead of at the next raise. Which receivers each raise reaches, and in
  what order, change only in two cases:
  - a receiver attached and detached with no raise between: the original leaves the deleted receiver in its group,
    the port removes it;
  - a receiver already in its group, attached again and then detached: the original keeps it, the port removes it.
    No controller attaches twice.
  Receivers are still appended in queue order, so the WantedLevelManager forwarder (attached first, in the
  CityAiManager constructor) stays the first receiver of 22, 16 and 19. Inside a raise refresh does nothing, as in the
  original, so a controller attached and removed within one raise would still stay in its group (no path does this).
- EvNPC of `retailCityExplosion`'s victims (vulkan.cpp, applyExplosionDamage's receivers) still goes to the
  WantedLevelManager alone, not through the manager (the explosion's EventManager::raise would reach the fight NPCs'
  controllers too).
- Without the player car clips (no native PlayerTest) nothing raises EvPlayer 9 / 10; the retail data has the clips.
- GetPosition of the player's car while he is seated is the CityPlayback pose MeleeNpc reads (the Vehicle's position
  after the last world frame), not a fresh LevelObject read.
- Cop traffic, the wrecked SpawnPoint car's explosion, the Cooper driver's exit (state 11) and the on-foot horn stay
  open (civilian traffic AI: OG-469 below). Each fails loudly or is stated in the OG-441 "Deviations and open items"
  above:
  - cop traffic: kept as the OG-435 follower (CityVehicleBody::spawn), and the cop callees throw `unreachable`;
  - the explosion: `hasNode(repairLight)` answers false;
  - the driver's exit: `driverNpc` is NULL, so state 11 only stores the state;
  - the on-foot horn: no player body.
  The reasons are in `build/reviews/OG-463/notes.md`.

## Evidence (OG-463)

- `city_vehicle_steering_test --assets` "shared AIManager": the Cooper's controller is in the CityPlayback's manager;
  EvPlayer 9 (getVehicle the car) retargets its state-8 pursuit to the player's car and EvPlayer 10 (seat cleared,
  getVehicle still the car) back to the player object; the WantedLevelManager gets each raise first (the Cooper's
  target unchanged when it runs); the pursuit's EvNPCVehicle raises reach it; a second playback cannot rebind the world.
  The OG-441 chase tests now run inside a `CityPlayback::AiScope` (the playback is PlayerTest).
- The script 26 smoke checks the Cooper is VehicleChasePlayer's pursuit (state 8, +344 0x401800 with one side bit, +140
  the manager's player object) and that the distance to the player shrinks over 60 frames.
- `build/reviews/OG-463/scripts/mutations.py` (`logs/mutations.txt`).

# Civilian SpawnPoint traffic on the default Play path (OG-469)

Before OG-469 `CityVehiclePhysics::spawnTraffic` (OG-441) had no caller: every SpawnPoint traffic car followed
CityAmbientDrive through the OG-435 follower, and its Vehicle was created at the slot's first `updateCitySpawns` frame.

## The original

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

## The port

- `CityVehicleBody::spawn` (city_view.cpp) is `spawn`'s car part: OnSpawn's Vehicle (attach) at the spawn pose; a
  parked group (11) stops; a traffic group (3) runs `spawnTraffic` (setSpeed, addAI(vehicle, 0) in the CityPlayback's
  one AIManager, inside its AiScope, with the application lrand48 stream). A kind-3 car keeps the OG-435 follower
  (deviation below). It returns whether the vehicle AI drives the car.
- `updateCitySpawns`' spawn callback (vulkan.cpp) calls it for every car at the spawn, in SpawnPoint::Update's place
  (presentCity, after the frame's camera update), so the addAI draw is in phase V. Before OG-469 the Vehicle was
  created one frame later, in the slot loop.
- `SpawnPose::aiDriven`: an AI car is not a follower; each frame the slot takes its Vehicle's pose (moverFrame) and
  CityAmbientDrive does not run for it. Its despawn destroys the Vehicle, whose destructor runs removeAI first.
- `stepCityAiTrafficWorld` (vulkan.cpp, presentImages right after `CityPlayback::drive`): a frame in which drive()
  did not step the vehicle world (no playback car, or drive skipped) is stepped by an AI traffic car's own advance,
  as GS3DStuff::update steps every Vehicle. `stepAiVehicleWorld` (the rival, the Cooper) then sees the world stepped.
- `CityPlayback::detachedCopy` (the script 36 harness) now refuses only NPC controllers: the vehicle controllers stay
  with this playback's vehicle world, which refuses the copy's manager (bindAi throws).
- `restoreOpeningCheckpoint` (OG-469 review): a checkpoint load is a level reload (GS3DStuff::tearDown 0x2df419's
  AIManager clean and SpawnPoint::ClearAllSpawnInstances 0x307029), so every SpawnPoint object is released before the
  new CityPlayback replaces the old one. Before, an AI traffic car kept its controller in the old AIManager and the
  next bindAi threw ("bindAi while this world's cars hold controllers in another AIManager", reproduced with two AI
  cars at a restore). The two existing callers restore with no spawned object, so their results are unchanged.

## Deviations and open items (OG-469)

- Per-frame draw order (`build/reviews/OG-469/scripts/draw_order.py` over traces of a diagnostic build,
  `logs/draw_order.txt`): the car draws are in the world step (U then P, as RetailWorldUpdate runs Update then the
  physics loop), the spawn draws in V. The port still differs from the original order in these known ways, all from
  earlier placements, now met more often because AI cars horn and collide:
  - the pedestrian walk (CityPedestrianWalk, OG-345) draws in updateCitySpawns, after the world step and the
    scripts, where the original's pedestrian NPC draws are in U: a frame with a collision / horn (P) or a PlayerTest
    draw and a pedestrian arrival has them in the opposite order (cp31: 2 of 94 lrand48 frames; cp25_2: 1 of 385);
  - the fight NPCs (CityFightAi) draw after the world step, where the original's NPC::Update is in U before P
    (cp28_5: 1 of 593 frames with a collision sound before a fight draw);
  - within U the port draws the cars first, the original in GameObjectManager list-1 order (cp28_5: 5 frames with
    a car arrival and a fight draw; cp33: 2 frames with a car arrival and a pedestrian arrival).
  The pedestrians' own addAI(npc, 0) controllers (0x306966) are not ported (CityPedestrianWalk stands in).
- Cop traffic (kind 3): OG-531 gives it its CopVehicleController (WANTED.md "OG-531"); before, it kept the OG-435
  follower (`OPENGANGSTAR_OG531_NO_COP_CAR_AI=1` restores that).
- Frames that take another presentImages branch (cinematic scenes, the mission title, failure screens) step no
  CityRender world, as before for every CityRender car; the original keeps updating GS3DStuff in its state.
- A wrecked traffic car keeps its Vehicle where it stopped (no 5000 ms explosion: `hasNode(repairLight)` is false).
  (OG-509: ported, see "OG-509".)
- The explosion's EvNPC (`retailCityExplosion`) still goes to the WantedLevelManager alone (OG-463).

## Evidence (OG-469)

- `city_vehicle_steering_test --assets` "SpawnPoint cars": a parked car (group 11) gets no controller and draws
  nothing; a kind-3 traffic car (OG-531) gets its CopVehicleController (two lrand48); a civilian traffic car draws one lrand48, is civ_vehicle
  state 1 in the CityPlayback's AIManager with setSpeed's +776 and 0xc00, is not a follower, drives towards its
  GetNextRandomPos destination with no draw before arriving and with its pose its Vehicle's, and its despawn removes
  its controller; a second spawn into the slot throws.
- Matrix (`build/reviews/OG-469/logs/matrix`): all cases pass, three runs identical; cp31 re-pinned.
- `build/reviews/OG-469/scripts/mutations.py` (`logs/mutations.txt`).

# The SpawnPoint despawn walk, the spawn centres and GSBlockingTutorial (OG-470)

## The original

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

## The port

- `CitySpawnCenters` (city_view.h / .cpp): `capture` is UpdateSpawnCenters' inputs (the camera; the seated car's z and
  |speed|, else the player's z and no lead); `despawns` is checkForDespawn's distance test against the outer centre
  (`CitySpawnGroup::spawnCenters`, the same function canSpawn's centres use).
- `captureCitySpawnFrame` (vulkan.cpp) runs at the start of the presentImages city update, after the repair and weapon
  shop menu frames (GSCarRepairMenu / GSWeaponShopMenu on top: no GS3DStuff::update) and before the player's floor,
  the mission step, walk, drive(), the traffic / Cooper / rival world steps and the fights: it keeps the frame's centres in `CityRender::spawnFrame` and, when `citySpawnsRun`, runs the despawn walk
  (`despawnCitySpawns`, the playback car's slot skipped as before).
- `updateCitySpawns` (presentCity's SpawnPoint::Update) uses `spawnFrame`'s centres for canSpawn and runs the despawn
  itself only when the walk did not run this frame (no capture, or citySpawnsRun turned true during the frame); a
  RAII guard clears `spawnFrame` at presentCity's end.
- GSBlockingTutorial (`cityBlockingTutorialShown`: the Hummer tutorial or the post-LC tail caption): StateMachine::update
  picks the top state once per Application::_Update, so a caption pushed by the frame's ScriptManager::update leaves
  the rest of that GS3DStuff::update running (CameraManager::update, updateVisibility's SpawnPoint::Update) and the
  frame that dismisses it runs none. `captureCitySpawnFrame` keeps the caption as the frame started
  (`CityRender::blockingTutorialAtFrameStart`, `cityGs3dUpdateBlocked`); with it `citySpawnsRun` (despawn walk, spawns,
  pedestrian walk), `stepCityAiTrafficWorld`, `stepAiVehicleWorld` (the Cooper, the race rival), the melee and fight AI
  (punchLocoOpponent / punchPayphoneOpponent / updateLocoFight) and presentCity's `stepCityCamera` do nothing; the held
  camera time is dropped (GS3DStuff::resume 0x2dc361 restamps the update clock, GOT +0x1290, when the caption pops).
  drive() keeps its own live test (it runs before the frame's script sites, so it agrees except when the mission step
  pushes the caption earlier in the same frame). OG-473: drive() and the other steps now use the frame-start gate.

## Deviations and open items (OG-470)

- The released production car's check (`cityReleasedCarCheck`) still runs in presentCity with this frame's camera,
  under the caption too. (OG-473: moved into the frame-start walk; see "OG-473".)
- Under the caption the port still advances the playback clock (CityPlayback::advance) and reads the caption press;
  the stick events are dropped by their live caption test. The dismissal frame is the press frame (the original pops
  GSBlockingTutorial in the next StateMachine::update, one frame later). (OG-473: ported; see "OG-473".)
- Fallback frames (the walk runs in updateCitySpawns, still with the frame-start centres) when citySpawnsRun turns
  true during the frame (for example the OG-468 rewind clearing missionFailure after the object pass): frames whose walk
  despawned something cp25_2 8 of 6197 walk frames, cp26_3 4, cp28_5 2, cp31 1, cp36 2; all fallback walks (OG-470
  review probe) cp25_2 13, cp26_3 8, cp28_5 3, cp31 12, cp36 9. The checkpoint smokes' direct updateCitySpawns calls
  (no gameplay update) compute the centres from their arguments (cp31 200 calls).
- Object order (OG-470 item 3, not changed): in the original the list-0 non-vehicles (NPCs, pedestrians) update in the
  walk before PlayerTest::Update and the s_vehicles loop, so a frame's NPC draws precede its car draws; the port steps
  the cars (drive() / the traffic world step) before the fights (CityFightAi, after the world step) and the
  pedestrian walk (in updateCitySpawns). Moving the fights before drive() reorders the playback's frame and is not
  local. The fight NPCs are level objects, so they also precede the SpawnPoint objects within list 0.
- Not ported: the pedestrians' `addAI(npc, 0)` controllers 0x306966 (CityPedestrianWalk stands in); cop traffic
  (CopVehicleController 0x340398: WantedLevelManager, spawnNPCInVehicle, canSeeLevelObject; kind 3 keeps the OG-435
  follower); the wrecked spawn car's explosion (`hasNode(repairLight)` false); `retailCityExplosion`'s EvNPC through
  the shared AIManager (WantedLevelManager alone).

## Evidence (OG-470)

- `city_collision_test` "spawn frame centres": capture seated (car z, |speed|) and on foot / empty car (player z, no
  lead), the car (32397042) and civilian (9000000) boundaries, the lead only from 100 up, the camera kept by value.
- `build/reviews/OG-470/scripts/mutations.py` (`logs/mutations.txt`, 8 of 8 caught).
- Draw traces of a diagnostic build (`scripts/instrument.py`, `scripts/draw_order.py`, `logs/trace`,
  `logs/draw_order_none.txt`): the despawn walk precedes the frame's car draws; with the diagnostic toggles
  OG470_LATE_DESPAWN (the old after-physics despawn) and OG470_NO_TUTORIAL_GATE together every moved case is back to
  its OG-469 output, so each move comes from these two changes.
- Matrix (`logs/matrix`): cp31 re-pinned (lrand48 0x4dae0a9d4a37 -> 0x1312f25a0376, Randomizer unchanged); the moved
  cases are identical over three runs.

# GSBlockingTutorial's dismissal frame, the rewind frame's walk and the released car's check (OG-473)

## The original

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

## The port

- `CityBlockingTutorialFrame` (city_view.h): `press` is the menu pop of the press frame, `frameStart` is the next
  StateMachine::update (it returns whether GSBlockingTutorial pops there), `blocked` is the frame-start gate,
  `blockedFrames` the gate's count (the regression probe). `startCityBlockingTutorialFrame` runs it first in
  `captureCitySpawnFrame`; `pressCityBlockingTutorial` is the press at the Hummer tutorial's hook and the post-LC tail.
  Script 18's blockingTutorial hook is the push (opcode 112's own call: `RetailScriptExecution::blockingTutorialPending`
  is still false) and then the paused execution's poll: it returns true only once the caption is gone and the frame is
  not blocked, so the script goes on in D + 2. The tail's timeline advances under the same frame-start gate.
- drive(), the on-foot walk, the car entry, the fights' stick events, the Mission step (titleEnded and the OG-468
  deferred step) and the camera touch use `cityGs3dUpdateBlocked` (the frame-start caption) instead of the live caption.
  Before, the press frame dismissed the caption and the world ran again in D + 1, the script in D.
- `citySpawnsRun` tests `cityFailureStateOnTop` (GSFailure on top as the frame started: `failureStateAtFrameStart`)
  instead of `missionFailure`: the OG-468 rewind frame (rewindPending) walks at its start, and the press frame, which
  StateMachine::update gave to GSFailure, still runs no SpawnPoint walk or spawn. The retry and lost-race smokes check
  `rewindSpawnWalkAtStart`.
- `cityReleasedCarCheck` runs in the frame-start walk with the frame's `CitySpawnCenters` (`outerCenter(3)`), ahead of
  the SpawnPoint objects (level objects precede them in list 0), and its despawn applies at once (OG-472's repair and
  DriveWell release included); `hummerRemovalReady` is gone. It runs when GS3DStuff::update does: not under the
  caption, not while GSFailure is on top, not on the shop-menu frames. Before, it ran at the end of presentCity with the
  camera after that frame's CameraManager::update and applied at the next update's start.
- `despawnCitySpawns` throws for a SpawnPoint object of an s_type other than 3 or 5. The unmodelled branches cannot hold
  a SpawnPoint object on this path: `bindSpawnGroups` (city_assets.cpp) binds only record types 3 and 5 to the spawn
  groups (so no s_type 12); no SpawnPoint NPC has a CopController (+356 0x80, so no +356 0x200) and no SpawnPoint car a
  CopVehicleController (+344 0x1000); PlayerTest +312 / +316 / +368 is only ever the playback car, whose slot the walk
  skips (updateCitySpawns checks the binding).

## Deviations and open items (OG-473)

- The caption is still drawn in the press frame (the original's MenuManager::pop removes it before that frame's draw).
- The fallback walk in updateCitySpawns stays, for two causes (OG-473 probe, `logs/fallbacks_new.txt`):
  - the frame a cinematic ends (postFightCinematic at the frame start, cleared by the scene's end before presentCity):
    cp18 4, cp19 5, cp20 5, cp25_2 13, cp26_3 8, cp27_4 6, cp28_5 3, cp29_6 5, cp30_7 5, cp31 12, cp32 1, cp33 3,
    cp33_lost 2, cp36 8. The port pauses the SpawnPoint walk and spawns during cinematics (`citySpawnsRun`), where the
    original's GS3DStuff::update walks every frame; the fallback keeps the walk ahead of that frame's spawns;
  - updateCitySpawns calls with no captured frame (the checkpoint smokes' direct calls: cp31 200).
  No fallback is left for the rewind frame (OG-470 review: cp36 9 fallback walks, cp31 12 before) or the tutorial.
  OG-477: removed; the cinematic frames walk at their start (see "OG-477").
- Object-list order (OG-470 item 3, not changed). In the original the list-0 walk runs each kept non-vehicle's
  NPC::Update right after its checkForDespawn (the fight NPCs, level objects, first; then the SpawnPoint pedestrians),
  then PlayerTest::Update, then s_vehicles' Vehicle::Update and the physics loop. What the port needs:
  - the pedestrian walk (`CityPedestrianWalk::advance` and its cop contact / `pursuing` reset) moved out of
    updateCitySpawns into the frame-start walk, right after each slot's despawn test, with that frame's spawnElapsedMs
    and the frame-start player position as the pursuit target; the pursuer count (`city.wanted.setPursuers`) would then
    need the contacts of that point, not presentCity's;
  - the fight AI (`updateLocoFight`, the NPC side of `punchLocoOpponent` / `punchPayphoneOpponent`) split from the
    player's melee (PlayerTest::Update) and run before walk / drive(); today one call does both after drive();
  - both move application lrand48 draws (`walkRandom`, the fights) ahead of the cars' draws (arrival GetNextRandomPos,
    horn, collision sound), so cp31's lrand48 pin and the fight outcomes move and need re-pinning with draw-order
    evidence. Not local: left open. OG-477: done for the pedestrians and the fight NPCs (see "OG-477").
- Still not ported: the pedestrians' `addAI(npc, 0)` controllers 0x306966, cop traffic (CopVehicleController 0x340398:
  WantedLevelManager, spawnNPCInVehicle, canSeeLevelObject), the wrecked spawn car's explosion, `retailCityExplosion`'s
  EvNPC through the shared AIManager. With the cop controllers the 15000 cm keeps become reachable and the walk must
  use `retailGs3dCheckForDespawn`. OG-501: the +428 0 / 6 pedestrians' CivPassiveControllers are ported (see "OG-501").
- A wrecked playback SpawnPoint car is kept by the walk; the original's keeps skip dead cars (isDead), so it would
  despawn by distance. OG-477: it does now.

## Evidence (OG-473)

- `city_collision_test` "blocking tutorial frame" (`checkBlockingTutorialFrame`: push frame not blocked, press frame
  blocked with only the menu popped, D + 1 blocked and popping, D + 2 running, press without a caption, clear) and the
  `outerCenter` checks in "spawn frame centres".
- Smoke probes (the gate's regression probe): the opening smoke's script 18 loop requires the gate to hold exactly the
  frames that start under the caption, the frame after a press included, with no world frame, no Hummer move, no
  marker, no script command and the paused script still paused under it (the cp18 trace counts 10 gated frames); cp25:2's tail requires the gate count to equal the tail's caption
  frames (21: the D + 1 frame added); the retry and lost-race smokes require the rewind frame's walk at its start
  (OG-473 review: and GSFailure off the top as that frame started, so a `cityFailureStateOnTop` that ignores
  rewindPending fails the lost-race smoke instead of passing through `!citySpawnsRun`).
- Draw traces of a diagnostic build (`scripts/instrument.py`, `scripts/fallbacks.py`, `logs/fallbacks_new.txt`,
  `logs/fallbacks_old.txt`): no lrand48 / Randomizer draw of the world steps in a gated frame; the instrumented
  build's matrix output is identical to the shipped build's.
- `scripts/mutations.py` (`logs/mutations.txt`): 9 of 9 caught (the caption popping without its state, the gate's
  count, the pop on the press frame, drive()'s live caption, the script going on in the pop frame, no StateMachine pop,
  no gate, the tail without the gate, the rewind frame's late walk).
- Matrix (`logs/matrix`): identical to b140 except cp25_2's tutorial count (20 -> 21 frames under the tail's caption,
  2626 -> 2627 tail frames); cp25_2, cp31 and cp36 identical over three runs. No pin moved.

# Cinematic frames, the list-0 object order and the fight NPCs (OG-477)

## The original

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
  and reaction) and before the vehicles and the scripts. (OG-477 review: list 0 is in Add order, not "level objects
  first": GameObjectList::Add 0x314b0c appends at the tail (+8); SpawnPoint::getSpawnObject adds the object at its spawn
  (GameObjectManager::Add 0x3067b0) and LevelObject::enable at a script Enable (0x316faa, selector 0), e.g. Script 27's
  39 / 41 Enable(LC_00 / Juan_00) mid-mission (COMBAT.md "OG-438"). A pedestrian spawned before such an Enable precedes
  the enabled NPC, one spawned after it follows, and the pedestrians themselves go in spawn order.)

## The port

- `citySpawnsRun` has no cinematic term: the frame-start walk and presentCity's updateCitySpawns run in the payphone and
  mission cinematic frames, with the camera node's centres (CityRender::camera.manager.node, which the scene drives).
  presentCity runs SpawnPoint::Update only in a frame whose list-0 walk ran at its start
  (`spawnFrame->despawned`); updateCitySpawns throws if called in a frame without it. The OG-473 fallback walk is gone
  (its two causes: the cinematic's end frame, now walked at its start, and the checkpoint smokes' direct calls, which
  have no captured frame and run the walk themselves).
- `walkCitySpawnObjects` (city_view.h) is the list-0 pass: per occupied slot the despawn test, then the node gate
  (vt+0x48: every SpawnPoint node is visible on this path), then an s_type-3 object is queued (the returned vehicles; its
  Update stays where the port runs the cars) and any other object updated at once. `CitySpawnCenters::checkForDespawn`
  models the dead-car rule: the player-car keep only for a live car. `walkCitySpawns` (vulkan.cpp) binds it: a
  pedestrian's update is its `CityPedestrianWalk::advance` (moved out of updateCitySpawns) with the frame's elapsed time
  and the player (or the seated car) as the frame started as the pursuit target; it returns the police pedestrians in
  contact, which updateCitySpawns adds to the frame's pursuer count. A wrecked playback SpawnPoint car despawns by
  distance (DriveWell release, CityPlayback car reset, slot freed).
- `CityPlayback::updateFightNpcs` (the payphone attacker and the Loco opponents' AI, which advances `meleeRealTimeMs`)
  runs in `captureCitySpawnFrame` after the released car's check and before the SpawnPoint objects, when the frame's
  fight conditions hold as it starts (`fightNpcs`: movement started, ground loaded, no held failure, no cinematic, fade
  or mission title). `updatePlayerFight` (PlayerTest::Update's reaction and the bullet traces) stays at the attack
  input. `updateLocoFight` (for the unit tests and the checkpoint smokes) keeps its pre-OG-477 order as a wrapper: the
  clock, the reaction, then `updateFightNpcs` without the clock and the bullet-trace pass (shared helper).
- Regression probes printed at the end of the Continue smoke: the cinematic frames that walked at their start, the
  SpawnPoint updates in cinematics, and the fight frames whose fight NPCs ran in the frame-start walk; a fight frame
  without it (`lateFightFrames`) or a cinematic frame without a walk throws.
- Explosion victims (retail_mission_car_explosion.cpp): a Vehicle at or beyond the radius from the source is no victim.
  Its amount is 0 (0x32f7ee..0x32f80a), Vehicle::applyDamage 0x30a2e1 stores health - 0 (0x30a2f2) and its category 3
  skips the dead-in-vehicle branch, so its shapes change nothing. cp36 needs it: with spawns in cinematics, a parked
  SpawnPoint car stands at (22007, -34082), 709.7 cm from the exploding pickup and inside the query box.

## Deviations and open items (OG-477)

- The rest of the CityRender world still pauses in cinematics: the playback (fight NPCs, player, drive(), the AI traffic
  world) and the mission step run only on the walking frames; the original's GS3DStuff::update runs them every frame.
  Spawned cars that cannot move in a cinematic stand where they spawned until it ends. OG-480: resolved; the cinematic
  frames run the Vehicle and melee parts of the object pass (see "OG-480").
- The SpawnPoint traffic still starts with the payphone gameplay (`payphoneGameplayMs`, no walk during the reveal fade,
  `payphoneRevealMs`), as before.
- The fight conditions are the port's own (`fightNpcs`), now tested as the frame starts: a frame whose mission step
  starts a scene or a fade still runs the fight NPCs at its start, and `meleeRealTimeMs` already holds the frame's time
  at the attack input.
- Within U the port still runs the cars first (drive() / the traffic world step after the walk); the original runs
  list 1 and the level objects in GameObjectManager order. The pedestrians' addAI(npc, 0) controllers are still not ported.
- A Vehicle victim inside the radius still stops the explosion (its Box2D shapes are not queried).
- OG-477 review: within the list-0 walk the port runs every fight NPC first, then the SpawnPoint pedestrians in slot
  order. The original runs list 0 in Add order (see "The original"), so a pedestrian that spawned before a fight NPC's
  script Enable walks before that NPC's Update, and the pedestrians go in spawn order, not slot order. Both draw the
  application lrand48 (GetNextRandomPos at a walk arrival, the melee AI), so on a frame where both draw, the port's
  order can hand them each other's values. Modelling it needs a list-0 insertion sequence for the slots and the fight
  NPCs and a per-NPC split of updateFightNpcs. The re-pinned fight values (cp25_2..cp28_5) carry this approximation.
  OG-480: resolved; list 0 is walked in Add order (see "OG-480").
- OG-477 review: `walkCitySpawns` tests the playback car's isDead as `exploded`, as cityReleasedCarCheck does (OG-473).
  Vehicle::isDead 0x307b71 is health (+0x398) <= 0, so in the burning window (health <= 0, not yet exploded) the
  original already skips the player-car keep and the port does not. OG-480: resolved; isDead is health <= 0.

## Evidence (OG-477)

- `city_collision_test` "spawn list-0 walk" (`checkSpawnListZeroWalk`: call order check/update per slot, unoccupied
  and despawned slots skipped, a hidden node not updated, cars queued; checkForDespawn's live / dead playback car and
  the s_type-12 throw) and "fight update split" (`verifyFightUpdateSplit`). `retail_mission_car_explosion_test`
  `strictVictims`: Vehicles inside the radius stop, at or beyond it (the cp36 position included) are no victims.
- Draw traces of a diagnostic build (`scripts/instrument.py`, `scripts/draw_order.py`, `logs/draw_order.txt`; toggles
  OG477_OLD_ORDER and OG477_OLD_CINEMATIC). With both toggles every case prints its b142 output; with neither no frame
  has a list-0 NPC draw after a draw of a later phase (late U: 0 in all cases; old order: cp25_2 41, cp26_3 40, cp27_4 16,
  cp28_5 20, cp31 1, cp36 1). OG477_OLD_CINEMATIC alone moves cp31 and cp36 back to b142; OG477_OLD_ORDER alone leaves
  them moved, so their moves come from the cinematic walk. The fights move with either change.
- Matrix (`logs/m3a`..`m3c`, three runs identical) against b142; moved values:
  - cp31 re-pinned: Randomizer 0x2a54c4e5 -> 0x34323f30, lrand48 0x1312f25a0376 -> 0x65f0f95c9a3c;
  - cp36: ram from rest 161 -> 160 frames, 24.6902 -> 24.6908 km/h, car (22696.4, -34306.9) -> (22695.9, -34306), the
    seated explosion's amount 438 -> 437 (stat 18 10 -> 437, car health -437);
  - cp25_2: Cooper pursuit +344 0xd01800 -> 0xe01800, 19989.2 -> 19506.6 cm became 19987.6 -> 19489.1; guard frames 249 ->
    241; Script 27 fight 617 frames / 108 lost -> 631 / 132, 2 -> 3 Locos turned on an ally; Script 28 392 -> 368 vitals
    before the shop, 120 -> 160 of 500 lost;
  - cp26_3: 19489.6 -> 19489.8 cm, armed shot 143 -> 142 frames; Script 27 602 / 120 -> 727 / 144, 2 -> 3 Locos; Script 28
    380 -> 356 before the shop, 120 -> 80 lost;
  - cp27_4: Script 27 655 / 108 -> 671 / 132, 2 -> 3 Locos; Script 28 392 -> 368 before the shop, 160 -> 200 lost;
  - cp28_5: Script 28 120 -> 200 of 500 lost (the worst case);
  - the opening digest 0x51cf5fe1673f877f and the retail session (369 frames, update 37 0x19f2e91478d27796, update 400
    0x34cf3e141d84bb0e) are unchanged.
- `scripts/mutations.py` (`logs/mutations.txt`): 10 of 12 caught (the walk updating before its check, no node gate,
  the dead player car kept, updateFightNpcs without the clock, updatePlayerFight advancing the clock or running the
  NPCs, the cinematic term back, the fight NPCs after the attack input, no fight NPCs at the frame start, the
  pedestrians not walked). Missed: 1 ms more pedestrian walk time (no observable change) and presentCity spawning
  without the frame-start walk (no matrix frame reaches presentCity's spawns without it; updateCitySpawns' throw
  stays as the guard).

# The world in cinematic frames, list 0 in Add order and the dead car (OG-480)

## The original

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
  at 0x32d73e, before the combat exit, the combo window and the buffered press; OG-480 review: the port's cinematic
  object pass skips that part, `CityPlayback::controlUpdateSkipped`; the frame's events are dropped under the cinematic
  lock by the handlers' onEvent); 0x305228 calls _SetTarget(NULL, !inCinematic); 0x3052d6 clears +0x170.
- Vehicle::Update has no isInCinematic test (only Vehicle::onCameraEnter has one): every car drives on, the player's
  car without input.
- `ScriptManager::update` 0x33f511 executes every running Script each frame (loop 0x33f6b8..0x33f6dc); its isInCinematic
  at 0x33f65e only concerns a +0x68 timer.
- List 0 is in Add order: `GameObjectList::Add` 0x314b0c appends at the tail; `SpawnPoint::getSpawnObject` adds at the
  spawn (GameObjectManager::Add 0x3067b0) and `LevelObject::enable` 0x316faa at a script Enable.
- `Vehicle::isDead` 0x307b71 (vt+0x54) is health (+0x398) <= 0; `checkForDespawn` 0x2dd0c1 tests it (0x2dd1b4).

## The port

- A cinematic frame runs an object pass (vulkan.cpp, `cinematicObjectPass`): the frame-start list-0 walk (the fight NPCs
  and the SpawnPoint objects, captureCitySpawnFrame), then `stepFrameVehicles` (drive() with no input and no
  interaction, else the AI traffic world step, the ambient sound and the door feed) and `stepFrameFight` (the melee part
  of PlayerTest::Update; OG-480 review: with `controlUpdateSkipped` set, as CControlManager::update returns at once in a
  cinematic). The walking block uses the same two helpers. The fight NPCs' frame-start condition
  (`fightNpcs`) no longer excludes the payphone and post-fight cinematics.
- The walking block's other parts (the stick walk, the shop and car-entry presses, the camera touches, the mission sites
  and the script programs) stay in the walking block: their input is dropped under the cinematic lock in the original.
  `requireCityCinematicObjectPass` throws `RetailScriptError` if a walking-block script program (25 of them) is alive or
  the Cooper chases in a cinematic frame; the race throws before its stepping if it runs in a post-fight cinematic.
- List 0 in Add order: `CityPlayback::listZeroAdds` / `nextListZeroAdd()` stamp each SpawnPoint object at its spawn
  (`SpawnPose::listZeroAdded`) and each fight opponent at its Enable (`CityFightOpponent::listZeroAdded`).
  `walkCityListZero` (city_view.cpp) stable-sorts the objects by that stamp and walks them: an NPC takes its
  `updateFightNpc`, a slot its despawn check, node gate and update. `updateFightNpcs` is now the clock
  (`advanceMeleeClock`), `fightNpcObjects` and one `updateFightNpc` per object; the payphone attacker is at sequence 0.
- The dead car: `cityPlaybackCarDead` is health <= 0 (it throws "unbound host: Vehicle::isDead 0x00307b71" without a
  vehicle health), used by walkCitySpawns' despawn check and CityReleasedCarWorld::isDead.
- The pedestrian walk's elapsed time is `cityPedestrianWalkElapsedMs`: clamp(delta, 0, 250), truncated to ms.
- Probes printed at the end of the Continue smoke: the cinematic object passes, those with an AI traffic world step and
  with a fight NPC, and the list-0 walks that ran a fight NPC after a SpawnPoint object. A Continue run whose cinematic
  frames walked but ran no object pass throws.

## Deviations and open items (OG-480)

- Resolved by OG-482 (see "OG-482"): the scene's last frame (sceneEnded) runs no player-car drive() and no melee part. In the
  original that frame is still a cinematic frame for GS3DStuff::update: the list-0 walk, PlayerTest::Update (no input,
  CControlManager::update returning at once) and every Vehicle::Update and the physics loop run *before*
  ScriptManager::update ends the cinematic and the handed-off program takes its first step (OG-297). The port advances
  the scene and runs its scene-end commands (the handoffs, the staged poses) earlier in the frame, before its object
  pass, so running drive() and the melee after them would step the car after the staging (cp31's fourth arrival then
  does not stage the final van reentry). OG-297's gates therefore stay: one frame of player-car physics and melee is
  lost at every scene end (the AI traffic world still steps). The fix is to run that frame's cinematic object pass
  before the scene advance; not done here (OG-482 does it).
- Resolved by OG-482 (see "OG-482"): the mission title and the next-mission fade run no object pass, unlike the original.
  Neither is a pushed state: the title is Mission states 1 / 2, updated by Mission::update 0x3365f1 from
  ScriptManager::update inside GS3DStuff::update (Mission::start pushes no state), and the fade is the script FadeOut
  (42: CControlManager::lock 0x33ae90, no StateMachine::pushState; GSFade is pushed only by
  pushState<GSFade> 0x346cc1, which no script command calls). GS3DStuff::update 0x2e078d has no gate for either, so
  the original runs the list-0 walk, PlayerTest::Update and the Vehicle updates in those frames. The port skips them
  (as before OG-480, the walking block too).
- Script programs, the Cooper chase and the race in a cinematic frame stop loudly instead of running; none is alive in a
  cinematic frame of the checkpoint matrix (a census of every cinematic frame: no native script program, no Cooper, no
  race; the player car never moves; AI traffic cars in most frames; fight NPCs in 228 frames of cp20 and cp25..cp27).
- NPC::Update's cinematic EvNPC 0xd (no CityRender NPC sets +0x164 0x40) and the CheckDestination skips are not ported
  (OG-482 ports EvNPC 0xd and checks the skips).
- The payphone attacker takes sequence 0 (before every SpawnPoint object); its real Add time is the payphone level
  load (OG-482: it is script 17's Enable, now its list-0 place).
- The released car's check still runs before the list-0 NPCs, as in OG-477 (resolved by OG-484: at its script Enable's
  list-0 place).
- The mission-site logic (advancePayphone, the repair shop, the camera touches) does not run in cinematic frames.
- PlayerTest::updateCarInteraction 0x30406d (six isInCinematic tests: the door sequence's unlock and open-from-inside
  variants) and PlayerTest::getVehicle 0x301231 (NULL in a cinematic unless +0x178) are not modelled in the cinematic
  drive(); the matrix census has the player car never moving in a cinematic frame, and no door action was checked.
  (Resolved by OG-484: the six tests gate camera calls only and RetailPlayer already ports them; drive()'s world frame
  now reads getVehicle's cinematic NULL.)

## Evidence (OG-480)

- Unit tests (`city_collision_test`): `checkListZeroAddOrder` (a mixed Add-order walk, the slot-order wrapper, the walk
  elapsed time) and `verifyFightNpcListZero` (the Enable stamps, fightNpcObjects' order, the per-NPC split equal to the
  whole over 300 frames, the payphone attacker at 0, the spawnSlot throw).
- A diagnostic build (`scripts/instrument.py`, toggles OG480_OLD_CINEMATIC, OG480_OLD_ORDER and OG480_OLD_DEAD): with all
  three every case prints its b145 output (the probe line aside); with none it prints the shipped build's. OLD_DEAD alone
  moves nothing. OLD_ORDER alone moves cp25_2 and cp27_4 back. OLD_CINEMATIC alone moves every other case back to b145,
  cp31 included; cp26_3, cp27_4 and cp36 then still differ through the Add order.
- Matrix (`logs/m1`..`m3`, three runs identical) against b145; moved values:
  - cp31 re-pinned: Randomizer 0x34323f30 -> 0x26bca1ea, lrand48 0x65f0f95c9a3c -> 0x9749c46e6294;
  - cp36: ram from rest 160 -> 161 frames; 25.0273 -> 25.2513 and 24.6908 -> 24.6896 km/h; car (22695.9, -34306) ->
    (22697, -34308); the seated explosion's amount 437 -> 439;
  - cp25_2: Cooper 19987.6 -> 19489.1 became 19989.2 -> 19506 cm; Script 27 fight 631 -> 637 frames (132 lost);
    Script 28 244 -> 243 title frames, 698 / 160 -> 696 / 172 of 500 lost (the worker's build without the review's
    CControlManager fix: guard frames 241 -> 249, Script 27 683 / 156, Script 28 344 before the shop, 80 lost);
  - cp26_3: Cooper +344 0xd01800 -> 0xe01800, 19489.8 -> 19489.1 cm, armed shot 142 -> 15 frames; Script 27 727 / 144 ->
    648 / 156; Script 28 356 -> 344 before the shop, 243 -> 244 title frames, 698 / 80 -> 694 / 252 of 500 lost (the
    worst case; 200 lost before the review's CControlManager fix). The armed shot: OG480_OLD_CINEMATIC alone brings
    142 back; the Script 26 guard (enabled in the intro cinematic) now takes its NPC::Update in the cinematic frames
    too, so its GuardController state and Beretta draw are as warm as on cp25_2's path, which already shot after 15
    frames at b145;
  - cp27_4: Script 27 671 / 132 -> 668 / 156; Script 28 368 -> 344 before the shop, 244 -> 243 title frames;
  - cp28_5: Script 28 698 / 200 -> 696 / 212 of 500 lost;
  - every other case only adds the OG-480 probe line (and OG-477's fight-frame count); the opening digest and the retail
    session are unchanged.
- `scripts/mutations.py` (`logs/mutations.txt`): 10 of 11 caught. Unit: the walk in slot order, no Enable stamp, the
  payphone attacker after sequence 0, 1 ms more walk time, disabled opponents listed. Game: no cinematic pass and the
  pass without drive() (cp31's pin), the pass without the melee part and no fight NPCs in cinematics (cp26_3), no
  SpawnPoint stamp (only the probe's list-0 count moves). isDead back to `exploded` is missed by the matrix (no matrix
  frame despawns a burning, unexploded playback car); OG-480 review: the predicate is `cityVehicleIsDead` (city_view.h)
  and `checkListZeroAddOrder` checks a burning, unexploded car is dead, which catches it.

# OG-482: the CityRender frame order in cinematic, title and FadeOut frames

## Original logic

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

## Port

- vulkan.cpp, frame loop: `cinematicAtStart` (the payphone cinematic or a mission scene as the previous frame left it)
  and `heldAtStart` (the script FadeOut or the mission title as the previous frame left it) are taken before the list-0
  walk. The list-0 walk now runs the fight NPCs in title and FadeOut frames too. The touch takes move ahead of the mission
  step. A frame that starts in any of them runs its object pass (the early pass) before the mission step, the title's
  and fade's steps, the cinematic advance and the scene-end commands: drive() with no input (`stepFrameVehicles({0, 0},
  false, true, cinematicAtStart)`), the AI traffic world, and the melee part with no input events (`stepFrameFight(false,
  false, false)`; in a cinematic `controlUpdateSkipped`, CControlManager::update returning at once).
- The scene's last frame therefore runs drive() and the melee part before the scene's end. OG-297's gates in the walking
  block are gone (that frame's walking block skips drive() and the melee, which already ran). cp31's final van reentry
  still stages: the pin check (Randomizer 0x26bca1ea, lrand48 0x9749c46e6294) is unchanged and passes.
- `requireCityCinematicObjectPass` names the frame kind ("a cinematic frame", "a script FadeOut frame", "a mission
  title frame"). It stops loudly on a script program or a Cooper chase in any of them.
- A walking frame that ended a scene with no early pass throws `unbound host: GS3DStuff::update 0x002e078d (a mission
  scene started and ended in one frame; ...)`. An early pass followed by a walking frame that ended no scene throws a
  logic_error, as does (OG-482 review) a scene running at the frame's start that ended with its early pass held by the
  frame-start conditions (not the same-frame case).
- city_view.cpp: `CityPlayback::inCinematic` (ScriptManager::isInCinematic as the frame's NPC::Update reads it) feeds
  NPC::_detect's host (it returned false always). updateMeleeNpc raises EvNPC 0xd for a cinematic NPC with no
  controller (no fight AI state), +428 != 3 and flags356 & 0x40, clearing 0x40. The CheckDestination skips need no code:
  the port has no CheckDestination and uses the destination always, which is the cinematic behaviour.
- The payphone attacker walks at its Enable's list-0 place: script 17's visible Enable / hidden Disable cues stamp
  `CityPlayback::payphoneEnabled` (`CityRender::payphoneEnables`, in the cinematic block after the teleports, so after
  the list-0 walk and before the SpawnPoint spawns). fightNpcObjects throws a logic_error when the attacker attacks with
  no Enable.
- The Continue smoke and the probe print `OG-482: N scene-end frames ran the cinematic object pass before the scene's
  end; M mission title or script FadeOut frames ran the object pass.`

## Deviations and open items (OG-482)

- Resolved by OG-484 (see "OG-484"): a frame that becomes a cinematic in that frame (a scene's or the payphone's start)
  ran its object pass after the start, as a cinematic pass (the late pass). In the original its object pass precedes ScriptManager::update,
  which starts the cinematic, so it is a walking frame's pass: the previous frame's lock and PlayerTest's input apply.
- Checked (OG-482 review): no throttle or walk latches on the device. CControlManager::lock 0x32d1bd calls the active
  handler's vt+0x14, CDrivingControlHandler::releaseKeyboardKeys 0x32d8bd, which zeroes Vehicle +984 / +988 (the only
  axis Vehicle::Update 0x313dc8 / 0x313de2 re-applies every frame; on Android no keyboard writes it), and onEvent 0x32dab2
  drops the events under the lock or a cinematic. The touch pedals (buttons 4 / 5) and the stick call accelerate / brake /
  turn per event, and Vehicle::step 0x30c035 clears flags344 & 15 after every frame, so a frame with no event coasts.
  CHudManager::hide 0x323d69 first resets its reset elements (AnalogStick::reset zeroes the displacement) and the hidden
  pedal raises no Held event. The on-foot move state does persist without EvStickReleased (COMBAT.md "Walking under a
  lock"), but every title and entrance FadeOut follows a checkpoint with +96 set or a StopObject(Player), which stops
  PlayerTest. The early pass's zero input is therefore the device's.
- Resolved by OG-484 (see "OG-484"): PlayerTest::getVehicle 0x301231 returns NULL in a cinematic unless +0x178;
  PlayerTest::updateCarInteraction 0x30406d's six isInCinematic tests were listed as not modelled (OG-484: the six tests
  gate only CameraManager calls and _SetTarget's camera part, which the native RetailPlayer already ports; the vehicle
  world's getVehicle reads now see the NULL). The early pass feeds
  the door animation `isInCinematic` (feedCityPlayerDoorAnimation's cinematic flag is now true for mission scenes, not
  only the payphone's), but drive() still finds the player's car. The matrix has the player car never moving in a
  cinematic frame.
- **Open gap: the mission-site logic (advancePayphone, the repair shop, the camera touches, the radio) and the script
  programs do not run in cinematic, title or FadeOut frames.** Script programs and the Cooper chase stop loudly there
  (requireCityCinematicObjectPass); the site logic stays gated by `!sceneEnded` and the walking block.
- Resolved by OG-484 (see "OG-484"): the released production car's check ran at its load place in the walk, before the
  list-0 NPCs (OG-477). A level object enabled at load keeps its load place (LevelObject::enable returns for an enabled object), so
  this is faithful only if the car is enabled at load; not checked.
- Ranged-model opponents (CityRender's armed NPCs) are not subject to EvNPC 0xd; only the melee model is.
- The player's CheckDestination skip is vacuous: the city player has no destination walk in a cinematic.
- A scene that starts and ends in one frame throws (see above); none does in the matrix. (OG-484: it now runs the walking
  object pass before its start and no longer throws.)
- The payphone fight is in no matrix case; the --opening-retry-smoke-test runs it (OG-482 review, a diagnostic print:
  script 17's Enable(Loco_00) at 500 ms takes list-0 place 1, before any SpawnPoint add, and ActorAttack finds it), so its
  order equals the old sequence 0 there.

## Evidence (OG-482)

- Unit tests (`city_collision_test`): `verifyCinematicNpcUpdate` (the payphone attacker, category 6, in a cinematic
  clears 0x40; outside one keeps it; category 3 keeps it; a GuardController opponent with +428 5 keeps 0x40; NPC::_detect
  sets 0x800000 only in a cinematic) and `verifyFightNpcListZero` (the attacker at its Enable's place, 41 after 40
  SpawnPoint objects; an attack with no Enable throws).
- A diagnostic build (`scripts/instrument.py`, toggles OG482_OLD_EARLY, OG482_OLD_HELD, OG482_OLD_NPC,
  OG482_OLD_ATTACKER): with all of them every case prints its b146 output (the probe line aside); with none it prints the
  shipped build's. OLD_NPC alone moves nothing; OLD_ATTACKER alone moves nothing (no matrix case runs the payphone
  fight). OLD_HELD alone brings cp26_3, cp27_4 and cp28_5 back to b146 exactly: their moves are the title and FadeOut
  frames' object pass. cp25_2 needs OLD_EARLY and OLD_HELD together (each alone leaves other values).
- Matrix against b146 / b147 (b147 is byte-identical to b146; three runs of the shipped build identical); moved values:
  - cp25_2: Cooper +344 0xe01800 -> 0xd01800, 19989.2 -> 19506 became 19989.2 -> 19506.3 cm; Script 27 637 / 132 -> 600 /
    120 fight frames / lost; Script 28 368 -> 380 vitals before the shop, 243 -> 244 title frames, 696 / 172 -> 698 / 120;
  - cp26_3: Cooper 0xe01800 -> 0xd01800, 19489.1 -> 19506.3 cm; Script 27 648 / 156 -> 693 / 144; Script 28 344 -> 356
    before the shop, 694 / 252 -> 696 / 172, armed NPC shots 8 -> 7;
  - cp27_4: Script 27 668 / 156 -> 674 / 144; Script 28 344 -> 356 before the shop, 243 -> 244 title frames, 698 / 200 ->
    698 / 240;
  - cp28_5: the car entered Van -> Viper, exit at frame 157 -> 146, 696 / 212 -> 698 / 200;
  - cp31's pins hold; every other case only adds the OG-482 probe line (and moves the OG-477 / OG-480 probe counts).
  The opening digest, the retail session (369 frames, 0x19f2e91478d27796 / 0x34cf3e141d84bb0e) and every smoke are
  unchanged against s147 (the Continue smoke's OG-480 count 2314 -> 2318 aside).
- `scripts/mutations.py` (`logs/mutations.txt`): 7 of 7 unit mutations caught (no EvNPC 0xd, EvNPC ignoring the
  controller, ignoring +428 3, outside a cinematic, NPC::_detect never cinematic, the attacker at 0, no throw without an
  Enable). The game-side mutations are the diagnostic toggles above (no early pass, no held pass): each moves the matrix.

# OG-475: the DriveWell lifetime follow-ups and the character bodies

## Original logic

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

## Port

- `RetailGameObjectManager::setDestroying` (retail_game_object_manager.h): the manager tells an observer about each object
  right before it runs the object's D2, while the object is whole: `destroy()` (RemoveAndDestroy, and Clear through the
  lists' lifetime) and the teardown of the objects in no list.
- `RetailWorldSession::bindManagerOwners` binds it, after `GameObjectManager::Setup`, to
  `RetailScriptFlowFacadeWorld::levelObjectDestroying`, which releases a Vehicle's DriveWell adapter
  (`RetailWorldDriveWellVehicles::release(vehicle, false)`: Clear runs no `Vehicle::repair`). Gap closed by OG-486 (see
  "OG-486" below: the release is gone, `ScriptManager::unload` runs on the quit to the main menu and a destroy guard
  refuses the other cases): the port had no `ScriptManager::unload` 0x33fcb0 step (world_session.cpp), so its Mission
  and conditions outlived the Clear that the original runs only after deleting them. A slot read after the Clear
  (none happened in production: the teardown updates nothing after it) got the car's last state instead of the OG-472
  `logic_error`; the original has no such read at all. The release also turned a port-only `RemoveAndDestroy` of a held
  Vehicle (the original never does one) into a silent freeze instead of a throw; no production path did one. The manager goes with `worldLoader`,
  before `scriptFlowWorld`.
- No CityRender car-removal site corresponds to an original despawn under a DriveWell condition: the CityRender path
  runs scripts 18..37 and 43 (retail_save.h), never 2 or 45, and every removal site there belongs to one of those
  scripts (hummerRemovalReady and the SpawnPoint despawn already release with the repair). The one original case,
  script 2's released limo, runs only on the session path, where `retailGameObjectDespawn` (world_host_npc.cpp) keeps
  the RetailVehicle (`disable` for a named object, `Remove` for category 3 / 5): the adapter reads the live, repaired
  car, as the original does. Nothing to change there.

## Deviations and open items (OG-475)

- (OG-485: ported for the player and the fight NPCs, see "OG-485"; the pedestrians stay open there.)
- **Open gap: persistent NPC and player bodies in CityVehicleWorld are not ported.** In the original a Character's
  position is its body's after each step (`Character::updatePosition` 0x2f42cd) and the player's body has mass 0.01,
  so the bodies cannot just follow the CityPlayback pose: the player and the fight NPCs would have to walk by body
  velocity through the vehicle world's step (PlayerTest::move / NPC run, Character::updatePosition), cars would push
  them, and every contact with a car would run `RetailContactListener::Add`'s `characterVehicle` (the host methods
  `npc`, `character`, `front`, `right`, `speed`, `dying`, `health`, `setTarget`, `hitByCar`, `lockPlayerControls`,
  `playerOnObjectKilled`, and `retargetNpc`'s `destination` / `setDestination` / `runToLocationBase`, all unreachable in
  city_vehicle_physics.cpp) and `Vehicle::collision`'s lrand48 draws above 10 km/h (0x313544 / 0x313578). That replaces
  CityRender's on-foot movement in every matrix case, and the draw order needs device evidence the repository does not
  have. The pedestrians stay CityPedestrianWalk (no NPC objects, OG-345). Until then the +511 bit 2 path does not run in
  the city (SIDE_MISSIONS.md).
- The frozen-copy deviation of OG-472 (a re-`Enable` of the same level car) is unchanged.
- OG-482's leftovers stay open (VEHICLE.md "Deviations and open items (OG-482)"). Checked for the released-car one: every
  Vehicle record of the retail city parts carries LevelObject +4 0x244 (`build/reviews/OG-475/scripts/vehicle_records.py`:
  aHummer_00, aVan_00, aViper_00, aCooper_00 and the other 17), so none is enabled at load. **The released car's
  list-0 place is therefore its script Enable's (`LevelObject::enable` 0x316faa appends it), not its load place, and the
  port's check before the list-0 NPCs and SpawnPoint objects is faithful only while every object ahead of it in list 0
  was added after that Enable.** The port does not stamp a production car's Enable in the list-0 sequence yet.

## Evidence (OG-475)

- `retail_game_object_manager_test` (`destroyingObserver`, heap fixture): the observer runs once per object, on the
  whole object (its derived type, a live shared owner), before the D2, for RemoveAndDestroy, the list Clear of the
  teardown and an object in no list.
- `retail_world_session_assets` (`retailLoadedTeardown`): a DriveWell adapter of a disabled level car (aAmbulance_01,
  list 2) through `RetailScriptFlowFacadeWorld::driveWellVehicle`, then RemoveAndDestroy of the car: the adapter reads
  the same health (500) and +511, with no throw.
- `retail_mission_production_assets` prints the opcode-72 follow-up commands above.
- Mutations (`build/reviews/OG-475/scripts/mutations.py`) and the unchanged matrix and smokes: OG-475 notes.

# OG-484: the object pass of a frame that starts a cinematic, PlayerTest::getVehicle in a cinematic, mission cars in list 0

## Original logic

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
  aCooper_00, 31 6 aVan_00, 33 8 aLincoln_00, 33 86 aPimpCar_00, 36 78 / 37 70 aPickup_00 (scripts 21..24, 34, 35 and 43
  enable further cars; CityRender runs none of them). A SpawnPoint car is the list-0 object of its
  spawn (SpawnPoint::getSpawnObject's Add).

## Port

- vulkan.cpp, frame loop: `objectPassBeforeStart(start)` runs the walking block's object pass (the stick walk, the car
  entry press, drive() with the frame's input, the AI traffic world, the melee part with the frame's events, the door
  sounds, the achievement maxima and the checkpoint / Entered / Exited prints) right before each cinematic start that
  precedes the walking block: the payphone cinematic (script 17), the payphone lock program's post-fight scene, a
  pending mission scene after its fade (including the scripts 33 / 36 title branch) and the Loco Cooper intro (script
  26). Each start's own test runs first. The late cinematic pass (OG-480: the start frame's pass after the start, as a
  cinematic pass) is gone; a frame that became a cinematic without the start pass throws a logic_error.
- Loud stops in the start pass: a script program or a Cooper chase alive (requireCityCinematicObjectPass), a weapon shop
  press (`unbound host: Shop::trigger 0x00305e29`), a deferred rewind in the frame (`unbound host: GS3DStuff::update`),
  and a start found already in a cinematic (logic_error).
- A scene that starts and ends in one frame now runs the start pass before its start; it throws only when the start
  pass's conditions held it.
- getVehicle's cinematic NULL: `CityVehicleCallees::playerVehicleHidden` (set per drive() from
  `CityPlayback::playerVehicleHidden` = the cinematic, the car's door clips and `!scriptPlayerCar.vehicleVisibleInCinematic`,
  the port's +0x178) makes CityVehicleWorld's playerVehicleCar() NULL for the Vehicle host's playerVehicle(), the
  ContactListener's and the AI world's player vehicle. The car keeps driving (drivingCar() unchanged for the owner and
  seat). The AI traffic world's callees take the same flag.
- updateCarInteraction's six tests need no new code: the native RetailPlayer::updateCarInteraction (retail_player.cpp)
  already ports them, with CityPlayerCarHost::isInCinematic fed by the door animation's cinematic flag. The OG-482 gap
  text ("not modelled") was inaccurate.
- Mission cars in list 0: `CityVehiclePose::listZeroAdded` / `listZeroActor`. CityPlayback::spawnVehicle (the 9 script
  Enable sites in vulkan.cpp and placeOpeningVehicle) appends the car (`nextListZeroAdd()`), or keeps the place when the
  playback car is already that level car (the Enable of an enabled object). The SpawnPoint car bound as the playback car
  keeps its spawn's place. captureCitySpawnFrame puts the released car (`hummerRemovalPending`) in the list-0 walk as
  `CityListZeroObject::Kind::releasedCar` at that place; walkCitySpawns dispatches it to cityReleasedCarCheck. A released
  car with no place throws a logic_error.
- The Continue smoke and the probe print `OG-484: N frames ran the walking object pass before a cinematic's start; M
  object passes read PlayerTest::getVehicle as NULL; R released-car checks at the car's list-0 place (A after another
  list-0 object).`

## Deviations and open items

- **Open gap: a mission car enabled but not the playback car (the second car of a script, e.g. 26 41 aCooper_00 beside
  26 9 aHummer_00, or 33 86 aPimpCar_00 beside 33 8 aLincoln_00) has no list-0 place; only the playback car is
  stamped.** None is released in the matrix.
- **Open gap: the port's restaging (activateNextMissionVehicle, activatePostLcDrive) respawns a car the original keeps
  enabled; such a respawn takes a new list-0 place when the playback car was another level car in between.**
- **Open gap: a script Disable (22) of a car does not drop its place; the next Enable of the same car while it is still
  the playback car keeps the old place.**
- Not a gap: the cinematic starts after the walking block (the script programs' starts) already follow
  the frame's object pass, and the title end is a held frame (OG-482's early pass).

## Evidence

- cp31 is the only matrix value that moves: its random streams go from Randomizer 0x26bca1ea, lrand48 0x9749c46e6294 to
  Randomizer 0x6c6db180, lrand48 0x94589bc8f4e7 (re-pinned, deterministic over three runs). The diagnostic build
  (`scripts/instrument.py`) with OG484_OLD_START, OG484_OLD_HIDDEN and OG484_OLD_RELEASED together reproduces b149 /
  b150 byte for byte over the whole matrix; OG484_OLD_START alone brings cp31 back to the old pins; OG484_OLD_HIDDEN,
  OG484_OLD_RELEASED and the two together do not move it. Every other case's stdout is unchanged apart from the probe
  lines.
- Unit tests: city_vehicle_steering `hiddenPlayerVehicle` (no recordVehicleSpeed while getVehicle is NULL, again with
  it back; the fixture car is +240 == 6, whose damage Vehicle::collision 0x313385 records either way, 0x313526) and
  `listZeroEnablePlace`; city_collision `checkReleasedCarListZero`. 7 of 7 unit mutations caught
  (`scripts/mutations.py`).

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
  (vulkan.cpp) calls it right before `quit()` releases the session; Application::Quit's path keeps the tearDown default.
- `~RetailWorldSession` on the unload path, after the popState loop: `CControlManager::lock`, the K37 `raceReset`
  (Race::reset), `AIManager::clean`, then `unloadScriptManager`: the four K29 AnimObjects `setAnim(-1)`, then
  `RetailSessionHost::unloadScriptManager` (retail_session.cpp): `s_playerTest` = NULL, the Race, the Mission
  (`retailMissionClearConditions` through the K30 host first: the condition D0s, so a DriveWell condition's
  `~MissionConditionDriveWell` runs here), the scripts (the VM's ManagerState holds `s_me`, the fade and race statics;
  the next loadScript's VM starts from the values the original stores) and `s_failure` = 0; the K37 Race view goes too.
  Then GameObjectManager::Clear and the remaining (tearDown-order) steps, as before.
- OG-475's release on every manager D2 is removed. `RetailGameObjectManager::setDestroyGuard` (asked by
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
- CityRender has no unload path: its world ends only at the application quit (GS3DStuff::tearDown's place), runs
  scripts 18..37 and 43 (no opcode-72 script) and keeps the OG-472 `CityVehicleWorld::setVehicleReleased` release of
  each car it destroys. Nothing to reorder there.

## Deviations and open items (OG-486)

- **Open gap: `ScriptManager::unload`'s delete of `s_playerTest` (the PlayerTest, before Clear) is not ported.** The
  port's Player is the world session's `playerTest` slot, released at GS3DStuff::tearDown's place (after
  `SpawnPoint::ClearAllSpawnInstances`). In the original the unload path's object D2s then read
  `PlayerTest::GetPlayer`, whose `s_player` still names the freed PlayerTest (a pooled Vehicle's `cleanupSounds`
  compares its driver with it); the port cannot model a freed-but-non-NULL player. Only `s_playerTest = NULL` is ported.
- `s_failureTime` has no native field (nothing reads it in the port); the store is not modelled.
- GS3DStuff::unload's later steps still run in GS3DStuff::tearDown's order (WORLD_LOAD.md), as before OG-486.
- The tearDown path's condition D0s run with the K30 host's members (no `Mission::clearConditions` call), as before.
- `MissionConditionSetUsUpTheBomb` keeps its Vehicle as a script handle through the facade (`vehicleExplode`), not a raw
  pointer; the guard covers DriveWell only.

## Evidence (OG-486)

- `retail_game_object_manager_test` (`destroyGuard`, heap fixture): the guard is asked before RemoveAndDestroy and
  before each object of a Clear; a refusal leaves the object owned, linked, its category count unchanged and no D2
  heard; the objects in no list are only heard.
- `retail_world_session_assets` (`retailLoadedTeardown`, heap fixtures): a DriveWell condition over aAmbulance_01
  (list 2): RemoveAndDestroy throws OG-486 and changes nothing; a deleted condition holds no car; after
  MissionClearConditions the destroy succeeds and the adapter's read throws OG-472. With a condition over a second parked car, `beginUnload` and the session's destruction: none of
  the 3352 object D2s (43 Vehicles) meets the Mission, the Race, the scripts or a live condition. A second session on
  the same application then loads its own Mission (no condition), Race and scripts, and its GS3DStuff::tearDown Clear
  frees a car under a live DriveWell condition without a refusal.
- A probe run of `--quit-to-menu-smoke-test --retail-session` confirmed that the quit runs `unloadScriptManager`.
- Mutations (`build/reviews/OG-486/scripts/mutations.py`: 10 of 10 killed), smokes (line-identical to s150) and the
  15-case matrix (30 of 30 files identical to b150): `build/reviews/OG-486/notes.md`. Review, rebased on OG-484: smokes
  line-identical to s151, matrix 30 of 30 identical to b151 (`build/reviews/OG-486/review/review.md`). No pins moved.

# OG-485: persistent Character bodies in the vehicle world (with OG-442's car hits)

## Original logic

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

## Port

- `CityCharacterBody` (city_vehicle_physics.h/.cpp): the body above in the vehicle world's b2World (the heightmap context's
  `PhysicAttributes::s_world`, the cars' and the static bodies' world). The player's owner is the world's one PlayerTest
  identity (`playerIdentity`, category 8), which is also every car's `setDriver` identity while the player drives it (it
  replaces OG-435's per-car owner); an NPC's owner is category 5. Its Box2DUserInfo is live (the owner's Z, root height
  0, the skinned box set before a ray). `place` (Character::SetPosition's SetXForm + Refilter), `setRootVelocity`
  (updateAnimation's wake + store), `positionCm` (updatePosition), `removeCollisions` / `resetCollisions`.
- `CityVehicleWorld`: the contact host's Character records and reads (`character`, `npc`, `position`, `front`, `right`,
  `dead`, `dying`, `health`, `setTarget`, `hitByCar`, `lockPlayerControls`, `playerOnObjectKilled`, `destination`,
  `setDestination`, `runToLocationBase`) go to the body's bound
  `CityCharacterBody::CharacterBodyHost`; `speed` is the car's `Vehicle::GetSpeed` 0x307ba5. Each world frame calls the
  hosts' `beforePhysics` (a pose another owner moved is placed)
  before the fixed loop, then zeroes the player's velocity and calls `afterPhysics` (PlayerTest::UpdateSceneNode) before the
  `Vehicle::step` loop. `stepCharacters` is the frame without an advancing car (the static bodies around the player).
- `CityPlayback::characterBodies` (city_view.cpp `CityCharacterBodies`): the renderer enables them
  (`prepareCharacterBodies` in `stepFrameVehicles`): PlayerTest's body for the whole session (its group from the player's
  PhysicAttributes once it exists), each fight opponent's and the payphone attacker's from its Enable until its disable,
  removal or death (never made again after the death). The player's collisions are removed from a door action's start
  (or the seat) until it ends. `walk` sets the body's root velocity instead of moving the pose; the pose follows the body
  after the physics loop. `updateMeleeNpc` reads its body (NPC::UpdateSceneNode), zeroes a live NPC's angular and linear
  velocities (`zeroNpcVelocity`) and sets the run / walk root velocity; an NPC::Update that does not reach it still reads
  the body. `stepFrameVehicles` runs
  `stepCharacterWorld` when no car stepped the world (`OG-485: N Character-only world frames` in the probe line).
  `meleeRayWorld` uses the persistent bodies (placed and boxed first) instead of a per-ray body for a Character that has
  one. `combatRemoveCollisions` / `combatResetCollisions` and the player's hit-by-car clear reach the body. A unit-test
  playback that no renderer enabled keeps the pre-OG-485 poses; `detachedCopy` has no bodies.
- `retailCharacterHitByCar` (retail_character.h/.cpp): `Character::hitByCar` over a victim; `RetailCharacter::hitByCar`
  and the CityRender Characters use it. The CityRender player: `damagePlayer(amount, true)`, the clip on its clock,
  `playerHitByCar` (+384), the sound through `meleeSounds`, the application lrand48 stream.

## Deviations and open items

- **Open gap: the pedestrians (OG-442) are not Box2D bodies.** The SpawnPoint pedestrians stay CityPedestrianWalk poses
  (no NPC objects, OG-345); a car does not hit them through ContactListener::Add.
- **Open gap: a car hitting a CityRender fight NPC stops loudly** (`Character::getMaxHealth` of an NPC: no NPC maximum
  health; then `NPC::setHitByCar(true)`, `Character::die`, the NPC's `SetTarget(car)` and `PlayerTest::onObjectKilled`
  are unported). No matrix case hits one (`0 car hits on a Character`).
- **Deviation: CityRender's walk and run guards stay.** The velocity is set only for a step CityRender's ground contact and
  `crossesWall` accept (the original has only the bodies: the static Plane bodies are active only around the advancing
  car, and the walk speed is `opening.runSpeed`, not the run clip's root motion). The pose's Z and ground triangle are the
  height under the body's XY (kept off the ground).
- **Deviation: a dead fight NPC's body goes at its death,** not after its death clip: CityRender runs no NPC::Update for a
  dead fight NPC, so its clock never reaches -1.
- **Deviation: the bodies are created at the renderer's first prepare after the Enable** (the frame's object pass), and the
  player's collisions follow CityRender's door action rather than `getInVehicle` / the exit clips. PlayerTest +372 is the
  native PlayerTest's car state (0 without the player car clips).
- **Deviation: a Character-only world frame centres the static bodies on the player** (GS3DStuff::updateVisibility's
  camera); a car's own advance keeps OG-425's car centre.

## Evidence

- Moved values (the matrix vs b153, byte-identical to b152; three identical runs, `build/reviews/OG-485/logs`): cp25_2,
  cp26_3, cp27_4, cp28_5 (the scripts 26 / 27 / 28 vitals, fight-frame and Cooper-distance prints; cp28_5 enters
  PickupGreen instead of Viper) and cp31 (re-pinned: Randomizer 0x06eef1fb, lrand48 0xc4d401eb7dca, was 0x6c6db180 /
  0x94589bc8f4e7). The diagnostic build (`scripts/instrument.py`) with OG485_OLD_BODIES reproduces b152 and b153 over the
  whole matrix (15 of 15 cases). OG485_NO_PLAYER (the NPCs' bodies only) gives back b152's cp28_5 and cp31: those two come
  from PlayerTest's body. OG485_NO_NPC (PlayerTest's body only) moves all five, and OG485_NO_PLAYER still moves cp25_2,
  cp26_3 and cp27_4: either body alone moves the scripts 26 / 27 fight prints (notes.md). The opening digests are
  unchanged; the retry smoke's walk after the FadeIn goes from 205 to 207 cm (the fixed-step integration).
- Unit tests: city_collision `verifyCharacterBodies` (the PlayerTest and initPhysic parameters, the second PlayerTest
  refusal, the integration of 3 fixed steps with the player's velocity reset, the sleep and the root velocity's wake,
  SetPosition, removeCollisions / resetCollisions against the NPC's circle, the group, Character::hitByCar's damage, clips
  and tails, the CityPlayback walk through the body, the detached copy and the dead NPC's release); retail_character's
  hitByCar sequences unchanged. Mutations: `scripts/mutations.py`, 19 of 19 caught.
- Review (`build/reviews/OG-485/review/review.md`): NPC::Update's reset also zeroes the angular velocity (+0x48 at
  0x2ffef4, `CityCharacterBody::zeroNpcVelocity`); this moves the scripts 27 / 28 fight prints of cp25_2, cp26_3 and
  cp27_4 again (cp28_5 and cp31 unchanged). The body's host interface is `CityCharacterBody::CharacterBodyHost` (it was
  `Host`, which host_inventory merged with retail_vehicle.h's `Host`): 17 `unbound` methods (K23; only the CityRender
  path implements them, none is session-reachable, the gate stays at 10).

# OG-442: SpawnPoint pedestrians as Box2D bodies, and the NPC side of a car hit (with OG-487)

## Original logic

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

## Port

- `loadCitySpawnActors` (city_assets.cpp) decodes each tag-5 spawn metatype's Structs::NPC record into its actor
  (`CityActor::npcRecord`, `npcHealth`, `npcFaction`), as an opening placement's.
- `CityPedestrianNpc` (city_view.h): a pedestrian's NPC words from its spawn (`spawned`: +4 = objectFields[0] | 0x83 &
  ~0x10, health = the record's maximum, +356 / +236 / +260 clear), in `CityRender::SpawnPose::npc`.
- `CityPlayback` (city_view.cpp, `CityCharacterBodies::pedestrians` by slot; no second body type, the `Entry` with
  `pedestrian` set): `spawnPedestrianBody` at the spawn (updateCitySpawns' spawn lambda: initPhysic, after PlayerTest's
  body), `releasePedestrianBody` at the despawn (`walkCitySpawns`' despawn hook), at the checkpoint restore's
  ClearAllSpawnInstances and at the pursuit fixture's officer reset, `pedestrianBodyUpdate` at the start of the
  pedestrian's list-0 update (sync, read back, the live velocity reset), and `CityPedestrianWalk::advance(..., body)`:
  the walk's step becomes the body's root velocity (step per second, m/s) and the pose moves only at the next read back.
  The renderer resolves a slot to its pose and words through `CityPlayback::pedestrian` (`bindCityPedestrians`).
- The car hit's NPC branch for a pedestrian: `Entry::setTarget` (NPC::SetTarget with the cop alert draw),
  `Entry::hitByCar` over `CityPedestrianHitByCar` (maximum health from the record, `NPC::applyDamage` with
  `notifyAttacked`'s SetTarget and EvNPC 9 through the session's AIManager, the clip kept in the words,
  `NPC::setHitByCar(true)` with `recordRanOverPed` bound to CityRender's AchievementManager), the ContactListener reads
  (+428, +356, no path, health, dying / dead, front / right / position) and `setDestination`'s stores. The
  WantedLevelManager forwarder reads a pedestrian EvNPC subject's +428 (`pedestrianNpcCategory`).
- `PlayerTest::onObjectKilled`'s NPC branch is shared: `retailPlayerOnKilledNpc` (world_host_player_frame.cpp) over
  (+428, +4) is what `retailPlayerOnObjectKilled` calls; `Entry::killedByPlayerVehicle` uses it for a pedestrian and a
  fight NPC (the lines on CityPlayback's SoundManager queue, EvPlayer through `playerEvent`).
- Probe line: `OG-442: N pedestrian bodies (M made); K car hits on a pedestrian.`

## Open gaps (they stop loudly)

- **`NPC::die` of a pedestrian a car killed** throws (Character::die's death clip, blood puddle and recordDeath, EvNPCDeath,
  EvNPC 14, Item::drop of the cash and weapon are not in CityRender). The fight NPC's `Character::die` stays unported too
  (OG-485's throw), so `onObjectKilled` is reached only by the unit tests.
- **The pedestrian's `NPC::Update` after a car hit** throws: the hit clip, `setHitByCar(false)`'s EvNPC 21 at its end and
  the controller's reaction to EvNPC 9 need the pedestrian AI (CityPedestrianWalk stands in for its controller).
- **A fight NPC's `SetTarget(car)`** still throws (MeleeState::target names a Character; the combat AI over a car target
  is not ported), which is the first callee of a car hit on a fight NPC.
- **A shot that meets a pedestrian's body** (`meleeRayWorld`'s CastRay) throws: shooting a SpawnPoint pedestrian is not
  ported.
- **`Character::setDestination` on a pedestrian** is stored but CityPedestrianWalk does not read it (the stand-in walk).
- **The camera centre (OG-487)** stays as OG-485 left it. `GS3DStuff::updateVisibility` 0x2dd7e1 reads
  `CameraManager::getCamera()` (0x2dd82a..0x2dd83c) and keeps the collision bodies of the camera's renderable nodes
  (DestroyBody 0x2ddada for the others): one camera-derived set for every frame, not a box around a point. The port's
  9000 cm box (OG-425) around the advancing car, or the player in a Character-only frame, is an approximation either
  way; moving both to the camera eye would still be a box, so it is left for a port of the renderable-node test.

## Evidence

- Moved values (the matrix vs b154; three identical runs, `build/reviews/OG-442/logs`), all with rc 0 and no car hit on a
  pedestrian (`OG-442: ... 0 car hits on a pedestrian` in every case; 0 to 49 pedestrian bodies made per case):
  - cp25_2: script 26's guard shot misses (0 vitals lost; b154 40 and a hit), script 27 288 vitals before the shop, 669
    fight frames with 144 of 500 lost (b154 248, 558, 96), script 28 356 vitals before the shop, 244 title frames, 120 of
    500 lost (b154 404, 243, 200), and the probe counts (AI traffic world steps 3907 / 4280, Character-only frames 1687 /
    1227, released-car checks 3615 / 3503, 973 / 972 FadeOut frames).
  - cp26_3: script 28 200 of 500 vitals lost (b154 172), AI traffic world steps 2055 (2054), list-0 walks 1531 (1529).
  - cp27_4: script 28 881 fight frames with 192 of 500 lost and 6 armed shots (b154 1072, 240, 7), probe counts.
  - cp33: AI traffic world steps 186 (b154 184). cp36: AI traffic steps 344 (334), Character-only frames 185 (88).
  - The other ten cases are byte-identical to b154 apart from the new probe line.
- Attribution (`scripts/instrument.py`, a diagnostic build that reads its toggles at run time):
  `OG442_NO_PEDESTRIAN_BODIES` (no pedestrian body) reproduces b154 on 15 of 15 cases. `OG442_GHOST_PEDESTRIANS` (the
  bodies without collisions: the walk through the body and its integration only) reproduces b154's cp25_2 and cp26_3 and
  the script prints of cp27_4, and the OG-442 build's cp33: the scripts 26 / 27 / 28 moves come from the pedestrians'
  bodies touching the player, the fight NPCs and the cars; cp33's AI traffic count from the body integration (the pose
  one world frame behind the walk); cp36 moves with both.
- Smokes: every smoke rc 0 and byte-identical to OG-485's (`build/reviews/OG-485/logs/s_new4`) apart from the new probe
  line (the continue smoke: 20 pedestrian bodies made, 0 car hits); the opening digest 0x51cf5fe1673f877f, the retail
  session (369 frames, 0x19f2e91478d27796 / 0x34cf3e141d84bb0e) and the retry smoke's 207 cm are unchanged.
- Unit tests: city_collision `--vehicles` `verifyPedestrianBodies` (heap fixtures): the NPC record's spawn words, the
  initPhysic body (category 4, own group, SetMassFromShapes, at the spawn point) and the second-spawn refusal; OG-487's
  angular reset (`CityCharacterBody::setAngularVelocity` / `angularVelocity`, `zeroNpcVelocity`, a live pedestrian's
  NPC::Update resets both velocities, a dead one's does not); the walk through the body (pose kept, 1 m/s root velocity,
  15 fixed steps read back); the host calls of a car hit (damage 29, clip 19, +356 0x400, recordRanOverPed, EvNPC 9 with
  its +428, no draw; +4 bit 2 clear: no damage; at 80 km/h the NPC::die stop; the NPC::Update stop after a hit);
  setDestination's stores; a cop's alert draw for every remainder and no second draw; onObjectKilled's lines and
  EvPlayer states for a cop and a pedestrian; the despawn's release and the stop for a body gone before its despawn; and
  the seated retail car driven into two pedestrians at 30..45 km/h through the world's ContactListener::Add (the first
  without +4 bit 2: its +260 is characterVehicle's own SetTarget). Mutations: `scripts/mutations.py`, 22 of 22 caught.

# OG-489: a car hit and a shot on a SpawnPoint pedestrian to their end (completes OG-442)

OG-442 stopped at NPC::die, at the NPC::Update after a car hit, and at a shot meeting a pedestrian's body. OG-489 ports
those paths for the CityRender SpawnPoint pedestrians. After it, a car hit (lethal or not) and a shot on a pedestrian run
to their end without throwing: the hit clip, lying down, the get-up, NPC::die's drops, the dead body's release, the fade
and the despawn.

## Original logic (ARM, `build/reviews/OG-489/arm`)

- **NPC::Update 0x2ffe0d** (`NPC_Update.txt`), on CityRender's path:
  - 0x2ffeac: Character::Update 0x2f405d. With health 0 and neither +236 0x4000 nor 0x2000, it calls vt die(true).
  - 0x2ffee4..0x2ffefc: the velocity reset (OG-487). With +356 0x80, 0x2ffeea branches to 0x300470, which calls
    NPC::_detect 0x2ff181 and branches back to 0x2ffeec. The reset at 0x2ffeec..0x2ffefc runs either way, so the
    OG-442 review's 0x80 condition on it is not in the code, and nothing changed.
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

## Port

- `CityPedestrianNpc` now carries a `CityMeleeState` (the +4, +356, +236 words, the Character clock, +448 and the
  Character target), +260 when it is a car, +420 (`cleanTimer`, -5000) and the fade alpha. Its token is the
  CityMeleeState's address, as a fight NPC's is. MeleeNpc resolves pedestrians by token and by name ("pedestrian:<slot>"),
  so the ported NPC code (retailNpcDie, retailCharacterShooted, retailCharacterSwitchAnimation) runs over them.
- `CityPlayback::updatePedestrian` is the NPC::Update of a pedestrian, in the original's order. `vulkan.cpp`'s list-0 hook
  calls it; it despawns the slot on forceDespawn, and the stand-in walk runs only where the AI part does. The draw uses
  `cityPedestrianClip` (the clock's clip while a clip of NPC::Update's own holds the pedestrian).
- `CityPedestrianHitByCar::die` is retailNpcDie(false). `MeleeNpc::npcCharacterDie` is retailCharacterDie, with
  recordDeath through `CityPlayback::recordNpcDeath` (`RetailAchievementState::recordNpcDeath`). `raiseNpcDeath` and the
  pedestrian EvNPCs go through the session's AIManager.
- `cityNpcIsUnderCar` (NPC::isUnderCar over the hull corners plus the 50 cm margin). `CityCharacterBody::lastHitVehicle`
  maps +196 to the RetailVehicle. A car that leaves the world while a Character's +196 names it becomes the world's
  `goneVehicle` owner. That stands for the original's disabled, despawned pooled Vehicle (getCollisionRect leaves the
  zeroed corners).
- CastRay notes the pedestrians' persistent bodies, so a shot's owner is the pedestrian (Character::shoot's shooted).
- `NPC::SetTarget` on a pedestrian (`cityPedestrianSetTarget`) takes a car or a Character. The cop test and its alert line
  are shared with RetailNpc (`retailNpcIsCopMetatype`, `retailNpcCopAlertSound`).
- The spawn actors load the clips their NPC code selects (`cityPedestrianClipNames`: 17..21, 36, 42, 84..86, 162, 164,
  165, 175).
- Smoke: `--pedestrian-hit-smoke-test`. The Continue smoke's script 18 Hummer is driven into a live spawned pedestrian
  while WaitCheckpointCar holds the program. One labelled harness shortcut places the pedestrian in the car's path; the
  rest is the game's own path. The first hit is under 50 km/h and ends in the get-up. The second is at 50 km/h or more
  and runs NPC::die, the dead release, the fade and the despawn.

## Not ported, or different (open items)

- **Dropped Items are records only (`CityPlayback::droppedItems`).** CityRender has no GOM Item lists, Item scene pools,
  billboards or GS3DStuff pickable vector. A dropped cash or weapon Item is neither drawn nor collectible. This is the
  smallest faithful representation: the pickup metatype, the position and the amount. (OG-490: real Items, see
  "OG-490".)
- **The fade alpha and the blood puddle are recorded, not drawn** (`fadeAlpha`, `CityMeleeState::bloodPuddle`). The
  pedestrian is drawn opaque until its despawn. (OG-490: drawn, see "OG-490".)
- **NPC::UpdateCarPosIfUnderWheel's wheel lift is not ported.** CityRender keeps no skinned box for a Character
  (`Entry::box` is set only for a CastRay), so no wheel is lifted over a body.
- **The under-car damage is unreachable in CityRender.** It needs one NPC::Update with more than 999 ms elapsed, because
  the down return zeroes +448 every frame while +196 is set. That is the original's own logic. CityRender's walk caps a
  frame's elapsed time at 250 ms (`cityPedestrianWalkElapsedMs`), so the damage, and the throw for a car that left the
  world, are reached only by the unit test's 1000 ms update.
- **The hit clips' root motion** was not modelled: the pose stayed where the body was and the fall was drawn up to 2.3 m
  from it. (OG-696: it moves the body, see COMBAT.md "OG-696".)
- **A fight NPC's SetTarget(car) still throws (OG-442).** It needs a car target in MeleeState and the combat AI over it.
  It is a car hitting a fight NPC, not a pedestrian, so it is outside this ticket. (OG-487: ported, see "OG-487".)
- **The player's own car-hit clip 19 is not in the player's combatClips** (OG-485's path, not a pedestrian's).
  (OG-487: ported, see "OG-487".)
- **Character::Update's death-water test** is the walk's (a pedestrian stays on walkable navigation).
- **NPC::Update's +356 0x2000 / 0x40 / 0x80 / 0x100000 branches** need a controller, a script or a vehicle entry, and no
  SpawnPoint pedestrian has one. They throw (`logic_error`) if ever set.

## Evidence (`build/reviews/OG-489/logs`)

- Unit tests (heap fixtures): city_collision `--vehicles` `verifyPedestrianBodies` covers these paths:
  - A hit under 50 km/h, run frame by frame: the 19 clip in 38 frames, then down with the collisions removed, +196
    cleared, the 164 after 3008 ms, and the idle 36 after 43 more frames, with resetCollisions and EvNPC 21. Then the
    walk resumes.
  - A direction-8 hit (no clip): the pedestrian stands with +356 0x400.
  - A lethal hit: NPC::die(false) with 0x4000, recordDeath, the puddle, EvNPC 9 then 14 and the cash drop. The clip ends
    at speed 2, the body is released at -1, the fade starts after 5 s and the despawn comes at alpha 0.
  - A cop killed by a car drops its Beretta (pickup 9) at its position, then its cash 50 cm along y.
  - The car driven into a pedestrian through ContactListener::Add: +196 names the car. Under the car the pedestrian stays
    down over 16 ms frames; one 1000 ms update deals the 29 damage; away from the car it gets up.
  - `verifyArmedNpc`: an armed fight NPC's shots meet a pedestrian. Three Beretta hits, the flinch, SetTarget(shooter),
    die(true) at the next NPC::Update, the release, the fade and the despawn.
- Mutations: `scripts/mutations.py`, 29 of 29 caught (`mutations.log`, `mutations_rerun.log`).
- `--pedestrian-hit-smoke-test` on the real assets from a fresh save: rc 0 and three identical runs. A 25 km/h hit left
  health 71 and the pedestrian got up. A hit at 50 km/h or more killed the pedestrian: 1 dead body released, the fade
  despawn, 1 dropped Item (the PedMan cash).
- Matrix (15 cases): byte-identical to the OG-442 reviewed logs apart from the new `OG-489:` probe line (all zero
  counts). Against b156, only OG-442's documented moves differ (cp25_2, cp26_3, cp27_4, cp33, cp36). OG-489 moves no pin.
- Smokes: every smoke rc 0 and identical to OG-442's reviewed `s_r1`, apart from the probe line and the frame-timing
  lines.

# OG-487: a car hitting a fight NPC or the payphone attacker (completes OG-442 / OG-489)

Before OG-487 a car (the player's or AI traffic) that hit a CityRender mission fight NPC or the payphone attacker threw
(`meleeUnported`: a fight NPC's `SetTarget(car)`). The NPC side of the hit now runs the same ported code as a SpawnPoint
pedestrian's (OG-489), over the fight NPC's words.

## Original (`build/reviews/OG-487/arm`)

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

## Port

- `CityMeleeState::vehicleTarget` / `vehicleTargetMaxHealth`: +260 when it is a car (it replaces OG-489's
  `CityPedestrianNpc::target`, so pedestrians and fight NPCs share it). The pointer is the car's identity, read only through
  `CityVehicleWorld::vehicleOf` (address compare) while the car is in the world; a car that left the world is the
  repaired pooled Vehicle (alive, health = the stored maximum).
- `cityNpcSetTarget` (generalized from OG-489's `cityPedestrianSetTarget`) is NPC::SetTarget for every CityRender NPC;
  `MeleeNpc::npcSetTargetCar`: the player's held car (`cityPlayerHeldVehicle`, PlayerTest::getVehicle) is the player's
  token (as CityFightAi::toMelee maps it), any other car the car token. `CityActor::npcMetatype` is the fight NPC's
  GetMetatype (CityMetatypeCatalog::find of its name) for isCop.
- MeleeNpc answers a car token: category 3, Vehicle::isDead, health, LevelObject +4, position, Vehicle::getDriver,
  Vehicle::shooted (the player's car: the CityPlayback car's applyDamage).
- `Entry::hitByCar` for a fight NPC / the payphone attacker: max health from record fields[6]; applyDamage is
  `meleeNpcApplyDamage` (one body for punched, shooted and hitByCar; held at 0) plus `meleeNotifyAttackedByCar`; die is
  retailNpcDie(false); setNpcHitByCar is `cityNpcSetHitByCar`.
- `cityNpcDownUpdate`: NPC::Update's down part, shared by pedestrians and fight NPCs (`updateMeleeNpc`).
- `updateFightNpc`: a dead fight NPC / payphone attacker with +236 0x6000 still runs `updateMeleeNpc` (the clip to -1);
  +356 0x400 routes to `updateMeleeNpc` before the scripted-melee / ranged models.
- The draw shows the melee clip while `cityCarHitClipShown` (alive: +356 0x400; dead: +236 0x6000).
- `cityMeleeClipNames` gains 17..21 (`car_hit_back01`, `car_hit_back02`, `car_hit_front`, `car_hit_left`,
  `car_hit_right`), so the player and the fight NPCs load them. `updatePlayerReaction` ports PlayerTest::switchAnim's
  17..21 case and PlayerTest::Update's 164.
- CastRay (`meleeRayWorld`): an owner that is a car of the vehicle world is its Vehicle (the player's occupied car is
  PlayerTest::getVehicle's token); bodies with removed collisions (a down fight NPC, the seated player) stay in the ray
  world (CastRay reads every shape its segment meets; canSeeLevelObject skips the zero filter itself).
- Probe line: `OG-487: N car hits on a fight NPC; N fight NPC deaths; N fight NPC get-ups.`
- Smoke: `--pedestrian-hit-smoke-test` also drives the Continue smoke's Hummer into the next checkpoint's LocoGuard
  (`cityFightNpcHitSmoke`). One labelled harness shortcut places the NPC ahead of the car; a 25 km/h hit, the get-up,
  then a hit at 50 km/h or more that kills it.

## Not ported, or different (open items)

- **A car target that left the vehicle world: LevelObject::GetPosition, Vehicle::getDriver and Vehicle::shooted throw**
  (`logic_error` / `meleeUnported`). The original's despawned pooled Vehicle keeps a position and driver the port no
  longer has. Unreachable in CityRender: the combat AI reads a car target's position or driver only from
  NPC::attackCurrentTarget, and GuardController::onEvent 21 retargets the player at the get-up end; a CastRay never
  meets a car that is not in the world.
- **The dead fight NPC's body is released at death** (OG-485's rule: never made again after the death), not at the end
  of its clip as for a pedestrian.
- **A fight NPC whose target is the player's car holds (npcGoToVehicle, COMBAT.md OG-415)** as before.
  The payphone attacker (record +428 6: Enable adds no controller, so no GuardController takes its EvNPC 21) keeps
  the car of a hit by any car but the player's held one as +260 after its 164 get-up; unarmed, NPC::attackCurrentTarget
  then reaches goToVehicle (category 3) and the port holds it there until a punch or shot retargets it (reviewer note).
- **The dead fight NPC stays drawn in its car-hit clip's last frame** (CityRender has no fade for fight NPCs).
- The unit test's player-on-foot hit uses a car record with `occupied = false` (the harness's only way to hit the player
  on foot with the fixture car).
- **The CastRay change for bodies with removed collisions is not caught by a unit mutation.** The fixture cannot put
  such a body in an armed NPC's line of fire with an outcome the original fixes: a down NPC's lying box is under the
  ray, and the seated player's body stays where the seat began (the fixture moves it away). The change is required by
  Character::shooted's own 162 flinch of a down NPC (OG-489) and stops the "CastRay: a body owner that is no CityPlayback
  Character." throw.

## Evidence (`build/reviews/OG-487/logs`)

- Unit tests (heap fixtures): city_collision `--vehicles` `verifyFightNpcCarHits`:
  - SetTarget of the player's held car names "Player"; of another car stores the Vehicle and its maximum health.
  - A hit under 50 km/h: damage 29 (record max 100), clip 19, +356 0x400, recordRanOverPed, NPC::notifyAttacked's
    SetTarget(car) and EvNPC 9 (GuardController 3 -> 8); 38 clip frames, down 188, the 164 get-up in 43, EvNPC 21
    retargets "Player".
  - A lethal hit: NPC::die(false) (0x4000, recordDeath(5, false), EvNPCDeath, the cash 69), the controller removed,
    killedByPlayerVehicle (no line, state 1), the dead clip to -1 at speed 2.
  - A cop-named fight NPC: the alert line at its first SetTarget, recordDeath(5, true). No +4 bit 2: no damage, no
    notify. A ranged-model NPC: the car-hit clip runs in NPC::Update.
  - The car driven into a fight NPC through ContactListener::Add: +196, down under the car over 16 ms frames, one
    1000 ms update deals 29, away from the car it gets up.
  - An armed fight NPC's Beretta shot meets the seated player's car (Vehicle::shooted: car health -40, player 300).
  - The payphone attacker killed by a car: its clip to -1 through updateFightNpc.
  - The player on foot: health 271, clip 19, 38 frames, then 164; the hit-by-car flag cleared.
- Mutations: `scripts/mutations.py`, 18 of 19 caught (`mutations_final.log`; the missed one is above).
- `--pedestrian-hit-smoke-test` on the real assets from a fresh save: rc 0 and three byte-identical runs. A 25 km/h hit
  left LocoGuard_00 health 71 (clip 17) and it got up (AI state 8); a hit at 50 km/h or more killed it (clip 19
  ended); probe `OG-487: 3 car hits on a fight NPC; 1 fight NPC deaths; 2 fight NPC get-ups.`
- Smokes: every smoke rc 0 and identical to the base's apart from the probe line, the fight-NPC lines of the
  pedestrian-hit smoke and the frame-timing lines.
- Matrix (15 cases): identical to orch b159 apart from the new `OG-487:` probe line (all zero counts). No pin moved.

# OG-490: CityRender Item pickups, the dead-body fade and the blood puddle (completes OG-489)

NPC::die's dropped Items (cash, weapons) are real Items of a CityRender item world, drawn and collected with the
original's effects. The dead pedestrian's fade and its blood puddle are drawn through the city Vulkan pipeline. The
OG-489 records (`CityDroppedItem`, `CityPlayback::droppedItems`) are gone.

## Original (`build/reviews/OG-490/arm`)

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

## Port

- `retailItemDrop` (`world_host_npc_combat_binding.cpp`): the one Item::drop body. The retail session's
  RetailWorldNpcCombat::dropItem and CityRender's item world both call it.
- `world_host_gs3d.cpp`: the K27 pickup callees (`isUsable`, `add`, `playPickupSound`) call the RetailItem methods
  (OG-348). They were strict stops. `retailItemPickup` is Item::pickup 0x2fcff9; RetailWorldGs3d::pickup uses it.
- `world_host_kinds.cpp`: `retailItemAnimate`, `retailItemPlaceBillboard`, `retailItemShowBillboard`, the kinds host's
  Item scene bodies as free functions, shared by RetailWorldKindsHost and the item world.
- `retailGameObjectDespawn` takes a RetailLevelObjectLock (the item world's lock is no RetailLockInstance).
- `city_items.h/.cpp`: `CityItemWorld`, a mini-world over the retail code (the CityVehiclePhysics::Impl precedent):
  RetailLevelObjectTables, a RetailScenePoolManager, a RetailGameBillboardFactory, a RetailGameObjectManager with
  CityRender's metatype catalog, and the material renderers. Its RetailGameObjectFactory makes Items only (any other
  kind throws). It answers RetailGs3dWorld for `retailGs3dCheckForDespawn` and `retailGs3dCheckPickableProximity` from
  the renderer's `CityItemFrame`. Item::pickup's callees are the renderer's RetailItemPickupHost.
  - `updateObjects`: GS3DStuff::update's list-1 loop and list-0 walk over the item lists.
  - `checkPickableProximity`: at the end of the fight frame, after `stepFrameFight`.
  - `drawList`: each pool's grabbed nodes. A glow runs CustomBillboardSceneNode::OnAnimate's camera-facing rotation; the
    rest runs ISceneNode::OnAnimate. Each scene goes through retailActorSceneDrawList. A puddle is drawn only in a frame
    where CityRender placed its Character.
  - `showBloodPuddle` / `removeBloodPuddle` / `placeBloodPuddle`: the Character functions above. CityRender has no
    Character root node, so the puddle's absolute matrix is the spawn mesh's root (`citySpawnRootMatrix`) times its
    local transform. A fading NPC sets type 25 on the puddle's materials and its alpha on material 0.
  - `clearLevel` (restoreOpeningCheckpoint): GS3DStuff::tearDown's GameObjectManager::Clear and
    SceneNodeManager::tearDown, then the load's Character::loadBloodObjects.
- `vulkan.cpp`: `cityItemFrame` is the renderer state the rows read, taken at each call (`CityItemFrame`). The camera
  comes from `city.camera.manager`; the wanted level from `city.wanted`; the outer civilian centre from the spawn frame.
  Seated in an occupied car sets `+240 0x400` and gives the vehicle position. `CityRenderItemHost` is Item::pickup's
  RetailItemPickupHost. Cash goes to `addCityPickupCash` (the reward message and a saturating add). Health and armour go
  to the playback. The achievements record dropped cash, armour and health packs. The sound is played with
  `cityMissionAudio`. The item rows run after the spawn walk in `captureCitySpawnFrame`, when gameplay is live. Their
  surfaces are reserved with the city textures.
- The fade: a fading spawn NPC's surfaces are drawn as copies with `CityMaterialMode::textureVertexAlpha` (type 25), and
  the first surface of each CitySurfaceNode gets the alpha (`setAlpha(alpha, 0)`).
- `retailActorSceneDrawListWithoutLights` (`retail_actor_scene_draw.cpp`): the switch-off list with the collected 'lght'
  nodes left out and returned to the caller (see open items).
- `city_view.cpp`: NPC::die's dropItem and Character::die's showBloodPuddle go to `CityPlayback::itemDrops`. Both throw
  when no item world is bound; `despawnCitySpawnSlot` removes the puddle. `CityPlayback::detachedCopy` leaves
  `itemDrops` unbound (OG-490 review), so a copy's NPC::die cannot create Items or grab puddles in the renderer's world.

## Not ported, or different (open items)

- Weapon Item pickups: done by OG-493 (below). Without a payphone route CityRender builds no WeaponManager, and a
  weapon Item's pickup is still counted once per Item (`unboundWeaponPickups`, "Item::pickup 0x2fcff9 of a weapon Item
  (type N: WeaponManager)") with the Item kept.
- **The blood puddle's ambient light is not registered.** blood_puddle.bdae has an "ambient-environment-light" node.
  CLightSceneNode::OnRegisterSceneNode 0x259335 / render 0x2596e1 (the driver's dynamic light) have no city Vulkan path,
  so retailActorSceneDrawListWithoutLights leaves the node out and counts it (`unregisteredLights`). The drawn surfaces
  are the original's.
- **Fight-NPC puddles are not placed or drawn.** Only SpawnPoint pedestrians have a CityRender root matrix
  (`citySpawnRootMatrix`). A fight NPC's puddle is grabbed and removed as in the original, but it is not drawn.
- **The NPC shadow is not drawn** (`shadowHidden` is still only recorded).
- **The item rows run after the spawn walk, not inside the one list-0 walk.** CityRender's spawn and fight objects are
  not in the item world's lists. One order difference remains: an Item that NPC::die drops inside the walk
  (Character::Update's die(true), 0x2ffeac) gets its first Item::Update from the list-1 loop of the same update. The
  original's list-1 loop has already run by then, so its first Item::Update comes one update later. A car hit's
  NPC::die runs in the vehicle step, after the item rows, as in the original.
- **SceneNodeManager's per-frame pool update and reclaimGarbage are not run** for the item world's pools.
- **SetAlpha's "material 0 of each mesh node" uses the first surface of each CitySurfaceNode.**
- **The Item clock is the gameplay clock** (`payphoneGameplayMs`).
- **Revive and the mission failure do not clear the item world** (OG-491's code). The checkpoint restore clears it.

## Evidence (`build/reviews/OG-490/logs`)

- Unit tests (heap fixtures): `city_items --assets` (tests/city_items.cpp) on the real assets:
  - Item::drop(16, p, 26): one unlocked cash Item of 26 in list 1; hidden 5001 from the camera, shown at 4000 into
    list 0 with its model and its transparent collectible_glow surface drawn.
  - The foot pickup: 150 away no, 99 yes (addCash(26, 3000), recordDroppedCash(26), sound 147, the Item destroyed).
    In a car: 301 away no, 299 yes.
  - The despawn: 2999 from the outer centre stays, 3000 goes (Item category limit 9000000).
  - Item::drop(8): the BerettaWeapon Item (metatype 9, type 4, 12 rounds); its pickup without a WeaponManager is
    counted once and the Item stays.
  - clearLevel destroys every Item.
  - The puddle: shown at (0, 0, -13); not drawn before CityRender places it; placed under a root at (500, 600, 70) it
    is at (500, 600, 57); faded, every surface is type 25 and transparent with alpha 100 on material 0. Its
    ambient-environment-light is counted as left out. Removed: hidden, not drawn, still held by its pool; the next
    show grabs a second node.
- `city_collision` (`--vehicles`, fight suites): NPC::die's drop and puddle go to `CityPlayback::itemDrops`
  (`CityItemDropRecorder`).
- Mutations: `scripts/mutations.py`, 20 of 20 caught (`mutations.log`, `mutations_rerun.log`: the pool-return
  mutation was missed at first and caught after the test was strengthened).
- `--pedestrian-hit-smoke-test` on the real assets from a fresh save: rc 0 and three identical runs. The dead
  pedestrian dropped a cash Item of 36. The car was over the body, so the 300 box picked it up in the same update:
  cash 5000 -> 5036. The fight NPC's cash was picked up too; its Beretta Item despawned.
- Smokes: every smoke rc 0. Each is identical to orch s161 (or OG-487's logs for the smokes s161 does not have),
  apart from the new `OG-490:` probe line and the pedestrian-hit smoke's OG-490 line.
- Matrix (15 cases): identical to orch b161 apart from the new `OG-490:` probe line (all zero counts; cp33_lost prints
  no probe lines). No pin moved.

# OG-493: CityRender weapon Item pickups (the Player's WeaponManager)

A dropped weapon Item (OG-490) is picked up with Item::add's weapon effects. CityRender's Player now has the
WeaponManager the original keeps at Application +0x50: the retail session's `RetailWeaponManager` and `RetailWeaponState`
(WeaponManager.cpp, Weapon.cpp), with no second implementation.

## Original (`build/reviews/OG-493/arm`)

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

## Port

- `city_items.h/.cpp` `CityPlayerWeapons`: a RetailWeaponManager over CityRender's owners (`Owners`: the metatypes.gmap
  weapon records, the RetailWeaponManagerHost PlayerTest reads and CHudManager::toggleWeaponSelector, the
  RetailWeaponHud, the AchievementManager). Its RetailWeaponObjects makes each Weapon as a `RetailWeaponState` loaded
  from its record (Weapon::Load's scalar part, `loadScalars`, as CityPlayback's NPC guns), locked as new Weapon(4)
  leaves it; `clean` destroys them. The context word (PlayerTest +0x1ac) is 0. `load` is init + setPlayer, `reload` is
  clean + load. `hudSwitchWeapon(id)` / `hudSwitchWeapon()` are `retailHudSwitchWeapon` (CHudManager::switchWeapon).
- `vulkan.cpp`:
  - `CityRenderWeaponsHost` (RetailWeaponManagerHost and RetailWeaponHud): the CHudManager (`city.hud`)
    toggleWeaponSelector, `weaponSelector.setWeaponAnim`, `ammo.setWeapon`; PlayerTest +0xf0 bit 0x400 and getVehicle
    from the seated car (the only bit isWeaponUsable reads); +0x1fc[0] is `playback.playerArmor`.
  - GS3DStuff::load step 9 runs after `prepareCityTextures` (the CHudManager exists from there), when the opening has
    its payphone route (the weapon records). `restoreOpeningCheckpoint` runs the reload's clean + init after the item
    world's clearLevel, with CHudManager +0x9c Ammo cleared first (OG-476: the original's pointer dangles, unread).
    The achievements restored from the checkpoint then overwrite stat 28, as SaveGame::LoadAndApply does after load.
  - `CityRenderItemHost`: the K27 weapon callees (getWeaponInList, Weapon::isLocked / unlock, getWeaponLimitedTo,
    getCurrentWeapon, getWeaponType, getAmmo, setAmmo with context -1, CHudManager::switchWeapon(int)) reach
    CityPlayerWeapons, as RetailWorldKindsHost's reach the session's manager. `cityItemFrame` sets
    `weaponManagerBound` once the manager is loaded, so CityItemWorld runs `retailItemPickup` for weapon Items.
  - `CityReviveHost`: lockAllWeapons and switchHudWeapon reach CityPlayerWeapons (they were counted as unbound; the
    retry smoke's unbound list loses "WeaponManager::lockAllWeapons 0x3319a1 x1").
  - The smoke summary prints an `OG-493:` line (weapon Item pickups, unlocked weapons, current weapon type, ammunition,
    counted gun switches).

## Not ported, or different (open items)

- (OG-496: resolved for the 1-handed guns, see "OG-496" below.) **CityRender's Player cannot use the gun it picked up.** After a pickup the WeaponManager holds the gun as current
  (as in the original), but CityRender's Player has no PlayerTest gun path: it keeps attacking, locking targets and
  drawing with Fists, and no gun scene hangs from its hand (Weapon::Load's model is not built: LevelObject +16 is NULL,
  so WeaponManager::setWeapon's `primary || type == 0` test attaches nothing). Each CHudManager::switchWeapon that
  leaves a gun current is counted (`CityPlayerWeapons::gunSwitches`, copied into `missionUnboundCalls` as
  "CHudManager::switchWeapon 0x323d19 / 0x3238ad to weapon type N: the city Player holds no gun scene and attacks with
  Fists (no PlayerTest gun path)").
- **The rocket launcher Item throws.** Its pickup (type 8: addWeapon(7)) switches to the projectile weapon, and
  WeaponManager::swapWeapon's Weapon::reloadRocket makes a Rocket (CreateGameObjectFromMetatype(126)), which CityRender
  does not own: the pickup stops with a logic_error naming it. No smoke or matrix case reaches it; the unit test does.
  OG-493 review: not reachable in CityRender play. Only an NPC holding weapon 7 (the RPG, metatype 123, whose +4 0xb
  has Weapon::dropsOnNPCDeath's bit 8) drops this Item. No NPC record in the cityparts levels has weapon 7 (their
  NPC::Load word 10 is 0..5), and the only NPCWeapon(.., 7) in allscripts.gmap is script 41's Abuelita_00, a script
  CityRender does not play. Weapon 8 (the Sniper, Item type 9) is given only by scripts 46, 51, 65 and 66, which
  CityRender does not play either.
- (OG-496: the scene commands now run, see "OG-496" below.) **LimitToWeapon is still dropped, so Item::addWeapon's limit test always passes.** CityRender drops the script
  commands 80 / 81 (CHudManager::limitToWeapon 0x323cdd; MISSIONS.md), and the scripts it plays have LimitToWeapon(0)
  windows (for example script 20 command 10, script 26 commands 5..28 and 36..48, script 36 commands 12..61). Inside
  such a window the original unlocks a picked-up gun without the HUD switch. CityRender's getWeaponLimitedTo stays -1,
  so the gun becomes current, and the switch is counted as above. The limit's own CHudManager::switchWeapon() and
  grayOut are not run either. The pedestrian-hit smoke places script 26's guard with a harness shortcut; script 26
  meets that guard at commands 31..34, outside its windows, where the original also switches.
- **The walking HUD's weapon button and ammo are not drawn** (CityRender draws no walking HUD components); their
  CHudManager state is set.
- **The checkpoint save has no weapon blocks.** OG-492's CityRender save still leaves out blocks 2 / 3 / 13 (now
  sampleable from CityPlayerWeapons); the restore re-inits the manager (all weapons but Fists locked, no ammunition).
- **GS3DStuff::load's category-4 level Weapons** (`WeaponManager::addWeapon` 0x3315c5, which adds their clip sizes) are
  not added: CityRender loads no level Weapon objects. Item::add reads no clip size.
- The busted Revive's keepWeaponsCost still throws (CityRender has no busted path), and no CityRender cheat row reaches
  this manager. CityRender's weapon shop unlocks its weapons in this manager (OG-717).

## Evidence (`build/reviews/OG-493/logs`)

- Unit tests (heap fixtures), `city_items` (tests/city_items.cpp):
  - Synthetic weapon records: init (20 Weapons, Fists unlocked: stat 28 = 1, selector hidden, no ammunition, no
    limit); Weapon::unlock (stat 28 bit 1, selector shown); CHudManager::switchWeapon(1) (current 1, setWeaponAnim(1),
    Ammo::setWeapon, one gun switch counted; back to Fists not counted); the Rocket stop; CHudManager::switchWeapon()
    on foot and seated (weapon 8 skipped in a car); Revive's lockAllWeapons + switchWeapon() (stat 28 back to 1, no
    ammunition, Fists); the reload (fresh locked Weapons, 20 objects).
  - `--assets` (real metatypes.gmap weapon records, real Items through RetailItem): the BerettaWeapon Item (metatype 9,
    12 rounds) unlocks weapon 1 and switches to it, ammunition 12, sound 143, the Item destroyed; a second Beretta
    unlocks the double Beretta (2) without a switch (24 rounds); a third adds only its rounds (36); the AK47 Item
    (Item::drop(0) -> 1) under a weapon limit is unlocked without a switch (64 rounds); the shotgun Item (128 -> 129)
    switches to weapon 4; the rocket launcher Item (123 -> 124) stops at its Rocket.
- Mutations: `scripts/mutations.py`, 16 of 16 caught (`mutations.log`).
- `--pedestrian-hit-smoke-test` (extended): the LocoGuard the car kills drops its Beretta Item under the car, and the
  300 box picks it up: weapon 1 locked -> unlocked, current weapon type 1, ammunition 0 -> 12. Before OG-493 the Item
  was counted and later despawned (OG-490: 2 pickups, 1 despawn; now 3 pickups, 0 despawns). Three identical runs.
- Smokes: every smoke rc 0, identical to main's binary apart from the `OG-493:` lines, the pedestrian-hit smoke's
  OG-490 line and the retry smoke's unbound list (lockAllWeapons bound).
- Matrix (15 cases): identical to orch b163 apart from the new `OG-493:` line (no weapon pickups). No pin moved.

# OG-496: CityRender player gun use (completes OG-493)

With a gun current in the Player's WeaponManager (OG-493), CityRender's Player aims, locks and fires it with the
original's rules and ammunition. The shot is the existing NPC gun path (Character::shoot over a `RetailWeaponState`,
OG-422), run on the WeaponManager's persistent Weapon. The hit is the existing Character::shooted path, and the gun is
drawn from the Player's hand nodes as an armed NPC's is. The scene LimitToWeapon / release commands (80 / 81) run.
Nothing is implemented twice.

## Original (`build/reviews/OG-496/arm`)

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

## Port

- `world_host_player_attack.h/.cpp`: the gun tail is `retailPlayerAttackArmed`, split out of `retailPlayerAttack`
  with no change in behaviour (its 300-case oracle is unchanged).
- `city_view.h/.cpp`:
  - `CityPlayerArmory` (implemented by `CityPlayerWeapons`) gives CityPlayback the renderer's WeaponManager, the
    weapon's metatype (LevelObject::GetMetatype) and `bindWeaponScene`. `CityPlayback::playerArmory` is NULL in a
    `detachedCopy`.
  - `MeleeGun` for the Player runs every Weapon function on the WeaponManager's current gun (its persistent
    `RetailWeaponState`: clip, last shot). It binds itself as the Weapon.cpp callees for the call and sets the same
    muzzle identities an NPC gun uses. A Player shot counts `playerShots`, not `npcShots`. `MeleeNpc::objectShooted`
    counts `playerShotHits` for the Player's shots.
  - `MeleeNpc::weapon()` for the Player is the current gun when `cityPlayerGunCarried` holds: a 1-handed gun whose
    Character.cpp clips (ready / idle / shoot / reload / exit) the Player carries. CityRender binds only 50..54 and
    140, so this means types 1 and 5.
    Any other current gun is Fists for the attack, the handlers, the lock and the draw (OG-496 review).
  - `MeleePlayerAttack`: `targetLocked` (the caller's lock), `isFacingTarget`, `ready` (`retailCharacterReady`), and
    `shoot` (PlayerTest::shoot: combatShoot, then `playerEvent(2)`).
  - `cityPlayerAttack` takes the gun tail through `retailPlayerAttackArmed` after acquireTarget.
    `cityPlayerAttackInput` takes the handlers' gun branches and the 250 ms rule above. Held is
    `CityPlayback::attackButtonDown`: the attack button down this frame without a press.
  - `cityPlayerCheckWeaponReload` (Character::checkForWeaponReload over `checkRetailCharacterWeaponReload`) runs after
    each `punchPayphoneOpponent` / `punchLocoOpponent`.
  - `updatePlayerReaction`: 50 / 55 / 59 / 64 / 73 take 89's tail (switchAnim's table).
  - `playerAttackableTarget` reads the current gun (range, and the hostility filter for a gun).
  - `poseCityActors` reports the Player's current gun (metatype, hand nodes, muzzle flash time) as a `CityArmedHand`.
    CityCombatDraw draws it as it draws an armed NPC's gun.
- `city_items.h/.cpp` `CityPlayerWeapons`: implements `CityPlayerArmory`. Each Weapon now records its metatype.
  `limitToWeapon(id)` is CHudManager::limitToWeapon's WeaponManager part. The Weapon.cpp callees (timer, sound, bullet
  trace, muzzle, flash timeline) go to the bound scene, and reaching one with no scene bound throws. The counted gun
  switches are removed.
- `city_assets.h/.cpp`: `CityMissionCinematic::weaponLimits`. The timeline reader records each 80 / 81 command with its
  scene time, retail script and command index, and the path / stop waits read before it, which delay it as they
  delay the scene's other entries. After a scene's stop command (or the post-fight UnlockScript), the 80 / 81 commands
  Script::executeCommand runs in the same command run (up to the next world wait, `CityScriptMap::weaponLimitsAfter`)
  are recorded `atEnd`.
- `vulkan.cpp`:
  - `cityHudLimitToWeapon` (CHudManager::limitToWeapon: CityPlayerWeapons::limitToWeapon and the grayOut of both
    buttons) is bound to the VM hooks `limitHudWeapon` / `weaponManagerLimit` in `bindMissionLifecycle`.
  - `cityPostFightPhase` runs a scene's weapon limits at their time, and the `atEnd` ones as the scene ends
    (`runCitySceneWeaponLimit`). A command the previous scene already ran does not run again (`lastWeaponLimitCommand`).
  - The F key / gamepad Y held (`Win32TouchInput::punchHeld`) sets `attackButtonDown`.
  - An attack with a gun CityRender has no clips for is counted in `missionUnboundCalls`
    (`recordCityUnboundGunAttacks`). The OG-493 summary line ends with the weapon limit and an `OG-496:` line (Player
    shots, shot hits, reloads, CHudManager::limitToWeapon calls).

## Not ported, or different (open items)

- (OG-498: resolved for the duals 2 / 6 and the two-handed 3 / 4, see "OG-498" below; OG-504: the sniper 8, see
  "OG-504" below; the projectile 7 remains.) **Guns whose clips CityRender does not bind are not fired: the Player punches instead.** Duals (2 / 6: 59..63),
  two-handed (3 / 4: 73..80), the sniper (8) and the projectile (7) need anim_ingame clips CityRender's Player does
  not carry (`cityMeleeClipNames`). With one of them current, PlayerTest::attack's gun tail is not run and the attack
  is counted ("PlayerTest::attack 0x305a1d with weapon type N", `missionUnboundCalls`). OG-496 review: the attack,
  the input handlers, the lock and the draw then take the Fists path (as before OG-496), not a refusal. The dual is
  reachable in CityRender play (a second Beretta Item with Fists current and the Beretta unlocked: Item::addWeapon's
  switch to weapon 2), and with no weapon selector a refused attack would leave the Player with no attack at all
  until the next LimitToWeapon or Revive. The gun is not drawn either.
- (OG-497: resolved on foot, see "OG-497" below.) **The walking HUD's weapon button, Ammo and weapon selector are not drawn or touchable.** Their CHudManager state is
  set: setWeaponAnim, Ammo::setWeapon and grayOut. A switch reaches CHudManager::switchWeapon only through Item::add
  and LimitToWeapon. No weapon-selector input exists.
- **Some LimitToWeapon / release commands are still not run**: those outside the scene timelines CityRender reads.
  These are script 17 commands 3, 59 and 96 (the payphone reader), script 25 command 204 (after the scene, past
  PlayScript 80), script 31 command 146, and scripts 34, 35 and 37 (commands 25 / 39, 6 / 38 / 66 / 94, 9 / 56 / 114).
  Scripts outside the route are not run either. The 53 scene entries recorded (script 84 command 4 and script 9 command 1 are child scripts that several scenes play)
  are listed in
  `build/reviews/OG-496/logs/scene_limits_diag.txt`.
- **The checkpoint save still has no weapon blocks** (2 / 3 / 13, including getWeaponLimitedTo). A restore re-inits
  the manager with no limit and clears `lastWeaponLimitCommand`.
- **The player's gun drives no wanted level.** The shot's EvPlayer(22, 2) goes to the renderer's receivers as before.
  GS3DStuff's gunshot pedestrian panic is not ported.
- The gun scene is not attached to the Player's scene graph: LevelObject +16 is still NULL, as in OG-493. CityRender
  draws the gun from the hand node matrices instead. (OG-497: +16 is now an identity whose hand parent and
  visibility CityPlayerWeapons records; the draw is unchanged.)

## Evidence (`build/reviews/OG-496/logs`)

See `build/reviews/OG-496/notes.md`.
# OG-427: ambient pedestrians and traffic Vehicles as car-explosion victims (completes OG-424 / OG-426)

A CityRender car explosion (`CityMissionCarExplosion`: the CityPlayback car's Vehicle::explode) now reaches the SpawnPoint
pedestrians that have a CityCharacterBody and every Vehicle of the CityRender world (traffic, parked, Cooper's car, the
race rival) through the real CityRender PhysicAttributes::s_world, with the original's damage rules. The player and the
fight NPCs keep OG-424 / OG-426's scratch-world victims unchanged. One body: `retailCityApplyExplosionDamage` over
retail_weapon_effects.cpp's `retailApplyExplosionDamage`; the pedestrian death is OG-489's NPC::die; the Vehicle damage is
`RetailVehicle::applyDamage`.

## Original (`build/reviews/OG-427/arm`)

- `Vehicle::explode` 0x31325a: `Explosion::applyExplosionDamage(world, pos, 700, 800, this)`.
- `Explosion::applyExplosionDamage` 0x32f769: an AABB of (pos -/+ radius) / 100 (0x32f7a0..0x32f7d6), `b2World::Query`
  0x32f7e4 with room for 100 shapes; per returned shape its body's user data (the LevelObject), skipped when NULL or the
  source (0x32f80e); amount = (int)(damage * clamp((radius - |victim - source|) / radius, 0, 1)) (0x32f874..0x32f8d0,
  sqrt over the 3D GetPosition difference); then vt+0x84 applyDamage(amount, NULL, true). There is no de-duplication:
  a LevelObject with N shapes in the box is damaged N times (a CityRender Vehicle has 6 shapes;
  `city_collision_test --vehicles` prints "parked car +4 0x47, 6 shapes, health 500 -> -652"). Category 5 with +236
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

## Port

- `retail_mission_car_explosion.h/.cpp`: `RetailCityExplosionVictim` gains `worldBody`, `identity`, `notifyAttacked` and
  `vehicleApplyDamage`; `retailCityExplosionQuery` / `Preflight` / `ApplyExplosionDamage` take a
  `RetailCityExplosionWorldQuery` (the real world's b2World::Query over the same box, returning victim indices). World
  victims are not put in the scratch world; the query returns the scratch shapes first, then the world shapes (the
  damage per object is independent, so the order is not observable). A pedestrian victim: +4 bit 2 test, unclamped
  subtract, notifyAttacked (EvNPC 9 through `cityPedestrianRaise`); a Vehicle victim: its `applyDamage` once per shape.
  Preflight stops: a world pedestrian with +236 0x10000 (the dead-in-vehicle branch; OG-689: ported, no stop); logic_error for a world victim
  without its callbacks or a worldBody of another kind.
- `city_vehicle_physics.h/.cpp`: `CityVehicleWorld::vehicleList()`.
- `city_view.h/.cpp` (CityPlayback): `explosionShapes` (the world query's owners classified as a Vehicle, a pedestrian
  slot or a Character; an unknown owner is a logic_error), `appendExplosionWorldVictims` (the pedestrians with a live body,
  then every world Vehicle except the source), `explosionWorldQuery` (skips Character and source shapes),
  `pedestrianNotifyAttacked`.
- `vulkan.cpp`: `cityExplosionVictims` passes car poses with a Vehicle and pedestrians with a body to the world victims
  (a car pose without a Vehicle and a pedestrian without a body keep OG-424's stops); `cityExplosionSource`,
  `cityExplosionWorldQuery`; `CityMissionCarExplosion` passes the query to preflight, query and apply.
- `--explosion-victims-smoke-test` (main.cpp, vulkan.cpp `cityExplosionVictimSmoke`): see Evidence.

## Not ported, or different (open items)

- **A wrecked traffic or parked car does not chain-explode.** Its health goes below 0 (Vehicle::isDead) but CityRender's
  Vehicle host answers `hasNode(repairLight)` false, so the 5000 ms timer never fires (the pre-existing gap above: "A
  wrecked traffic car keeps its Vehicle where it stopped"). Follow-up ticket. (OG-509: ported, see "OG-509".)
- **The pedestrian's reaction to EvNPC 9 is not ported.** The event reaches the AIManager (`cityPedestrianRaise`), but
  CityRender's pedestrians walk with the stand-in walker, not a CivController, so a hit but living pedestrian does not
  flee. OG-501: ported for the +428 0 / 6 pedestrians (CivPassiveController; see "OG-501").
- The original's single 100-shape cap is split: the scratch query and the world query each return up to 100 shapes.
  Not reachable in the current scripts (6 shapes per Vehicle, one per pedestrian).
- When the explode kills the seated driver, the mission fails in the next frame and the failure holds the world, so a
  killed pedestrian's NPC::die runs only if its slot survives the retry's Revive (the smoke sees it released first). With
  the player on foot (script 36's pickup) the death runs in the next frame's updatePedestrian (`city_collision_test`).

## Evidence (`build/reviews/OG-427/logs`)

- `retail_mission_car_explosion_test`: 76 checks (world query order and box, unclamped pedestrian damage, a pedestrian
  without +4 bit 2 untouched, a Vehicle 400 x 3 for three shapes, a parked car without bit 2, a dead pedestrian, the
  strict stops and logic errors). `city_collision_test --vehicles` `verifyAmbientExplosionVictims`: a heap fixture with a
  seated car, three pedestrians (one without bit 2, one out of reach) and a parked car; checks the victims, the world
  shapes, the applied damage and NPC::die at the next updatePedestrian.
- Mutations (`scripts/mutations.py`, `logs/mutations.txt`): 10 of 10 caught.
- `--explosion-victims-smoke-test` (three identical runs): after the Continue smoke's script 18 restore, with the player
  seated in the Hummer (script 18's WaitCheckpointCar 105 holds the program; review: the smoke first leaves and re-enters
  the Hummer, see below), the car's health is set to 0 with its dead timer at 4900 ms (labelled harness
  shortcut), and a live pedestrian and a traffic car are placed 250 cm / 450 cm beside it. The timer's explode gives:
  "pedestrian slot 29 (+4 0x2c7) health 100 -> -402; traffic slot 2 (+4 0x47) health 500 -> -1750".
- Smokes: rc 0, identical to OG-418's logs apart from frame timing. Matrix (15 cases): see notes.md.

## Review fixes (`build/reviews/OG-427/review`)

- **The player leaving the Hummer during a hummerRouteScript drive stopped the game.** WaitCheckpointCar (105)'s not-in-car
  branch disables its checkpoint, then tests `LevelObject::isEnabled` 0x31683d of it every frame; the Hummer drive site
  (script 18's pier / weapon shop / LC drives, script 25's, the Cooper drive) bound no `checkpointEnabled`, so the next
  frame threw "unbound host: LevelObject::isEnabled 0x0031683d [script 0 opcode 105 record 4]" (rc 1) on an ordinary exit
  press. The site now answers the checkpoint's +4 bit 0 from the marker setActive drives (`hummerRouteMarker`), as the
  van and car drive sites do (OG-174 / OG-261). `--explosion-victims-smoke-test` now leaves the Hummer, runs 120 frames
  with the checkpoint disabled, and re-enters it (the checkpoint is enabled again) before the explosion.
  OG-500: every 105 site now binds its checkpoint through `bindRetailCheckpointMarker`; script 33's drive was the one
  other site without it. The "first press after the exit" is dropped under the exit's CControlManager lock, as in the
  original; the smoke now checks that (MISSIONS.md "OG-500").
- **A dead pedestrian whose body NPC::Update had released was a strict stop within the blast.** Character +0xb4 is 0
  after the dead release (0x30001a), so the original's query never returns it; `cityExplosionVictims` now leaves a
  SpawnPoint pedestrian without a body (`CityPedestrianNpc::physic` false) out instead of passing it to OG-424's
  pedestrian stop (`city_collision_test --vehicles` checks the released pedestrian is neither a world victim nor a
  query shape).

# OG-497: CityRender weapon switch (the walking HUD weapon button and Ammo; completes OG-496)

Since OG-496 the Player fires a picked-up Beretta, but nothing switched weapons: an empty Beretta only dry-fired and
the Player had no attack until a LimitToWeapon or Revive. The walking HUD's weapon button now switches weapons with
the original's rules, and the button, its weapon icon and Ammo are drawn.

## Original (`build/reviews/OG-497/arm`)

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

## Port

- `city_view.h/.cpp`: `CityPlayback::playerSwitchWeapon(opening, terrain, switchLocked, unarmed)` runs the ported
  `retailPlayerSwitchWeapon` over a `RetailPlayerWeaponHost` for CityRender's Player. The CHudManager calls go through
  two new `CityPlayerArmory` methods, `hudSwitchWeapon()` / `hudSwitchWeapon(int)`. `Character::switchWeapon` is
  `retailCharacterSwitchWeapon` over `CityPlayerCharacter`. That class also serves `playerGoFromCombatToIdle`, whose
  `weapon()` (PlayerTest::getWeapon: the WeaponManager's current Weapon) and `ready()` (`retailCharacterReady`) were
  unported throws before. The target is the Player's lock (`playerCombat.target`, a fight Character while it is
  `locoLockTarget`, or the payphone attacker). Its `notifyTargeted` sets `CityMeleeState::targetedByPlayer` (NPC +312,
  which `MeleeNpc::npcTargetingCharacter` now returns) and raises the NPC event through `MeleeNpc::raiseNpcEvent`.
  `playerWeaponSwitches` and `playerTargetNotifications` count them. With no Player or no WeaponManager it throws.
  The renderer only calls it in play, after GS3DStuff::load.
- `city_items.h/.cpp` `CityPlayerWeapons`: each gun has a scene node identity (LevelObject +16; Fists has none, as in
  the original). `WeaponManager::setWeapon`'s addChild / removeAll on the Player's hands and the hands' and guns'
  setVisible are recorded, so Weapon::show runs instead of throwing on a NULL node. `gunSceneShown(weapon)` reads
  the result.
- `world_host_hud.h/.cpp`: `retailHudAmmoWeapon` (Ammo::draw2d's Weapon / WeaponManager reads) is split out of
  `RetailWorldHud::ammoWeapon` with no change, so CityRender's Ammo uses the same code.
- `win32_touch.h/.cpp`: the weapon button's finger (its touch region, given each frame by the renderer), Tab and gamepad
  RB. CONTROLS.md "Weapon button on the default Play path (OG-497)" has the bindings and rules.
- `vulkan.cpp`:
  - `cityWeaponButtonReleased` applies each Released after the frame's script lock sync (onEvent reads the lock from
    the event pump). It drops the press while the button is hidden, the Player is seated, a control / cinematic /
    blocking-tutorial lock holds or the shop menu is open, and counts each case. It also clears the button's blink.
  - The walking HUD draw: HUD.md "CityRender weapon button and Ammo (OG-497)".
  - The OG-493 summary gains an `OG-497:` line: switches, presses under the switch lock, presses with the button
    hidden, seated presses, dropped presses, and NPC::notifyTargeted calls.
  - `--pedestrian-hit-smoke-test` (after OG-496's shots): F is held until the Beretta's clip and ammunition are
    spent, and the empty gun fires nothing for 120 frames. Tab (real input) then switches to Fists: the button shows
    animation 15, Ammo holds Fists and the Beretta's model is hidden. F then punches (clip 144).

## Not ported, or different (open items)

- **The driving HUD's weapon button is not drawn and a seated press does nothing** (counted). Drive-by shooting is not
  ported.
- **The button's touch region is not CHudManager::update's routing.** Win32TouchInput gives a left touch begun inside
  it to the button (VirtualButton Released on a release inside, nothing outside). The other routing rules between HUD
  elements are not reproduced on CityRender.
- **OG-502: the button follows CHudManager.** It draws while `CityRender::hud` is visible and its weaponSelectorExtra
  component is shown (CHudManager::toggleWeaponSelector and the active IHud's show), which ScriptManager::setState's CHudManager::hide / show now drive
  for every CityRender cinematic (HUD.md, OG-502).
- **A dead locked fight Character is still the target.** CityRender keeps `locoLockTarget` on a dead LocoGuard
  (PlayerTest::Update's lock release on death is not run there), so a switch after killing it notifies it (as in the
  smoke).
- The gun scene identity is not drawn: CityRender draws the Player's gun from the hand node matrices (OG-496). It
  draws the current gun only, which is the one Weapon::show shows.

## Evidence (`build/reviews/OG-497/logs`)

See `build/reviews/OG-497/notes.md`.

# OG-498: CityRender dual and two-handed gun use (completes OG-496)

The Player now fires, reloads and draws the dual guns (DoubleBeretta 2, DoubleUzi 6) and the two-handed guns (AK47 3,
Shotgun 4) through the OG-496 gun path, with no second implementation: `cityMeleeClipNames` binds their
anim_ingame.bdae clips and `cityPlayerGunCarried` accepts them. The sniper (8) and the projectile (7) stay under the
OG-496 review guard (counted, Fists).

## Original (`build/reviews/OG-498/arm`)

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

## Port

- `city_assets.h` `cityMeleeClipNames`: 59..63, 142 (duals), 73, 75..78, 80, 146 (rifle low) and the two-handed idle 166
  and run 189, bound on the Player and the fight NPCs (an NPC holding such a gun no longer meets a missing clip).
- `city_view.cpp`:
  - `cityPlayerGunCarried` accepts types 2 / 6 / 3 / 4 (their Character.cpp clips, plus 166 / 189 for a two-handed gun).
    Only 7 and 8 (and 9) remain not carried.
  - `cityPlayerSpecificAnimation` (new): getSpecificAnimation in context 0 over the weapon the Player attacks with.
  - `MeleeNpc::objectAnimationOf` reports the Player's -1 as getSpecificAnimation(165) (166 with a two-handed gun), so
    Character::ready and Character::shoot's idle tests hold; `combatSetAnimation` maps the specific idle (166) to
    PlayerTest's own -1 as it did 165.
  - `cityPlayerOwnClip` / `cityPlayerRunSpeed` (new): PlayerTest's own idle and run draw 166 / 189 with a two-handed gun
    (`poseCityActors`, `cityPlayerRootHeight`), and the run travels at 189's root speed (`CityPlayback::walk`).
  - The dual's second gun is drawn on l_h_weapon-node and its second muzzle origin is that hand's (CityArmedHand,
    CityCombatDraw and MeleeGun already handled `isDouble` for armed NPCs).
- `vulkan.cpp`: the unbound message names the remaining cause (no sniper mode, no Rocket); `--pedestrian-hit-smoke-test`
  gains the DoubleBeretta segment (Evidence).

## Not ported, or different (open items)

- (OG-504: resolved, see "OG-504" below.) **The sniper (8) is not used: the Player punches instead (counted).** Its attack press is CControlManager::enterSniping
  (sniper camera mode 4, CHudManager::sniping's sniper HUD, SniperControlHandler, the zoom), none of which CityRender
  has; PlayerTest::snipe needs that camera. With the sniper current CityRender also gives getSpecificAnimation's
  unarmed idle / run where the original gives 166 / 189, and draws no gun. Not reachable today: no CityRender script
  or NPC gives the sniper (no weapon shop, no level weapon objects).
- **The projectile (7, RPG) is not used: the Player punches instead (counted).** Character::shoot's shootProjectile
  needs a Rocket owner (Rocket::launch, Weapon::reloadRocket); its pickup already throws at the Rocket stop (OG-493).
  The rocket getSpecificAnimation clips (169, 192, 206) are not bound.
- PlayerTest's walk (202 -> 203) and the idle / run transitions (167, 168, 190, 191, 204, 205) are not bound: CityRender's
  player locomotion has only the full run and the idle (pre-existing simplification of PlayerTest::move).
- The AK47 and Shotgun are not reachable in CityRender play today (no NPC on the route carries them, no shop); they are
  covered by the heap fixture only. The dual Berettas are reachable (a second Beretta Item); the DoubleUzi needs an Uzi
  Item, which no route NPC drops.

## Evidence (`build/reviews/OG-498/logs`)

See `build/reviews/OG-498/notes.md`.

# OG-501: the SpawnPoint pedestrians' CivPassiveController and NPC::flee (a hurt pedestrian flees)

A CityRender SpawnPoint pedestrian with NPC +428 0 or 6 now gets SpawnPoint::spawn's AIManager controller, so a car hit,
a shot or a blast that leaves it alive makes it flee as in the original: notifyAttacked's EvNPC 9 (and the get-up's EvNPC 21:
NPC::setHitByCar(false)) takes its CivPassiveController to state 5, whose NPC::flee runs it to a GetNextRandomPos point.
The wrecked traffic / parked car's 5000 ms chain explosion (the ticket's other half) is not ported: see the open items.

## Original (`build/reviews/OG-501/arm`)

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

## Port

- `city_vehicle_physics.h/.cpp`: `CityAiManager::setPedestrianSide` (a third Side, asked after the fight NPCs' for the
  NPC lookup, GetPosition, +428 and lrand48).
- `city_view.cpp`:
  - `CityPedestrianAi` (the pedestrian side) and its `Npc` adapter (a RetailAiNpc per SpawnPoint slot, reaching the
    pedestrian through its body entry: CityCharacterBodies::pedestrians, whose owner is the current playback, opening
    and terrain). Ported calls: `flee` (retailNpcFlee over the pedestrian's MeleeNpc), `nextRandomPos`
    (RetailRandomPosition::next on the pose's ground triangle and the pedestrian's own random-edge cursor, with the
    playback's application lrand48), `position`, `freeze` (retailNpcFreeze), `wait`, `goToIdle`, `weaponType`,
    `goToNextPoint` (below). The calls no CivPassiveController transition of a SpawnPoint pedestrian reaches (state 8's
    target / SetTarget, attackTarget, goToVehicle, ...) stay `meleeUnported` (logic_error).
  - `CityPlayback::addPedestrianAi` (SpawnPoint::spawn's addAI: +428 0 / 6; others keep no controller, as before) and
    `pedestrianAiState`; `releasePedestrianBody` removes the controller first (NPC::OnDespawn / NPC::clean's removeAI);
    NPC::die's EvNPCDeath removes it through RetailAiManager as for any NPC. `detachedCopy` accepts pedestrian controllers
    (they stay with this playback; the copy has no pedestrian bodies).
  - `cityPedestrianGoToNextPoint`: the stand-in for NPC::goToNextPoint (CityPedestrianWalk is the pedestrians' walk): a
    pedestrian that never ran keeps NPC::init's words; after a run, setMovementMode's mask and walkToLocation's +236
    mode 2 hand it back to the stand-in walk.
  - `updatePedestrian`: with +236 mode 4 (a native run), Character::updateAnimation's root motion and the movement branch
    (`cityNpcRootMotion`, since OG-696 `cityNpcUpdateAnimation`, / `cityNpcMovementBranch`, extracted from the fight NPCs'
    `updateMeleeNpc`, which now call them with unchanged behaviour), then 0x30029a's goToNextPoint; `cityPedestrianClip` shows the clock's clip during a run.
  - `Entry::runToLocation` (ContactListener's reissueRun) runs Character::runToLocation for a pedestrian instead of
    throwing; `Entry::setDestination` also stores the MeleeNpc destination words the movement branch reads.
- `city_assets.h`: `cityPedestrianClipNames` gains 39 civil_man_run, 44 civil_woman_run and 188 move_run.
- `vulkan.cpp`: the SpawnPoint pedestrian spawn calls `addPedestrianAi` after `spawnPedestrianBody`;
  `--explosion-victims-smoke-test` and `--pedestrian-hit-smoke-test` gain OG-501 segments (Evidence).

## Not ported, or different (open items)

- (OG-509: ported, see "OG-509".) **A wrecked traffic or parked car still does not chain-explode** (`Vehicle::Update`
  0x313b01's 5000 ms dead timer).
  CityRender's Vehicle host answers `hasNode(repairLight)` false (city_vehicle_physics.cpp), so the timer never runs.
  Porting it needs, per CityRender car: the repairLight / repairGlass nodes and their setVisible / setColor (and fire
  sound 119) as the car's scene; Vehicle::explode's CityRender effects for a car that is not the CityPlayback car (burned
  colour, sound 110, drawExplosion, `CityMissionCarExplosion` generalised from `playback.vehicle` to any source:
  `cityExplosionVictims` assumes the source is the mission car); the explode's `stopDriving` / `vehicleDestroyed` /
  AI removal and the wreck's despawn. The mission car keeps its bespoke `CityMissionCarExplosion`.
- **Only +428 0 and 6 get a controller.** +428 1 / 2 (CivAgressiveController: attackTarget, a pedestrian that fights),
  3 (CopController: OG-499's native cops stand in) and 5 (GuardController) pedestrians keep none; the
  `--pedestrian-hit-smoke-test` first pedestrian is +428 1 and does not flee.
- **NPC::flee's isDead is MeleeNpc's `health <= 0`.** The original's `Character::isDead` reads only +236 0x4000 / 0x2000,
  which NPC::die sets at the pedestrian's next NPC::Update, so a pedestrian the hit or blast kills still runs NPC::flee
  in the original (its scream, sound 65 / 91, and +356 0x400006 before NPC::die clears them). Here it does not (shared
  OG-427 / OG-489 proxy). GetNextRandomPos and its lrand48 roll still run for it (switchState calls it first).
- **The walk is still CityPedestrianWalk** (OG-442): NPC::goToNextPoint's GetNextRandomPos point and lrand48 roll, the
  0x8000 run to it, 0x400000 and the walk's +356 1 / 2 are not modelled; the stand-in does not advance the random-edge
  cursor. The CivPassiveController's own walk transitions (state 1's EvNPC 1 -> goToNextPoint) never fire for that reason.
- After the flee's arrival (no NPC::Stop: 0x400000) the run clip and its root motion go on along the last heading, as in
  the original (CivPassiveController has no row for EvNPC 1 in state 5); the pedestrian despawns by distance.
- (Review) The EvNPC senders of the civ_passive rows, from every EventManager::raise site of the library: 9
  `NPC::notifyAttacked` 0x2fed45 (from `NPC::applyDamage` 0x2fed91: a shot, a car hit, a blast); 21
  `NPC::setHitByCar(false)` 0x2fef75 (the get-up, from `Character::switchCombatAnimation`); 8 `Character::punched`
  0x2f6c45 (a punch or kick; the CityRender player's punch reaches only its lock target, a fight NPC); 3 / 4
  `NPC::notifyTargeted` 0x2fedad (the lock and weapon switch; no CityRender lock takes a pedestrian, so state 4's freeze
  is not reached); 2, 6 and 7 have no sender. A nearby gunshot (PlayerTest::shoot / snipe and Vehicle::shoot's
  EvPlayer 22 value 2) moves no CivPassiveController: its onEvent reads EvPlayer 22 only for 9 / 10 in state 8, and
  NPCController::onEvent 0x34228d only EvNPC 16 of its own NPC. Not a gap.
- The explosion-victims smoke's blast kills the seated driver, so the mission failure holds the world: the fleeing
  pedestrian's state after the blast is checked there, its run in the pedestrian-hit smoke.

## Evidence (`build/reviews/OG-501/logs`)

- `city_collision_test --vehicles` `verifyPedestrianFlee` (heap fixture: a seated car, two +428 0 pedestrians at 250 /
  650 cm and a +428 3 one, the flat ground as sidewalk): addAI (state 1 for +428 0, none for 3, NPC::init's words kept),
  detachedCopy with pedestrian controllers, the blast's EvNPC 9 for both (1 -> 5), NPC::flee only for the survivor
  (+356 0x400006, +236 mode 4, clip 39, setDestination(point, 100), sound 65 once), GetNextRandomPos's lrand48 and its
  GetRandomDestination point and cursor, the killed one's controller removed by EvNPCDeath, the run toward the point
  (6627.56 -> 6240.89 cm in 60 frames, no stand-in walk), the arrival (+356 0x404004, EvNPC 1, no NPC::Stop, state 5
  kept), 0x30029a's goToNextPoint (+356 0x408000, +236 mode 2, the stand-in walk again) and the despawn's removeAI.
  `city_collision_assets`: a SpawnPoint pedestrian actor's cityPedestrianClipNames clips (39 / 44 / 188 included) are
  the anim_ingame.bdae clips of their ids.
- Mutations (`scripts/mutations.py`, `logs/mutations.log`): 13 of 13 caught.
- `--explosion-victims-smoke-test`: the second pedestrian (+428 0, a labelled harness placement 650 cm from the car):
  "health 100 -> 41; CivPassiveController state 5, +356 0x400006, +236 0x4, clip 39, NPC::flee calls 1, flee point
  ... 846.758 cm away". The mission failure then holds the world (it does not move before the retry's Revive).
- `--pedestrian-hit-smoke-test` (three identical runs): the first hit's pedestrian is +428 1 (no controller: open item);
  a new third run at 25 km/h into a +428 0 pedestrian: "state 5 with 1 NPC::flee at the hit; after the get-up state 5,
  +356 0x400006, +236 0x4, clip 39, 2 NPC::flee", then "in 180 frames the fleeing pedestrian moved 866.011 cm" (its
  destination is ContactListener's Persist retarget against a wall: 54 reissued runToLocation).
- Matrix (18 cases): byte-identical to the orchestrator's b174 (out and err logs, frame timing lines aside): no matrix
  case hurts a pedestrian, and an unhurt pedestrian's controller changes none of its words. The other smokes are
  identical to OG-503's logs except `--pedestrian-hit-smoke-test` (the new segment and the counters after it, and the
  killed pedestrian's GetNextRandomPos lrand48 roll) and `--explosion-victims-smoke-test` (the blast spot's pedestrians
  and the new lines).

# OG-509: a wrecked CityRender car's own 5000 ms explosion (the chain explosion)

A CityRender car that is not the CityPlayback car (a SpawnPoint traffic or parked car, the race rival, the Cooper's car)
now runs `Vehicle::Update`'s dead timer and `Vehicle::explode` itself, through the shared RetailVehicle and the CityRender
Vehicle host: a car another blast (or a crash) leaves dead explodes 5000 ms later, its blast damages the Vehicles,
pedestrians and Characters around it as the CityPlayback car's does, and a car it wrecks explodes 5 s after it in turn.
The CityPlayback car keeps its bespoke CityVehiclePose / CityMissionCarExplosion path (one owner per Vehicle).

## Original (`build/reviews/OG-509/arm`)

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

## Port

- `retail_vehicle.h/.cpp`: `RetailVehicleHost::explosionDamageOwned` (default owned) and `RetailVehicle::owns`, which asks
  it for applyExplosionDamage before explode's first callee (the CityRender victims' preflight; nothing applied partially);
  `RetailVehicle::setDeathTimer` (+924, for the CityPlayback hand-over below).
- `city_vehicle_physics.h/.cpp` (the CityRender Vehicle host):
  - `CityVehiclePhysics::setOwnsExplosion` / `ownsExplosion`: `hasNode(repairGlass / repairLight)` answers true for a car
    that owns its explosion and whose model has `dummy_p_smoke_00-node`; the node words (setVisible, SetMaterialType,
    SetMaterialFlag 2, jumpTo, setScale) and the scene words (flag 2, SetColor, SetMaterialType, SetAlpha, skinning,
    interior, culling, hideWheels, sound 119 calls) are recorded in `CityVehiclePhysics::Effects`, which the renderer
    reads. Any other node or flag stays `unreachable`.
  - `constructAnimator` / `animatorTimeline`: Vehicle::loadExplosion's "./anim_car_explode.bdae" from the world's animator
    database (`CityVehicleWorld::setExplosionAnimators`, bound by `cityBindExplosionAnimators`); `timeline` the p_smoke_00 /
    p_fire_00 first-animator ranges; `startExplosionAnimation` adds the animator to the car's scene root (the world step's
    `animateRoot` runs it) and starts its timeline with VehicleExplosionAnimCallback -> `RetailVehicle::postExplosion`;
    `removeExplosionAnimation` removes it.
  - `drawExplosion` / `explosionDamageOwned` / `applyExplosionDamage` forward to the frame's `CityVehicleCallees`
    (`drawExplosion`, `explosionPreflight`, `applyExplosionDamage`); unbound: logic_error; a car that does not own its
    explosion: unreachable.
  - `releaseName`, `effects`, `flags4`.
- `city_view.cpp/.h`: `CityVehicleBody::attach` sets `setOwnsExplosion(true)` (SpawnPoint cars, the rival, the Cooper);
  `CityVehicleBody::spawn` releases the name (SpawnPoint::spawn's tail). `CityPlayback::worldCallees` builds the one set of
  world callees for every world frame (stepVehiclePhysics, stepCharacterWorld, vulkan.cpp's advanceCityAiVehicleWorld),
  with the renderer's `worldCarExplosionDamage` / `worldCarExplosionPreflight` / `drawExplosion`; stepCharacterWorld and
  advanceCityAiVehicleWorld now drain `recordDestroyedVehicle` into `destroyedVehicles` as stepVehiclePhysics did.
  `CitySpawnCenters::checkForDespawn` takes the object's +4 (0x800 despawns at once). `cityBindExplosionAnimators`.
- `vulkan.cpp`:
  - `cityExplosionVictims(city, source, worldSource)`: one victim list for every exploding car (the CityPlayback car's
    explosion calls it with its own Vehicle as before); a world car's explosion adds the CityPlayback car (its Vehicle is a
    world victim like any other; the seated player's PlayerTest::applyDamage passes its share to the car's Vehicle).
    `cityWorldCarExplosionPreflight` / `cityWorldCarExplosionDamage` (the CityMissionCarExplosion receivers: the
    WantedLevelManager's EvNPC, StayBetween, the seated branch, recordDamage) and `cityWorldCarDrawExplosion` (the one
    explosion node, vehicleEffects[2], moved to the position and restarted; camera shake 1000), bound by
    `bindCityWorldCarExplosion` at load and after a checkpoint load's new CityPlayback.
  - The CityPlayback hand-overs (`bindCitySpawnPlaybackCar`, `returnCityPlaybackVehicle`): a SpawnPoint car the player
    takes stops owning its explosion and its +924 becomes CityVehiclePose::destroyedMs; a car given back owns it again with
    destroyedMs as its +924 (unless the CityPlayback path already exploded it).
  - Drawing: a SpawnPoint wreck's surfaces take the burned colour / flag 2 and, while it fades, the pedestrians' alpha
    path (material type 25 as textureVertexAlpha, SetAlpha on material 0 of each mesh node); the Cooper's and the rival's
    wreck take the colour.
  - `cityNativeCopUnits` leaves out a cop car with +421 (its controller stays removed after postExplosion clears +900).
  - `walkCitySpawns` passes the car's +4 to checkForDespawn.

## Not ported, or different (open items)

- (Resolved by OG-511.) **The wreck's fire / smoke particles are not drawn.** The repairGlass / repairLight words (visible, flag 2, the timeline
  jump and scale) are recorded per car but CityRender draws the p_smoke_00 / p_fire_00 particle systems only for the
  CityPlayback car (`vehicleEffects`, one instance each); a world wreck shows its burned colour and the explosion burst
  only.
- (Resolved by OG-511.) **hideWheels is recorded, not drawn**: appendCitySpawnMeshes keeps no wheel ranges for a SpawnPoint car, so its wheels
  stay drawn after postExplosion.
- (Resolved by OG-511 for SpawnPoint cars.) **The anim_car_explode animator runs on the Vehicle's own scene** (the world car's unpooled scene graph); the CityRender
  car mesh is drawn from its SpawnPoint actor, so the animator's node / material tracks do not reach the drawn mesh.
- (Resolved by OG-512.) The explosion burst (`vehicleEffects[2]`) is drawn only while the CityPlayback car exists and its effects are loaded
  (updateVehicleEffects); without them drawExplosion still moves the node and shakes the camera.
- (OG-509 review: resolved, see "OG-509 review".) Inherited preflight stops (shared with the CityPlayback car's
  explosion, `retailCityExplosionPreflight`): a live fight NPC with +4 bit 2 in the blast (EvNPC 9 to its NPCController),
  a pedestrian or NPC in a vehicle (+236 0x10000), a car pose without a Vehicle in reach, and the seated player without
  CityRender::achievements stop with "unbound host".
- The race rival and the Cooper explode with this path when wrecked (they own their explosion). No script reads the
  rival's death ("OG-509 review"); script 26's WaitEscape reads the Cooper's (OG-673, there).

## OG-509 review

- **A live fight NPC (or the payphone attacker) with +4 bit 2 in a blast** is no stop any more: NPC::applyDamage 0x2fed91
  (+0xdc -= amount, held at 0 as every fight NPC writer), then NPC::notifyAttacked 0x2fed45 with a NULL source through the
  CityPlayback melee AI (`CityPlayback::fightNpcNotifyAttacked` -> `meleeNotifyAttacked`: no SetTarget, EvNPC 9 through
  the session's AIManager, so the WantedLevelManager and the NPC's own controller take it, as a punch's or a shot's), then
  the StayBetween conditions (receivers). A dead tagged NPC's EvNPC stays the receivers' (its controller was removed at
  EvNPCDeath). The order of the receivers is not observable (each changes only its own words).
- **A car pose without its Vehicle** (the CityPlayback car before its first drive: `CityPlayback::drive` builds the
  Vehicle at the first seated frame; the Cooper before the escape program's chase; the race rival before its first race
  frame) is a Vehicle of the original's world: its shapes are those of a scratch Vehicle at the pose
  (`CityPlayback::scratchVehicleShapes`: Vehicle::Load's CreateBody in a scratch PhysicAttributes::s_world and
  CityVehicleWorld, queried with the blast's box; nothing of the terrain's world is touched) and its Vehicle::applyDamage
  0x30a2e1 is the pose's (`CityVehiclePose::applyDamage`: +4 bit 2 or the player driving). This replaces the OG-424 stop
  for every exploding car (the CityPlayback car's explosion included). A SpawnPoint car pose always has its Vehicle
  (`CityVehicleBody::spawn` attaches it, and without a heightmap no world car exists to explode), so its stop stays.
- **An NPC or pedestrian in a vehicle** (+236 0x10000) is unreachable on CityRender's path: the bit's writers are
  Character::getInVehicle 0x2f390d (0x2f3936) and Character::getOutOfVehicle 0x2f4ead (0x2f4ede), and every CityRender
  NPC body (fight NPC, payphone attacker, SpawnPoint pedestrian: MeleeNpc) throws `meleeUnported` for them and for
  positionInVehicle / hijacked / throwOutDriver; CityRender traffic has no driver NPC (OG-469). The stop stays as the
  guard. (OG-689: OG-537's police car crew made it reachable: the game ended. Ported, see "OG-689".)
- **The seated player without CityRender::achievements**: the achievements load with the retail data at the world load
  (`readRetailAchievements`); only an unreadable Achievements asset leaves them out (reported at load), so the stop is a
  data error, not normal play. Both owner checks share `cityExplosionSeatedUnrecorded`.
- The two explosion paths share one receiver set (`cityExplosionReceivers`).
- Scripts: the rival's race (Race::evaluate 0x338891: the rival's path progress) reads no car death;
  MissionConditionProtectCar (opcode 70) guards the CityPlayback car only. OG-673 (this entry said that script 26's escape
  program reads none either, which was wrong): WaitEscape(Loco_00, 20000) takes the driver's car, aCooper_00, and tests
  Vehicle::isDead (vt+0x54, 0x33be1c..0x33be28) before the distance: a wrecked Cooper ends the wait at once (0x33a1f4) and
  the script runs 54..57 (Release x3, MissionOver). `bindCityEscapeObjects` read the Car record's constant health instead of
  the live Vehicle's, so the mission went on until the player was 200 m from the wreck. A wrecked rival stops (its
  VehicleController removed by EvVehicleDestroyed) and the player wins the race by finishing; no soft-lock.
- Open: the Cooper's driver (Loco_00, the Cooper's occupant only: VehicleChasePlayer's initInVehicle) is no explosion
  victim when the Cooper explodes (no CityRender Character); the original's applyExplosionDamage reaches him (the
  dead-in-vehicle branch 0x32f8fe once dead). A wreck the player enters (cityPlaybackCarEntry has no dead / +421 test)
  becomes the CityPlayback car with CityVehiclePose::destroyedMs from +924 (0 after its own explode), so a car that
  already exploded by its own explode explodes again 5000 ms later on the CityPlayback path. Both are follow-ups.

## Evidence (`build/reviews/OG-509/logs`)

- `city_vehicle_steering_test --assets` `worldCarChainExplosion` (heap fixture: the seated opening car 8000 cm away, three
  aPickup_00 Vehicles broadside 400 / 500 cm apart and a fourth that does not own its explosion; the animator database of
  the retail data): the dead branch's node words (light / glass visible, flag 2 on, sound 119); A's +924 = 4900 explodes
  it in the frame its timer passes 4999 (+421, +900, +924 = 0), flag 2 off and 0xff231919 on scene and interior, the
  animator started (skinning, interior, culling off), drawExplosion once at A with {50, 50, 50}, the preflight and
  recordDestroyedVehicle; B (400 cm) wrecked, C (900 cm) unharmed; B's own timer explodes it 4980 ms later and its blast
  damages C (-1368: one Vehicle::applyDamage per shape); A's timeline end (postExplosion: +901, +900 = 0, hideWheels), its
  fade to alpha 0 / type 25 and +4 0x800; B (named) does not fade; the fourth car never runs the dead branch.
  `city_collision_test` (`city_collision_world.cpp`): checkForDespawn's +4 0x800.
- Mutations (`scripts/mutations.py`, `logs/mutations.log`): 13 of 13 caught.
- `--explosion-victims-smoke-test` (OG-509 segment before the OG-427 one; three identical runs): "SpawnPoint car 1 exploded
  after 7 frames ... explosion node at (-62103.05, -16937.66), camera shake 984, destroyed vehicles +1; car 2 health 500 ->
  -1198", "SpawnPoint car 2 exploded 313 frames (5008 ms) after the first; pedestrian slot 26 health 100 -> -498, destroyed
  vehicles +2", "the first wreck finished its explosion, alpha 0, +4 0x847, despawned". The OG-427 / OG-501 lines after it
  keep their checks (other slots and positions: the segment ran 5 s of world first).
- Matrix (18 cases): byte-identical to the orchestrator's b178 (out and err): no matrix case wrecks a car that then sits
  5 s in a running world. The other smokes are identical to a diagnostic build (setOwnsExplosion forced false, the
  pre-OG-509 behaviour) and to OG-506's logs, except `--pedestrian-hit-smoke-test`, whose differences from OG-506's logs
  (OG-501's lines and counters) are already in the diagnostic build's run (identical to this one).

# OG-511 / OG-512: a CityRender world car's wreck as drawn (fire / smoke, the explode animator, hideWheels, the burst)

Since OG-509 every CityRender world car (SpawnPoint traffic or parked, the Cooper, the race rival) runs its own
`Vehicle::Update` dead timer and `Vehicle::explode`, but only the words were recorded. Now they are drawn, through the one
particle step the CityPlayback car's effects use (`stepCityVehicleEffect`) and the SpawnPoint car mesh.

## Original (`build/reviews/OG-511/arm`)

- `Vehicle::grabSceneNode` 0x310499: `SceneNodeManager::findOrCreatePool` / `grab` 0x322388 (a pool that grows on demand:
  constructScene when empty) for p_smoke_00 (+816) and p_fire_00 (+896) under the model's `dummy_p_smoke_00-node`, then
  `SetMaterialFlag(smoke, 2, false)`, `SetMaterialType(smoke, 25)`, `SetMaterialType(fire, 13)`, both invisible, their
  timelines not looping. Every car whose model has the dummy gets its own two nodes.
- `Vehicle::Update` 0x313b01 (the words OG-509 already ported in `RetailVehicle::update`): dead (`hasNode(repairLight)`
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

## Port

- `city_vehicle_physics.h/.cpp`: `SetMaterialType` / `SetMaterialFlag(2)` on the scene now also write the two pool nodes'
  words (the recursion); `EffectNode::timelineStartMs / timelineEndMs` (the node's first-animator range, from `timeline`);
  `explosionSceneNode(uid)`: a node of the Vehicle's own scene (relative matrix and visibility) while the explode animator
  runs or after it (none before; a running animator without the +16 scene: logic_error).
- `city_view.h/.cpp`: `CitySpawnMesh::nodeRanges` (each model node's rigid vertex range, from appendScene, cars only);
  `citySpawnCarScene` (the Vehicle scene's node words over the model's nodes, plus hideWheels); `poseCitySpawnMesh(...,
  car)` poses a car from that scene: a rigid node by its live matrix over its authored one, the skins (car_body, interior)
  re-skinned over the live joints, a hidden node (CVisibility, a hidden parent, or a `wheel_*-node` after hideWheels)
  collapsed (`cityCollapseVertexRange`, OG-294's collapse, shared with the CityPlayback car's wheels);
  `citySpawnSmokeFrame` (the pool nodes' anchor, `dummy_p_smoke_00-node` on the posed car); `cityVehiclePoolNodeTime`
  (an invisible node: none; else the timeline restarted at each new jumpTo, advanced at the setScale scale, held at the
  ends) and `cityVehiclePoolNodeMode` (13 or 25 only, else logic_error).
- `vulkan.cpp`: `prepareCityWorldCarEffects` gives every car SpawnPoint slot with the dummy, the Cooper and the race rival
  their own p_smoke_00 / p_fire_00 instances (the pool templates' scene, clip, texture and surface; their own simulation
  and vertex range, appended after every other range of the load); `stepCityVehicleEffect` is the one particle step (the
  CityPlayback car's three nodes, the burst, and every world car's nodes); `updateCityWorldCarEffects` steps each world
  car's nodes from its Vehicle's words; presentCity draws them with the CityPlayback car's effects, the spawn pose pass
  poses a car with its Vehicle scene, and the Cooper's and rival's wheels collapse after hideWheels.
- OG-512: `prepareVehicleEffects` loads the three pool scenes with the world, with or without the opening's CityPlayback
  car, and `updateVehicleEffects` steps the burst (and the world cars' nodes) when the CityPlayback car's effects are not
  running (no car, or the next mission's car not yet active).
- `OPENGANGSTAR_OG511_LEGACY=1`: the diagnostic toggle (the pre-OG-511 drawing: no world car pool nodes, the spawn cars
  posed as before, the burst only with the CityPlayback car).
- `OPENGANGSTAR_OG511_WRECK_VIEW=1` (`--explosion-victims-smoke-test` only): the OG-509 segment's frames are drawn from a
  camera 900 cm back from the wrecks (the game camera looks at a wall there); only the drawn view (the frame's matrix and
  the particles' billboard view) changes, for frame dumps.

## Not ported, or different (open items)

- The CityPlayback car keeps its own CityVehiclePose::damageEffect particles (one looping instance per node, not the
  RetailVehicle words) and does not draw the explode animator; the Cooper's and the rival's meshes (poseCityVehicle) draw
  the hidden wheels but not the animator's node tracks.
- The pool nodes' lighting (flag 2) is recorded only: the city renderer models no EMF_LIGHTING for any material.
- From the fade's first frame (after postExplosion) the fire node is type 25 (the recursion), and its particles draw as
  dark screen-aligned quads around the flame (`screenshots/crop_1788.png`; none before, `crop_1752.png`). The review
  ("OG-511 review" below) confirmed this is the original's renderer state; no device capture compares the pixels.

## Evidence (`build/reviews/OG-511/logs`)

- `city_vehicle_steering_test --assets` `worldCarWreckDraw` (heap fixture: one aPickup_00 Vehicle 8000 cm from the seated
  car, the retail animator database): the grab's words (both hidden, 25 / 13) and timelineStart (ranges 0..3333 and
  0..1000); below 30 % health the smoke alone at 1666 (the renderer's time: 1686, 1706, held at 3333, restarted at the next
  jumpTo); repaired, the smoke stays visible at 0 with scale 0; dead, the fire (flag 2 on, 500) and the smoke; explode's
  flag 2 recursion; the animator moving the Vehicle scene's wheel node and, through citySpawnCarScene /
  poseCitySpawnMesh, the drawn wheel (202 cm) but not the smoke dummy; the authored scene drawing the authored mesh; the
  root-node's relative moving exactly the nodes under it; a CVisibility-hidden node collapsing with its subtree only;
  citySpawnSmokeFrame on the dummy; postExplosion's hideWheels collapsing the four wheel subtrees and nothing else; the
  finished branch's timelineStart; the fade's type 25 on both pool nodes. A material type other than 13 / 25 throws.
- Mutations (`scripts/mutations.py`, `logs/mutations.log`): 17 of 18 caught (13 / 14 by the heap fixture, 4 / 4 by the
  smoke); the missed one (the scene's flag 2 not reaching the pool nodes) is not observable at a frame's end: the smoke
  node's flag is already off (the grab) and the dead branch sets the fire's again in explode's frame.
- `--explosion-victims-smoke-test` (three identical runs): the OG-509 segment now prints the first wreck in its
  explosion's frame, 640 ms into its animation (5 smoke / 4 fire particles, root-node moved, the drawn mesh up to 336 cm
  from its authored pose), after postExplosion (wheels hidden, 4 of 7 node ranges collapsed), the second car burning
  before its own explosion (7 / 5 particles), and the OG-512 burst (30 particles 672 ms after the blast). Every other line
  of every smoke is unchanged (frame timing lines aside).
- Frame dumps (`screenshots/`, OPENGANGSTAR_OG511_WRECK_VIEW=1): the ambulance wreck before, during the explosion
  animation (burned, wheels flying, fire) and after postExplosion (smoke and fire, no wheels).
- Matrix (18 cases): byte-identical to the orchestrator's b180 (out and err) with OG-511 on, and with
  OPENGANGSTAR_OG511_LEGACY=1: no matrix case draws a damaged world car with a visible pool node, an exploding world car,
  or a world explosion without the CityPlayback car's effects, so no pin moved.

## OG-511 review

Verdict APPROVE-WITH-FIXES (`build/reviews/OG-511/review/review.md`).

- **The fade's type 25 on the fire node is the original's.** `Vehicle::Update`'s fade calls `GS3DStuff::SetMaterialType`
  (+16 scene, 25) at 0x3149e6 (SetAlpha 0x3149f4). `Vehicle::grabSceneNode` adds both pool nodes to the smoke dummy (+820,
  the bind slot +0x40) with addChild (vt+0x6c) at 0x3107c0 / 0x3107ce, so they are in the +16 subtree, and the recursion
  visits every child whatever a node's count (0x2dc0b4 only skips the set). In the `collada::CParticleSystemSceneNode`
  vtable (0x49da40; the vptr is +0x1c, after the vbase offset 0x1b0, offset-to-top and typeinfo) vt+0x94 is getMaterial
  0x2a7c0d and vt+0x98 getMaterialCount 0x2a7c05 (+0x18c: the used count of the +0x184 material array prepareMaterial
  0x2ac8f5 fills from the bind_materials, 1 here); `ISceneNode::setMaterialType` 0x2729b8 writes SMaterial+4 and dirty |= 1.
  The material is the node's own root library material (each pool instance is its own constructScene: no other car's node
  changes). `render` 0x2ab179 binds getMaterial(0) through the driver's setMaterial (vt+0x44, 0x2ab22c..0x2ab236) at every
  draw and prepareMaterial runs only at construction, so renderer 25 (TRANSPARENT_TEXTURE_VERTEX_ALPHA 0x2cbf29:
  SRC_ALPHA / ONE_MINUS_SRC_ALPHA, MODULATE; `MATERIAL_RENDERERS.md`, the city pipeline 25 of the material proof) draws
  fire.tga, made for the additive type 13, as the dark quads. SetAlpha 0x2df34c does not reach a 'daep' node, so they do
  not fade with the car.
- **hideWheels and the animator's CVisibility.** `GS3DStuff::SetVisibility` 0x2dc038 calls setVisible only on nodes with
  materials: in the wheel subtrees, the `wheel_*-node1_PIVOT` meshes. The explode animator's CVisibility tracks are on
  `wheel_*-node1` (no geometry) and hold visible at the timeline's end (heap fixture, aPickup_00), so they never show a
  PIVOT mesh hideWheels hid: the port's subtree collapse draws the same.
- **The surviving mutation** (the scene's flag 2 not reaching the pool nodes): explode's SetMaterialFlag(+16, 2, false)
  0x3130ec runs inside the dead branch, which sets the fire's flag again at 0x313c78 in the same Update; the smoke's is off
  since the grab. No CityRender caller explodes a world car outside its Update, and the city renderer draws no
  EMF_LIGHTING, so the word has no observable at a frame's end and no drawn effect: no test added.
- Comment fixes: explode's SetMaterialFlag is 0x3130ec (was 0x3130d8, the colour bytes), its SetColor calls 0x3130f6 /
  0x313108, the fade's SetMaterialType 0x3149e6 (was 0x313b4c, a timeline branch).
- Follow-ups (ticket text in the review): the Cooper's and the race rival's meshes do not draw the explode animator's node
  tracks; the CityPlayback car's smoke / fire state (`CityVehiclePose::damageEffect`, a looping instance per node) is a
  second implementation of `Vehicle::Update`'s damage branch beside the RetailVehicle words.

# OG-504: CityRender sniper mode (the Sniper, completes OG-498)

With the Sniper (weapon 8) current, the attack button no longer punches: it enters sniper mode as the original does.
The camera switches to the first-person FPSCamera (mode 4), the sniper HUD replaces the walking HUD, and the sniper
tutorial shows once. Touch, mouse and keys aim, zoom and turn. The sight's attack button snipes and the exit sight button
leaves. The world session's `RetailControlManager` and CityRender's `CitySniperState` share one implementation of
CControlManager's sniper part (`RetailSnipingControls`, retail_controls.h).

## Original (`build/reviews/OG-504/arm`)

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

## Port

- `retail_controls.h/.cpp`: `RetailSnipingControls` holds enterSniping / exitSniping / updateSniping.
  `RetailControlManager` (world session) and `CitySniperState` (city_view.cpp) derive from it.
  `RetailSniperControlHandler` takes a `RetailSnipingControls&`.
- `city_view.cpp`: `cityPlayerAttackInput`'s press with weapon type 8 / 9 calls `cityPlayerEnterSniping` (lock +
  enterSniping). With the sniper handler active, the attack input goes to `updateSniping` only. `CityPlayback::stepSniping`
  raises the handler's keyboard and VirtualButton events. `fpsEnter` / `fpsExit` are FPSCamera::enter / exit's Player part
  (bound to CityCameraHost). `cityPlayerSniperAttack` runs PlayerTest::attack's sniper branch through the shared
  `retailPlayerAttack` / `retailPlayerSnipe`, with MeleePlayerAttack's castRay(detailed), blood splash, onObjectKilled,
  raisePlayerEvent, currentWeapon and targets rows bound. The camera photo (type 9) throws, naming PlayerTest::photo.
  The hidden mesh (+0xf0 0x800) skips PlayerTest::Update's reload, lock, animation and floor. It also hides the Player's
  surfaces and gun. The on-foot stick and the car button are refused while the sniper handler is active.
- The Player carries clips 64 / 68 / 71 / 145 for the Sniper (`cityMeleeClipNames`; anim_ingame's 68 is
  combat_gun_rifle_hi_reload and 67, the RPG's, is ..._reload2). `cityPlayerGunCarried` accepts the Sniper with them.
- The OG-498 latent: `updatePlayerReaction`'s last-frame switchAnim throws only for the jump table's own cases. Every
  other id (166 from a deferred goToIdle before a switch to a one-handed gun, 189, ids above 0xd4) takes the common tail.
- `vulkan.cpp`: `bindCitySniping` binds the hooks each frame. CHudManager::sniping / walking go to RetailHud.
  CameraManager::enterMode, FPSCamera zoom / vertical angle and the camera mode go to the CityRender camera manager. The
  tutorial is pushed with sound 213. The sniper IHud's sight (component +0x70, CSniperHud::show 0x325b24) and buttons (+0x78 exit, +0x7c
  attack) are drawn on the device screen (`retail_device_screen.h`, 569 x 320; no new 480 / 320 constant). The weapon button is
  dropped while the sniper handler is active. The shop entry is not taken.
- `win32_touch.cpp`: the sniper buttons' touch regions (`setSniperButtonRegions`). A left touch that begins in the attack
  region is the attack press, and its release the attack release. A release inside the exit region is the exit. X (with
  the exit region set) or gamepad LB is the exit. Q / E / W / A / S / D / arrows (repeats included) go to the handler's
  onKeyboardEvent. `fpsTouchPoints` gives FPSCamera::processTouch its touch points (none during a menu or a button touch).
- `city_items.cpp`: a double gun's Weapon gets a second gun identity (Weapon +0x6c). PlayerTest::switchWeapon's
  Weapon::show of a double (the weapon button to the DoubleBeretta) threw "Weapon::show of a double weapon without its
  second gun" before (pre-existing since OG-497, reached by the smoke's switch back).
- `city_view.cpp`: `CityMeleeState::Weapon::muzzleMetatype`. The Player's hand shows only its current gun's flash. A
  Beretta flash time no longer reaches the Sniper, which has no flash, and so no longer throws in CityCombatDraw.

## Reachability

- Weapon 8 comes from scripts 46, 51, 65 and 66 (Item 130 -> 131: addWeapon(8), addAmmo(5)), from script 42's
  GiveWeapon(8) (79) and LimitToWeapon(8) (80, CHudManager::limitToWeapon 0x323cdd -> switchWeapon), from script 61's
  LimitToWeapon(8), and from the retail session's weapon shop (`{2500, 0x000800a3, 0x3043, "sniper", 1}`). CityRender
  plays none of these scripts (42 is unlocked by 41, 61 by 59), and its shop sells only health / vest. In CityRender play
  the Sniper is reached only through the smoke's labelled harness shortcut. The world session's RetailControlManager
  already ran sniper mode.
- Weapon 9 (the camera) has no Item and no GiveWeapon. Only LimitToWeapon(9) makes it current: script 1 (mission 31,
  unlocked by script 45) and script 73 (mission 61, unlocked by 72), the photograph missions. CityRender plays neither.
  Were one reached, CityRender would throw, not snipe: at MenuManager::setTutorialIds (the camera tutorial 12424 is not
  bound) or at the attack, naming PlayerTest::photo. (OG-504 review: allscripts.gmap commands 79 / 80 decoded,
  `build/reviews/OG-504/review/scripts/script_weapons.py`.)

## Not ported, or different (open items)

- The tutorial is dismissed by any tap (Menus::Tutorial::Notify's action 1 is its widget's OK; CityRender has no
  Tutorial menu widget). Documented deviation.
- PlayerTest::isDown is `animation == 162` for CityRender's Player (-1 is CityRender's idle, not down).
- The exit key mapping (X, gamepad LB) is the port's. The device has only the touch buttons.
- **The RPG (7) still punches.** Follow-up ticket text: "Port the RPG (weapon type 7) for CityRender's Player.
  PlayerTest::attack 0x305a1d's projectile branch reaches Character::shoot 0x2f55d1 -> Weapon::shootProjectile, which
  needs Weapon::reloadRocket's Rocket (GameObjectManager::CreateGameObjectFromMetatype(126), Rocket::Load / launch /
  Update / explode: the projectile LevelObject, its trail and its explosion through the CityRender explosion path).
  Item 123 -> 124 pickup currently stops at the Rocket (OG-493). Scripts 40 and 60 give it by GiveWeapon(7) /
  LimitToWeapon(7) (CityRender plays neither); script 41's Abuelita_00 holds it (NPCWeapon). Bind clips 65, 66, 67
  (combat_gun_rifle_hi_reload2), 69, 70, 72 and getSpecificAnimation's 169 / 192 / 206. Coordinate with the vehicle effect / explosion owner (OG-511)."

## OG-523: the aim sign and limits match the original

The port's W adds +1 degree and lowers the sight; the limits are +30 / -55. The original does the same, so nothing was
changed. Disassembly is in `build/reviews/OG-523/arm`.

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
  points it further down. Levelling the sight takes about -14 degrees: the OG-504 smoke needs 17 presses of S, going
  0 -> -15.

## Evidence (`build/reviews/OG-504/logs`)

See `build/reviews/OG-504/notes.md`.

# OG-419: a SpawnPoint car that spawns inside the collision (depenetration)

The OG-417 review found that 7 of the 182 parked SpawnPoints start inside the collision at their record heading. It
expected the original's Box2D to push such a car out by about 42 cm. At that time CityPlayback::drive refused any step
towards the face (`crossesWallInCar`). Since OG-425 every CityRender car is a Box2D 2.0.1 body in the original world, and
CityRender code does not move it. OG-419 checked that the original's push reaches the port, and when it does. No runtime
code changed: the port already runs the original solver and the original filter.

## Original (`build/reviews/OG-419/arm`)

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

OG-659: the numbers are at the authored headings. Before it every yaw was mirrored, and then points 189 and 2746 (both
named SpawnParkedCar_35) stood 43.0 and 11.8 cm inside a building's Plane; at the authored heading both are clear.

| Point | SpawnPoint | Inside | Interval (cm) | Spawn pair | Result |
| --- | --- | --- | --- | --- | --- |
| 175 | SpawnParkedCar_21 | Jump, 40.1 cm | 761.3..899.5 | refused | stays |
| 182 | SpawnParkedCar_28 | own local cliff, 41.1 cm | -57.5..-4.1 | refused | stays |
| 183 | SpawnParkedCar_29 | own local cliff, 79.2 cm | -58.4..-5.4 | refused | stays |
| 184 | SpawnParkedCar_30 | own local cliff, 32.8 cm | -57.0..-4.2 | refused | stays |
| 185 | SpawnParkedCar_31 | own local cliff, 54.0 cm | -57.3..-4.6 | refused | stays |
| 709 | SpawnParkedCarBH_26 | own local cliff, 3.5 cm | 2501.7..2861.7 | refused | stays |
| 189, turned to the mirrored heading | SpawnParkedCar_35 | Plane, 43.0 cm | -999999..2234.8 | accepted | pushed to -0.79 cm, turned 6.5 deg |
| 2746 (district 7, OG-587), turned to the mirrored heading | SpawnParkedCar_35 | Plane, 11.8 cm | -999999..1890.8 | accepted | pushed to -0.53 cm, moved 9.7 cm, turned -1.5 deg |

- The table uses PorscheBlack (metatype 116) at every point, as the OG-417 count did.
- OG-587: point 2746 is district 7's own SpawnParkedCar_35 (z 383.3, yaw -56, at about (128, 255) m; the opening
  district is 2). The test sweeps every parked point of the level; at the mirrored heading 2746 was
  the only one of district 7 inside the collision. There it overlaps one CreateStaticBodies Plane and nothing else: no Jump, and no local cliff strip (the test checks
  every overlapping shape pair, not only the deepest). The Plane lies outside `insideRetailHeightRectangle`, so its
  lower bound is -999999. The spawn pair is therefore accepted against any load-pose box, not only PorscheBlack's, and
  the position solver pushes the car out, as at 189. The port does the same; no production change is needed.
  - Because a Plane pair is accepted at any time, the culling deviation below does not change this result: if the Plane's
    body is created later (it comes into view), the new pair is accepted then too.
- The basketball-court lot (182..185, the cp28 Continue's car at 184) overlaps no Plane at all. Its "Plane collision
  outline" in the OG-417 review was the heightmap cliff (CityTerrain::walls). In Box2D that cliff is the car's own local
  cliff strips (`RetailHeightController::updateEdges`).
- So the original keeps those cars nose-in, and the port does the same. The OG-417 expectation of a 42 cm push does not
  hold for them.

## Port

No runtime change. CityVehicleBody::attach / CityVehiclePhysics run the original order: CreateBody, SetRotation,
SetPosition (SetXForm, Commit, Refilter), Stop, PhysicAttributes::Init. The world frames run the original Box2D. The
parked car's pose words read the Vehicle back (`moverFrame`).

Deviations already listed elsewhere also apply here:
- The car loads unpooled (OG-425). The original's pooled object can carry the absolute of its previous use into the
  spawn's filter test. The port always uses the load pose, as a pooled object's first use does.
- The CollisionBodyDef bodies exist inside a 9000 cm square around the car, not by camera visibility.
  - This matters for point 175 (OG-419 review). Each frame, `GS3DStuff::updateVisibility` 0x2dd7e1 destroys the bodies
    the camera does not see and creates the ones it sees again (DestroyBody 0x2ddada). A Jump body created again
    asks ShouldCollide again (b2BroadPhase::CreateProxy commits at once), this time with the car's moved box
    (781..911 cm against 761..899 cm). A parked car's velocity is 0, so the Jump is not being entered and the pair
    is accepted. So in the original the 175 car stays inside only until the Jump next leaves and re-enters the view,
    and is pushed out after that. The port asks again only when the car's 9000 cm square leaves and re-enters the
    Jump.
  - Points 182..185 do not depend on this: their local cliff strips belong to the car's PhysicAttributes and are not
    culled by visibility. Point 189 is accepted either way, because the Plane's lower bound is -999999.
- `CityVehiclePhysics::teleport` wakes the bodies. SetPosition does not, but the cars never sleep, so this has no effect.

## Evidence (`build/reviews/OG-419/logs`)

- `city_collision_test --vehicles` (ctest `city_collision_vehicles`), `verifyOverlappingSpawnDepenetration`. A flat world
  with one 20 m Plane and a first car 40 m away that keeps the Plane's body.
  - Accepted case: a parked car spawned 7.3 / 37.3 / 107.3 cm inside the Plane ends at -0.498 cm. It moves exactly the
    overlap removed, along the normal, with no turn and no health lost.
  - Clear case: a spawn clear of the Plane does not move.
  - Refused case: 10 m down, the Plane's interval (-999999..-500) misses the load-pose box. The box reaches the car after
    the first frame, but the null pair stays and the car stays inside.
- `city_collision_test <data>` (ctest `city_collision_assets`), `retailDoorParkedSpawnDepenetration`: every parked
  point of the opening district with the real terrain, Planes, Jumps and local cliffs. It checks the table above, and
  that no other point starts inside.
  - OG-587: the same sweep covers every parked point of district 7 (point 2746's). For each point inside the collision,
    every overlapping shape pair must be of the expected kind (`cityStaticOverlap`'s `every` list).
  - Mutations (OG-587 `logs/mutations.txt`): ShouldCollide accepting every static pair moves 175 out of its Jump;
    ShouldCollide refusing the static bodies east of x = 0 leaves 2746 at -11.83 cm. Both fail the test.

# OG-545: PlayerTest +368 (moveToTarget) in the vehicle host (OG-537 review FU-2)

`RetailVehicleHost::playerMoveTarget` is the Vehicle* PlayerTest +368 holds; `~Vehicle`, `Vehicle::disable`,
`Vehicle::OnDespawn` and `_processAIFlags`' `isDrivenByPlayer` compare it with `this`. The world session answers it
(K09 `RetailWorldVehiclePhysics::playerMoveTarget` through K21 `RetailWorldAiWorld::playerUnknown368`, the Player's
`moveToTarget` object word). The CityRender vehicle host (`CityVehiclePhysics::Impl`, city_vehicle_physics.cpp) answers
NULL and its `playerStopMovingTo` throws (unreachable while the answer is NULL).

## Original (`build/reviews/OG-545/arm`)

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

## Port

- `RetailPlayer::initMoveTo` (0x300dc1), `RetailPlayer::stopMoving` (0x3019c9) and `RetailPlayer::stopMovingTo` (~Vehicle
  0x311674..0x31168e: initMoveTo(0), stopMoving(false), flags240 &= ~0x1000) in retail_player.cpp, the PlayerTest car
  functions CityRender's PlayerTest (`CityRender::scriptPlayerCar`) and the world session's Player share.
- `RetailPlayerObject::stopMoving` now runs `RetailPlayer::stopMoving` over the Player's own words (one body; the
  `tests/retail_player_object.cpp` ARM oracle cases for stopMoving run it).
- No production output changes: nothing in CityRender calls the new functions yet (the binding is the follow-up below),
  and the world session's stopMoving runs the same statements.

## Reachability of CityRender's NULL

CityRender's PlayerTest stores +368 in `RetailPlayer::initDriving` (the door feed's enter press, cleared by
`onTargetReached` in the same frame; and a script's ActorGetIn of the player, `playerInitDriving(false)`). The door feed
does not run the move-to block (`RetailPlayer::updateMoveTo`, ported by OG-594 below, needs callees CityRender's
`CityPlayerCarHost` does not answer yet; the native door animation starts at the door), so after an ActorGetIn +368
keeps the car until the WaitCheckpoint tail, the next initDriving or `vehicleDisabled` (OG-466) clears it. In that window the original differs from the NULL answer at:
- `~Vehicle` of that car: the original runs initMoveTo(0), stopMoving(false), flags240 &= ~0x1000.
- `isDrivenByPlayer` when +312 is NULL and +372 != 0 (+312 = car takes precedence; +372 == 0 answers false either way).
The CityRender readers outside the vehicle host already use the word: GS3DStuff's keep (vulkan.cpp
`cityForceDespawnKeeps` 0x2dc3e0, the checkForDespawn keep 0x2dd29c), CopVehicleController (`CityAiManager::Player::object368`).

## Follow-up (CityRender wiring; city_vehicle_physics.cpp / vulkan.cpp, not in this ticket's files)

1. `CityVehicleCallees` gains `std::function<bool(const RetailVehicle &)> playerMoveTargetIs` (bound in vulkan.cpp:
   `city.scriptPlayer.moveToTarget` names the CityPlayback car's actor, compared by object word through
   `cityPlayerObjectName`, never through `playback.vehicle->physics`, which `std::unique_ptr::reset` has already
   cleared while that physics' ~RetailVehicle runs) and `std::function<void()> playerStopMovingTo` (bound to
   `city.scriptPlayerCar.stopMovingTo(*city.scriptPlayerCarHost)`, creating the host as the OG-466 disable does).
2. `CityVehiclePhysics::Impl::playerMoveTarget`: `callees && callees->playerMoveTargetIs && car &&
   callees->playerMoveTargetIs(*car) ? car.get() : nullptr`, keeping a raw `RetailVehicle *` taken at construction for
   the destructor (not the AI world: the OG-537 review found `contacts.impl().vehicleAi()` unsafe from ~RetailVehicle).
   A word naming another object answers NULL, which equals the original at every reader (they compare with `this`).
3. `playerStopMovingTo`: call the callee (throws when unbound, as now).
4. Test in city_vehicle_physics' test: ~RetailVehicle with +368 naming the car runs stopMovingTo (+368 cleared,
   flags240 & 0x1000 cleared, mode 1); isDrivenByPlayer with +312 NULL, +368 the car, +372 7.

Evidence: `build/reviews/OG-545/notes.md`.

## OG-594: PlayerTest::moveTo and the Update move-to block (the +368 consumer)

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

Port: `RetailPlayer::moveTo`, `RetailPlayer::onTargetCancelled`, `RetailPlayer::updateMoveTo` (retail_player.cpp), with
the RetailPlayerHost callees `raiseNpcVehicleEvent`, `vehicleIsDead`, `stop`, `doorPosition`, `isDoorClear`,
`doorFront`, `setDestination`, `adjustedDestination` and `orientTowards`, which throw `unbound host` where a host does
not answer them. `RetailPlayerObject::onTargetCancelled` runs the shared body. tests/retail_player.cpp replays 57
original executions (og594_oracle.py) and an ActorGetIn walk (+368 kept while the door is farther than 30 cm, cleared at
the arrival with +372 = 1). No production output changes: neither CityRender's door feed nor the world session's
Player (its own block over `RetailPlayerObjectHost::moveTo`, a strict stop after `isDoorClear`) runs the new body yet.
OG-603 (below) replaces the world session's copy.

Follow-up (vulkan.cpp / city_view.cpp, not in this ticket's files): `CityPlayerCarHost` answers the nine callees (the
door dummies of the CityPlayback car's actor, the player's `CityPlayback::walk` destination for setDestination /
adjustedDestination, PlayerTest::orientTowards over the player pose, `CityPlayback::stop` for PlayerTest::Stop, the
`CityAiManager` event queue for EvNPCVehicle), and `feedCityPlayerDoorAnimation` calls
`city.scriptPlayerCar.updateMoveTo(*city.scriptPlayerCarHost)` before the door feed's frame, with the player's walk to
the door started by the anim 188 run. Exact steps: `build/reviews/OG-594/notes.md`.

### OG-602: CityRender runs the one body

`CityPlayerCarHost` (vulkan.cpp) answers the nine callees and `feedCityPlayerDoorAnimation` runs, in PlayerTest::Update's
order: +336 = delta / 1000 (0x304fa8), CheckDestination or adjustedDestination = destination (OG-615, below),
`RetailPlayer::updateMoveTo`, the door feed's frame (whose `RetailPlayerDoorFeed::frame` runs CControlManager::update's
enter press, handleEnterCarPressed 0x32e5d9 -> initDriving(true) 0x32e5e2, after its step loop), then
`CityPlayback::runPlayerMoveTo`. `CityPlayback::drive` no longer seats the player at the press: it reports the press
(`carEnterPressed`) and steps the parked car, whose Vehicle the press loads (`playerCarVehicle`; the original's exists
from Vehicle::Load). The door clips start from updateCarInteraction case 1's Vehicle::openDoor
(`CityPlayback::beginPlayerCarEntry`, also the legacy press's body). The door dummies are the +316 / +320 words
CityRender's loadScene stores (OG-610). Stand-ins: `runPlayerMoveTo` moves the player at `cityPlayerRunSpeed` along
GetFront while anim 188 plays with +368 set, in place of Character::updateAnimation 0x2f3489's sampled root motion
(as walk() does for PlayerTest::move). The player's b2Body for isDoorClear is `CityCharacterBody::collisionBody()`
(OG-615, below).
`OPENGANGSTAR_OG602_LEGACY_DOOR_FEED=1` (implied by `OPENGANGSTAR_OG527_LEGACY_EXIT=1`) restores the entry at the press.
The paragraph "Reachability of CityRender's NULL" above predates this: the door feed now runs the move-to block.

### OG-603: the world session runs the one body

`RetailPlayerObject::update` runs `RetailPlayer::updateMoveTo` (through `RetailPlayerObject::updateMoveTo`) in place of
its own copy of the block, and the K05 `RetailWorldPlayerFrame::moveTo` no longer stops strictly after `isDoorClear`.
The block's `moveTo` call goes through `RetailPlayerHost::runMoveTo` (default: `RetailPlayer::moveTo` over the same
host). The Player's CarHost forwards it to `RetailPlayerObjectHost::moveTo`, the owner of the Player's Vehicle words,
so the OG-110 fixture keeps that call as its recorded endpoint. The world session answers it with
`RetailPlayerObject::moveToVehicle`, which is `RetailPlayer::moveTo` over the Player with the K05 part bound as its
`RetailPlayerMoveToDoors`:
- `doorPosition`: ISceneNode::getAbsolutePosition 0x273b3d of +316 / +320 (AbsoluteTransformation elements 12..14).
- `isDoorClear`: RetailVehicle::isDoorClear with the Player's collisionBody (PlayerTest +184).
- `doorFront`: ISceneNode::getAbsoluteTransformation 0x272875 (`adds r0, #0x24`), elements 4..6.
The ISceneNode vtable (0x490830, address point +0x1c) holds 0x272875 at vt+0x38 and 0x273b3d at vt+0xb8, and
functions.tsv has no other getAbsolutePosition / getAbsoluteTransformation. setDestination / adjustedDestination /
stop / setAnim / GetPosition / GetFront are this Player's own Character state, and orientTowards / EvNPCVehicle /
isDead go to the K05 part as before. A NULL +316 / +320 is the original NULL dereference (0x3023a6 / 0x3023b6).
tests/world_host_player_frame.cpp (`moveToWorldSession`) runs the body over a Vehicle loaded through the non-pooled
scene block: the far, near, blocked and no-clear-door cases, and the block's EvNPCVehicle, arrival and dead-car cancel.
Evidence: `build/reviews/OG-603/notes.md`.

# The car button's exit on CityRender (OG-604)

The player leaves a car through CDrivingControlHandler::onEvent's car button (HUD.md "OG-604: the car button on
CityRender"). It no longer uses CityPlayback::drive's stand-in exit (speed under 90 cm/s and a +-210 cm side ground test,
in the press's frame), which is kept only under OPENGANGSTAR_OG527_LEGACY_EXIT=1 and OPENGANGSTAR_OG508_LEGACY_480=1.

* The door words: Vehicle +316 / +320 are the pooled door dummies (grabSceneNode) or, for an unpooled Vehicle,
  Vehicle::Load's `getSceneNodeFromUID("dummy_door_front_left-node")` (0x3101de, stored at 0x3101e8) and
  `("dummy_door_front_right-node")` (0x3101ee, at 0x3101f8). RetailVehicle::loadDoorNodes stores them (OG-606:
  loadUnpooledScene; OG-610: CityRender's CityVehiclePhysics::loadScene), and `retailDrivingDoorNode`
  (world_host_controls_drive.h) reads the word only, with no UID lookup of its own. world_host_controls_drive_test's
  `doorSelection` pins left and right.
* The door the player leaves by: the button's stopDriving(6, left) stores `CityVehiclePose::buttonExitSide`
  (Character::positionInVehicle). Vehicle::getNearestDoorDummy (CityPlayerCarHost::nearestDoor) and drive()'s
  scripted exit use it, falling back to the other side only when the ground test fails. Without it (ActorGetOut, the
  stand-in) drive() tries the right side (-210 cm) first, as before.
* The stores of the old stand-in (speed 0, gear 1, the lights off, startDoorAction) were the statements of drive()'s
  exit block, which it shared with the scripted (ActorGetOut) exit. That block is unchanged and now runs for the car
  button's exit too: with the clips after PlayerTest case 6's Vehicle::immobilize (the speed is already 0) and
  openDoorFromInside, without them in the press's frame.
* Above 18 km/h the original jumps out (PlayerTest::stopDriving 0x3047f6, +372 9). That path has no CityRender
  presentation, so the press is refused and counted (`carButtonJumpOutsUnported`).

# OG-606: Vehicle::Load's +316 / +320 door words (OG-604 follow-up 3)

## Original (`build/reviews/OG-606/arm`)

Vehicle::Load 0x30ff41, non-pooled block (s_nodePoolID == 0xff), 0x3101d6..0x3101f8:
- `ldr r0, [r7, #0x10]` (the vehicle's +16 scene), `bl getSceneNodeFromUID` (0x3101de) with the GOT-relative literal
  0x310344 (0xfff6f578 -> 0x41f5c0 "dummy_door_front_left-node"); `str r0, [r7, #0x13c]` (+316) at 0x3101e8.
- The same with 0x31034c (0xfff6f594 -> 0x41f5dc "dummy_door_front_right-node") at 0x3101ee; `str r0, [r7, #0x140]`
  (+320) at 0x3101f8.
- No NULL test: a missing dummy stores NULL.

Vehicle::setupSceneNode 0x309b28 / 0x309b36 reads the same two literal words (0x309cec / 0x309cf4), so pool words
3 / 4 are the same lookups. grabSceneNode copies them into +316 / +320 at 0x3104dc..0x3104ea.

## Port

- `retailVehicleDoorNodeUid(left)` (retail_vehicle.h) is the one pair of UID strings. setupSceneNode's parameters 3 / 4
  and Load's door statements both use it.
- `RetailVehicle::loadDoorNodes(scene)` is the two statements. It writes pooledScene().leftDoor / rightDoor, the words
  grabSceneNode writes for a pooled vehicle, so every reader (isDoorClear, the moveTo doors, OG-604's car button) has
  one source. loadUnpooledScene runs it in place. It throws on a scene other than the vehicle's +16 and on a pooled
  vehicle (that vehicle never reaches the block). Both throws are port-side guards with no retail counterpart (the
  original reads +16 itself and branches past the block when s_nodePoolID != 0xff); they stop on misuse rather than
  overwrite the grabbed or another scene's words.
- No runtime caller changes. CityRender's stand-in (`CityVehiclePhysics::loadScene`, city_vehicle_physics.cpp) still
  binds only +324 / +676..+688 / +692 through bindSceneNodes. Its car's +316 / +320 stay NULL until it calls
  loadDoorNodes (follow-up in `build/reviews/OG-606/notes.md`). OG-610 adds that call (WORLD_LOAD.md "CityRender's
  Vehicle::Load scene block (OG-610)").

Tests: tests/retail_vehicle.cpp `og606` (both doors, left only, right only; the left / right identities by their
x; NULL for a missing dummy; isDoorClear on the NULL word; the foreign scene) and the pooled row in `og339::pooled`
(grabbed words are the pool scene's dummies; loadDoorNodes rejects a pooled vehicle). The grab oracle's vehicleState
still matches the pooled words.

# OG-615: CityRender's player runs Character::CheckDestination

## Original (`build/reviews/OG-615/arm`)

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

## Port

- `CityPlayback::playerDoorClear(vehicle, left)`: Vehicle::isDoorClear with `CityCharacterBody::collisionBody()`
  (PlayerTest +184). OG-602's search of the PhysicAttributes world for the body with the player's Box2DUserInfo owner,
  and its `terrain` parameter, are gone; the result is the same body (or NULL without a player body).
- `CityPlayback::checkPlayerDestination()` runs `CityCharacterBody::checkDestination` (the shared Character::
  CheckDestination body, `retailCheckDestination`) from the pose's GetPosition to `playerDestination`, writing
  `playerAdjustedDestination` (+0x6c) and `playerDestinationReachable` (+0x78). It throws without the player's body or
  its PhysicAttributes, or when the body's group is not their index + 1 (no retail counterpart).
- `feedCityPlayerDoorAnimation` runs it when `!cinematic || (flags240 & moveToTargetFlag)`, otherwise copies the
  destination (0x305050). This replaces two OG-602 deviations: "CheckDestination's player ray is not ported" and the
  body "found by its Box2DUserInfo owner". The "OG-602: CityRender runs the one body" section above now points here.
- `prepareCharacterBodies` now makes the player's PhysicAttributes (`CityPlayerPhysicAttributes`) just before PlayerTest's
  body, as the constructor does, so the body's circle takes `groupIndex()` at creation and every frame's CheckDestination
  has the index, including the frames before the first PhysicAttributes::Init (CityPlayback::initTeleportedPlayerPhysics
  then initialises the same PhysicAttributes). Before, they appeared only at Init and the body got its group later
  (setGroupIndex), so the first frames would have had group 0.

Tests: tests/retail_player.cpp `testCityCheckPlayerDestination` (flat heightmap): refusal without the body; the body's
PhysicAttributes exist from prepareCharacterBodies with group = index + 1 and CheckDestination runs before Init; a clear
run from Z 100 to Z 0.1 copies the destination itself and sets +0x78; a run through a payphone fight NPC's circle clears it
and stores canGoToPoint's adjusted point.

# OG-608: the jump-out above 18 km/h (the car's side)

The car button above 18 km/h now runs PlayerTest::stopDriving's jump branch (0x304856) and updateCarInteraction cases 9 / 10 / 11.
This replaces the OG-604 refusal described above. HUD.md "OG-608" lists the PlayerTest statements and the player's side.
The car's part:
- Vehicle::stopDriving's setDriver(0) is CityRender's seat (CityVehiclePose::occupied). It is left at case 9's placement
  (CityPlayback::placeJumpOutPlayer), with gear 1 and the lights off. No Vehicle::immobilize or Stop runs on this path.
  The car keeps its speed, and drive()'s unoccupied step coasts it with zero input. The smoke's car went on 1009 cm.
- Vehicle::openDoorFromInside 0x3139f9 runs twice: at stopDriving's 0x30485a and at case 9's 0x30450e. Each starts the
  left door's `car_exit_car` clip on CityVehiclePose::jumpOutDoor and plays playEx(122) (0x313a40..0x313a5a). drive()
  advances the clip by deltaMs * doorAnimationScale (setDoorAnim 0x30a52d's setScale). vehicleDoorFrame draws it while
  there is no doorAction. At its end, CityRender plays the closed sound 113, as the timeline callback's
  Vehicle::onDoorClosed 0x3138d5 does.
- CityPlayerCarHost::vehicleFields returns the Vehicle's doorAnimationScale / entryAnimationScale (RetailVehicle::Tuning,
  the Car record +120 / +112) once the car's Vehicle exists. Before, they were 1. Only the jump-out reads them: the clip-7
  rate and the door clip rate.
- GetRotation (LevelObject 0x316899) and GetRight (0x317855) come from the car's RetailVehicle scene: its root rotation and
  its cached absolute matrix.
- Partial, level cars only (a SpawnPoint car's jump-out opens its Vehicle's own door: "OG-546"): the door clip is not
  RetailVehicle::openDoorFromInside on the Vehicle's door animators (+760 / +764). CityRender draws the player car's doors
  from the actor's door clips.

# OG-614 (CityRender part): the player's root motion moves the body (the car's side)

HUD.md "OG-614 (CityRender part)" covers the player. The car's side:
- The walk to the car door (PlayerTest::moveTo's run, OG-602) now moves the player body by the run clip's root velocity
  (Character::updateAnimation through CityPlayerAnimationHost), not by runPlayerMoveTo's constant-speed step. The
  door is reached a few frames later or earlier than before, so every scripted car entry after it shifts by those
  frames (arrest18 / death18: the pier cinematic starts 1 frame later).
- A cancelled walk (PlayerTest::onTargetCancelled 0x301569) ends the run through PlayerTest::Stop's setAnimation(212)
  (CityPlayerCarHost::stop). The first frame of the run measures its root from the idle's root, as the original's idle
  165 on the clock leaves it (HUD.md "OG-614", the root cache).
- The jump-out above 18 km/h (OG-608): clips 7 / 8 move the player body by root velocity with the collisions removed.
  CityCharacterBodies::Entry::afterPhysics reads the body back during 7 / 8 even though the collisions are removed,
  because the original's +180 stays. `cityPlayerJumpOutRootMotion`, the linear stand-in, runs only under
  `OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1`.
- No car code changed. CityPlayerCarHost::setAnim / setAnimation hand the moveTo run to
  `CityPlayback::playerMoveToRunAnimation`, which starts it and ends it.

# OG-623: the door feed before the world step (the car's side)

HUD.md "OG-623" has the ARM order and the player's side. The car's side:
- drive()'s door part (the player's door clip advance and its end, the enter press) runs before the door feed when the
  feed runs in PlayerTest::Update's place (CityPlayback::stepPlayerDoorBeforeFeed, doorStepBeforeDrive). drive() then
  skips both and only keeps its early return while a door clip plays. driveGatedCar / advancePlayerDoorAction are the
  shared gates and advance, so the legacy order (OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER=1) runs the same statements inside
  drive().
- A door clip that updateCarInteraction case 1 starts (Vehicle::openDoor at the walk's arrival) now starts before that
  frame's drive(), which then returns early: the parked car takes no step in that frame (it took one before, with the
  feed after the world step).
- The exit press's case 6 (Vehicle::openDoorFromInside) and the jump-out's case 9 (the seat left, the car going on
  driverless) now run before that frame's world step, as PlayerTest::Update precedes GS3DStuff::update's physics loop.
  Matrix cp19_leave: the seat is left 1 frame after the press (was 2).
- The Vehicle part reads the seat (the pedals' seatedBeforeDrive) and getVehicle (playerVehicleHidden) as they stood
  before the feed, since Vehicle::Update's list-1 loop (0x2e0816) precedes PlayerTest::Update (0x2e08a4).

# OG-627: the door feed's +312 store is checkVehicleProximity's (the car's side)

ARM (`build/reviews/OG-627/arm`, llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so):
- GS3DStuff::checkVehicleProximity 0x2dc715 is the frame's +312 store: NULL at 0x2dc8a4, the nearest car with a clear
  door at 0x2dc928. GS3DStuff::update calls it once, at 0x2e0c00, after PlayerTest::Update 0x2e08a4 and the physics loop
  (b2World::Step 0x2e095a), only while +372 is 0 (0x2e0a2a) and the player is not in a vehicle: flags240 0x400 clear
  (0x2e0a1a), or set with the Character getVehicle (vt+0xbc, 0x2e0b98) NULL. The feed's `inVehicle` is that test.
  The .so's other +312 writers are outside that store: PlayerTest::PlayerTest, PlayerTest::initDriving's press branch
  (0x30197c, NULL), Script::executeCommand, ScriptManager::moveObject and Vehicle::disable / OnDespawn / ~Vehicle.
- PlayerTest::Update 0x304ec9 writes no +312: its three +312 accesses (0x304fec, 0x3052fe, 0x305336) are loads, and every
  register-offset word store in it resolves to another field (arm/findings.txt lists them).
- So RetailPlayerDoorFeed::frame's end-of-frame store stands for checkVehicleProximity, not for PlayerTest::Update.

Port: RetailPlayerDoorObservation::callerChecksVehicleProximity. With it the caller runs checkVehicleProximity itself
after its world step and the frame makes no end-of-frame +312 store (the onFoot step's stand-in for a seat made
without the walk, RetailPlayerDoorFeed::step, still stores the observed car); a vehicleInProximity observation with
the flag is refused (std::logic_error) before the frame touches the player. Without it (the default observation,
which both of CityRender's feed calls in vulkan.cpp still pass; no other production code runs the feed) the frame
still ends with the store, unchanged. CityRender's switch-over (passing the flag from its door-before-world-step
order instead of the observation built to leave +312 unchanged) is a follow-up in vulkan.cpp, written in
`build/reviews/OG-627/notes.md`. Test: tests/retail_player.cpp testDoorFeedCallerChecksVehicleProximity.

# OG-628: CityRender's door feed leaves +312 to checkVehicleProximity

ARM (`build/reviews/OG-628/arm`, llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so, sha256 b322b642...):
- GS3DStuff::update reaches its one GS3DStuff::checkVehicleProximity call (0x2e0c00) this way. 0x2e0a1a..0x2e0a20 tests
  PlayerTest flags240 (+0xf0) bit 0x400. Clear: on to 0x2e0a24. Set: 0x2e0b90 calls vt+0xbc on the Character subobject
  (this + 4) at 0x2e0b98; non-NULL skips the call (0x2e0b9e -> 0x2e0a36), NULL returns to 0x2e0a24. 0x2e0a2a..0x2e0a34
  then tests +372 (0xba << 1): 0 goes to 0x2e0bfa and the call at 0x2e0c00; anything else skips it.
- vt+0xbc is PlayerTest::getVehicle: the secondary (Character-in-PlayerTest) vtable of _ZTV10PlayerTest 0x4aaf30 has its
  address point at 0x4aaf6c (offset-to-top -4 at 0x4aaf64), and 0x4aaf6c + 0xbc = 0x4ab028 holds 0x30121c, the
  non-virtual thunk (`sub r0, r0, #4`, then PlayerTest::getVehicle 0x301231). That getVehicle returns +0xc0 (the vehicle
  word) except in a cinematic with +376 clear and no blocking commands skipped, where it returns NULL
  (RetailPlayer::getVehicle).

Port:
- vulkan.cpp feedCityPlayerDoorAnimation: with the feed before the world step (CityPlayback::doorStepBeforeDrive) the
  observation is `vehicleInProximity = false; callerChecksVehicleProximity = true` (OG-627's flag). The feed's frame
  makes no end-of-frame +312 store; checkCityVehicleProximity after the world step is the frame's only one. The
  observation OG-623 built to make the feed's store leave +312 unchanged is gone.
- checkCityVehicleProximity's guard is cityCheckVehicleProximityRuns (city_view.cpp): `!(flags240 & 0x400 &&
  getVehicle(host)) && +372 == 0`, getVehicle called only with 0x400 set. Before, it tested 0x400 alone. They differ
  only with 0x400 set and getVehicle NULL (no vehicle word, or a cinematic with +376 clear). stopDriving 0x304701 clears
  0x400 where it clears +376, and finishedStopDriving sets +376 again, so no smoke or matrix case reaches that state.
- The legacy door order (OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER=1 and the toggles implying it) is unchanged: the feed runs
  after the world step with the default observation and its own last store; checkCityVehicleProximity is not run.

What moved: nothing. The feed's old store kept +312 when it named the observed car, and wrote NULL otherwise. It could
only change +312 when +312 named some car other than the observed CityPlayback car. Even then, checkCityVehicleProximity
overwrites +312 later in the same frame, so the difference lasts only until that call, after the world step. The smokes
and the three matrices are byte-identical to their references (build/reviews/OG-628/notes.md).

Test: tests/retail_player.cpp testCityCheckVehicleProximityGuard. It covers the guard's nine cases, including whether
getVehicle is called. Mutation: going back to the 0x400-only test fails it.

## OG-632: PlayerTest::getVehicle at GSFailure, PlayerTest::Update's death test and Script::rewind

Original (llvm-objdump --mcpu=arm1136jf-s, libsanangeles.so sha256 b322b642...):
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
  0x301231 (OG-628 above): +0xc0, except NULL in a cinematic with +376 (+0x178) clear and no blocking commands skipped.

Port: the three sites now call RetailPlayer::getVehicle (one body) on the native PlayerTest's host:
- city_view.cpp cityFailureCameraSeated / cityRewindKeepsPlayerCar take the host (RetailPlayerHost*, required with the
  native PlayerTest, nullptr without the clips) and call getVehicle only after the 0x400 test, as the original. The
  plain-word versions are gone (one body each). vulkan.cpp cityPlayerSeatedForFailure (GSFailure's camera test and the
  death test, which already shared cityFailureCameraSeated) and cityRewindPlayerSeatedInCar bind them with the host
  cityPlayerVehicleIsPlaybackCar uses (cityPlayerGetVehicleHost), so vt+0x1c and vt+0xbc in the rewind read the same
  cinematic state. Without the player car clips nothing changes (the car's occupancy).
- RetailPlayerDoorFeed::frame's end-of-frame +312 store (the legacy door order only; the default order's store is
  checkCityVehicleProximity's, OG-628) tests 0x400 and getVehicle, as GS3DStuff::update's guard (0x2e0b98). The press
  guard above it keeps the plain word: it is not a getVehicle call but the stand-in for which CControlManager handler
  holds the car button.
- No legacy toggle: no smoke or matrix output moves (below), as OG-627 / OG-628.
- Vehicle::disable 0x310fa9 also calls vt+0xbc (0x3110f0); RetailPlayer::vehicleDisabled keeps the plain word there,
  which is equivalent: it runs only after PlayerTest::getVehicle (vt+0x1c, 0x310fd2) returned the (non-NULL) car with
  no state change between the two calls.

When the words differ: getVehicle and the plain word disagree only with 0x400 and the vehicle word set while +376 is
clear, in a cinematic without skipped blocking commands. +376 has three writers in the .so (the ctor 0x3037b4,
stopDriving 0x30471a = 0, finishedStopDriving 0x301e74 = 1), stopDriving clears 0x400 with +376, and PlayerTest::Update
calls finishedStopDriving whenever +372 is 0 with +376 clear (which drops the vehicle word). So the state needs
updateCarInteraction case 5 to seat a player whose stopDriving has not been finished (a re-entry started before the next
Update, e.g. right after teleportTo from a seat) and lasts until the next PlayerTest::Update.

Tests: tests/retail_player.cpp testCityFailureAndRewindGetVehicle (seven seat / cinematic / +376 / skip cases for both
tests, whether getVehicle is called, isDead and vt+0x1c before vt+0xbc, and OG-466's clips cases from
tests/city_collision_script.cpp verifyRetrySeatTest, which keeps the no-clips cases) and
testDoorFeedProximityGuardGetVehicle (the case 5 seating frame in a cinematic with +376 clear makes the store; skipped,
+376 set and outside a cinematic do not). Mutations: each site back to the plain word fails them.

# OG-633: the door feed's move-to block follows the reload and the lock block (the car's side)

COMBAT.md "OG-633" has the ARM order and the player's side. The car's side:
- CityRender's door feed now runs in two parts on the passes with the feed before the world step. The CheckDestination
  part comes right after drive()'s door part (stepPlayerDoorBeforeFeed), where the whole feed ran. The move-to block
  (PlayerTest::moveTo, EvNPCVehicle) and the +372 dispatch (updateCarInteraction's door phases, Vehicle::openDoor, the
  enter press, finishedStopDriving) run after the pass's weapon reload and lock block, still before
  updatePlayerAnimation, the control part and drive()'s world step. checkCityVehicleProximity stays after the world step.
- The feed's sounds (case 1's Vehicle::openDoor) are collected from the second part. They play at the same point as
  before.
- In the original the hidden-mesh path (0x304f92 with +0xec & 0x800, i.e. driving) runs neither the move-to block nor
  the dispatch: updateCarInteraction 0x3054b2 is reached only from 0x30535e on the on-foot path. The port still runs
  the feed while seated; this ticket does not change that. Its reload and lock block skip a seated player
  (playerTestOnFootPath), so the split is a no-op for them there.
- Seat changes inside the dispatch now follow the pass's reload and lock block, as 0x30510a / 0x3051f0 precede
  0x305354. In a pass whose dispatch seats the player or leaves the seat, the reload and the lock block see the seat as
  it stood before the dispatch (before OG-633: after it). The port's "seated in an occupied car" stands in for the
  hideMesh bit (playerTestOnFootPath). No smoke or matrix case has an empty clip or a lock target in such a pass, so
  no output moves.
- Toggle OPENGANGSTAR_OG633_LEGACY_DOOR_BEFORE_LOCK=1 (implied by OPENGANGSTAR_OG631_LEGACY_ONFOOT_RELOAD=1 and
  OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER=1) keeps the whole feed in the first place.

# OG-636: no move-to block or +372 dispatch on PlayerTest::Update's hidden-mesh path (the car's side)

ARM (port/build/reviews/OG-636/arm; llvm-objdump --mcpu=arm1136jf-s, libsanangeles.so sha256 b322b642...ea8a):
- 0x304f92 tests PlayerTest +0xf0 bit 0x800 (`lsls r1, r3, #0x14`). Set, 0x304f98..0x304fbe (the scene / shadow
  node hiding behind +0xc0) and then CControlManager::update 0x304fc2. The +336 store 0x3051c2, the move-to block
  0x3052c8 and the +372 dispatch 0x305354 are on the on-foot path 0x305104 only.
- The bit's only writers are PlayerTest::hideMesh 0x300d85 (`orrs` 0x800) and showMesh 0x301595 (`ands` 0xfffff7ff).
  Their only callers in the .so are startDriving 0x303b26, stopDriving 0x3047cc, FPSCamera::enter 0x333fa6 / exit
  0x3340de and SniperControlHandler::onKeyboardEvent's debug keys 0x32f29c / 0x32f290. Neither address is stored
  anywhere else (only .dynsym / .symtab hold it), so nothing calls them indirectly.
  OG-636 review: two more stores reach the bit, and both zero the whole word, so 0x800 and 0x400 go together:
  PlayerTest::Respawn 0x304a2e (+0xf0 = 0; the port's cityRespawnPlayer flags240 = 0 and movementFlags = 0) and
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

The port's model of the bit:
- The sniping half: CityPlayback::playerMeshHidden (playerCombat.movementFlags 0x800, set by fpsEnter / fpsExit).
- The driving half: CityPlayerCarHost::hideMesh / showMesh store nothing (playbackPlayer only checks the pose). But
  RetailPlayer::startDriving / stopDriving call them exactly where the original does, and RetailPlayer's flags240 0x400
  flips in the same call: updateCarInteraction case 5 sets it after enterCar, and stopDriving clears it after showMesh.
  So at every 0x304f92 test the driving half equals the native PlayerTest's flags240 & 0x400.
- CityPlayback::playerTestMeshHidden is that test, in one body: playerMeshHidden() or playerTestSeatFlag (bound by the
  renderer to scriptPlayerCar.flags240 & inVehicleFlag; the car's occupancy without the player car clips, as CarBar's
  seatFlag does).
- playerTestOnFootPath (OG-631: the weapon reload and the lock block) now uses it. Before, its driving half was
  CityVehiclePose::occupied, which is set at case 1 (beginPlayerCarEntry) and cleared at the end of the exit clip.
  That wrongly took the hidden-mesh path for the whole entry and exit.

The change (vulkan.cpp feedCityPlayerDoorAnimation's shared rest, the split's second part and the whole feed alike):
- With playerTestMeshHidden() set, the feed skips the +336 store and RetailPlayer::updateMoveTo.
- RetailPlayerDoorFeed::frame gets the same test (RetailPlayerDoorObservation::meshHidden) and asks it before each
  +372 dispatch it runs: the frame's first one and its in-frame catch-up dispatches. It must ask each time because
  the bit flips inside the frame: case 5's enterCar sets 0x400, and the exit step's stopDriving clears it.
- The feed's other parts still run on both paths. The exit step's stopDriving (the CDrivingControlHandler press), the
  enter press (CControlManager::update 0x304fc2, which both paths reach) and the proximity store (GS3DStuff::update's
  checkVehicleProximity) are outside the skipped code. The phase steps' switchAnim at a clip's end is not: its only
  caller is updateAnim 0x30405a, called only at 0x30539a on the on-foot path (OG-636 review). It runs only at the end
  of a door clip, and no door clip plays with 0x800 set (the entry's end before case 5, the exit's after
  stopDriving), so running it on both paths changes nothing.
- Toggle OPENGANGSTAR_OG636_LEGACY_HIDDEN_MESH_FEED=1 (cityOg636LegacyHiddenMeshFeed: the variable or
  cityOg633LegacyDoorBeforeLock(), so every older legacy toggle implies it) restores the old behaviour: no gate in the
  feed, and the occupancy as playerTestMeshHidden's driving half.

What moved: nothing. All 34 smoke logs (frame timing lines ignored) and all matrix cases are byte-identical to the
references. They are also identical with the toggle. Reasons:
- Seated, the skipped dispatch and move-to block were no-ops (above). No case seats the player with +372 non-zero or
  +376 clear.
- The reload and the lock block now also run during the door clips (occupied, 0x400 clear). No case reaches a reload
  (an empty clip) or a held lock target there: initDriving's _SetTarget(0) precedes the entry, and case 6's
  _SetTarget(0) precedes the exit clip.

Open items (not changed here):
- RetailPlayer::flags240 never holds 0x800. In the original, Character::setAnimation (0x2f1d91,
  isAnimationLocked(movementFlags)) refuses every clip while the bit is set. That includes case 5's own
  setAnimation(-1) at 0x3042a4, which runs after enterCar's hideMesh. The port's characterSetAnimation tests
  scriptPlayerCar.flags240 & 0x800, which only the sniping path could set, so it applies that -1.
- updateAnim 0x30539a is on the on-foot path too. CityPlayback's updatePlayerAnimation / updatePlayerReaction still
  test only playerMeshHidden() (sniping), not the driving half.
- +336 = (realTime - +332) / 1000 and +332 is stored only on the on-foot path (0x30541c). So the first on-foot Update
  after a seated or sniping stretch sees the whole stretch. The port stores this pass's delta. Nothing that the port
  runs reads +336 in that pass: updateCarInteraction calls no orientTowards, and the lock block's is OG-637.

Tests: tests/retail_player.cpp testDoorFeedHiddenMeshDispatch (the gated entry's callees equal the ungated one's; a
seated dispatch that would act is skipped; the exit press re-enables the next frame's case 6; an exit observed in one
frame runs its catch-up dispatches; sniping skips the dispatch) and testCityPlayerTestMeshHidden. Mutation: reading
meshHidden once per frame instead of at each dispatch fails the one-frame exit case.

# OG-639: PlayerTest +0xf0 bit 0x800 stored on the port's player; Character::setAnimation refuses while it is set

ARM (port/build/reviews/OG-639/arm; llvm-objdump --mcpu=arm1136jf-s, libsanangeles.so sha256 b322b642...ea8a;
arm/OG639_excerpts.txt):
- PlayerTest::hideMesh 0x300d85 stores first (`orrs` 0x800 into +0xf0 at 0x300d8e), then calls the +0xb4 scene node's
  vt+0x50 setVisible(false). showMesh 0x301595 is the same with `ands` 0xfffff7ff (0x30159e) and setVisible(true).
- The direct `bl` callers in .text (arm/direct_callers.txt) are the ones OG-636 found: startDriving 0x303b26, stopDriving
  0x3047cc, FPSCamera::enter 0x333fa6 / exit 0x3340de, SniperControlHandler::onKeyboardEvent 0x32f29c / 0x32f290 (the
  '4' / '3' debug keys). The OG-636 review's other writers zero the whole word: PlayerTest::Respawn 0x304a2e and
  Character::init 0x2f1728 (vt+0x7c, _ZTV10PlayerTest's 0x4aafe8: PlayerTest does not override it).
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

The port before: CityRender keeps the player's Character word in two copies, the Character clock's
(CityPlayback::playerCombat.movementFlags: Character::setAnimation's guard, updateAnim, the melee code) and the native
PlayerTest's (RetailPlayer::flags240, CityPlayerCarHost::characterSetAnimation's guard, RetailPlayer::setNextAnimation).
Respawn's 0x304a2e store already zeroes both (cityRespawnPlayer), and ScriptManager's setNextAnimation(-1) writes both.
hideMesh did not: FPSCamera::enter / exit stored 0x800 into the clock's copy only, and startDriving / stopDriving's
hideMesh / showMesh (CityPlayerCarHost) stored nothing. So the native copy never held 0x800 and the port applied case
5's setAnimation(-1); the clock's copy held only the sniping half, so updateAnim ran while seated. The world session's
Player (RetailPlayerObject::hideMesh) already stored the bit into its one Character word.

The change:
- CityPlayback::playerTestHideMesh(bool) is PlayerTest::hideMesh / showMesh's store, on both copies: the clock's
  movementFlags, and the native PlayerTest's flags240 through the playerTestMeshStore hook (bound by bindCityAiManager
  with the player car clips; without them there is no native PlayerTest, as for Respawn's flags240 store). fpsEnter /
  fpsExit (FPSCamera) and CityPlayerCarHost::hideMesh / showMesh (startDriving / stopDriving) call it. The setVisible
  half stays the drawing's (citySurfaceVisible, poseCityActors, vehicleCharacterFrame).
- RetailPlayer::meshHiddenFlag = 0x800 names the bit; RetailPlayer::setNextAnimation tests it.
- Character::setAnimation's refusal: the shared guard (guardRetailAnimationSelection, behind selectRetailAnimation,
  selectRetailActorAnimation, meleeSetAnimation and RetailCharacter::setAnimation: every Character, NPCs included)
  already tested movementFlags & 0x800, and CityPlayerCarHost::characterSetAnimation tested flags240 & 0x800; both now
  see the stored bit. characterSetAnimation returns false when refused, and CityPlayerCarHost::setAnimation / setAnim /
  stop then leave CityPlayback's copy of the clock alone too (moveTo's run end, the jump-out clips): one refused
  Character::setAnimation changes neither copy of the one clock. Character::Stop's mode store (`asr 8, lsl 8, | 1`)
  precedes its setAnimation and still runs.
- CityPlayback::playerTestMeshHidden (the 0x304f92 test) reads the stored bit: the clock's copy (playerMeshHidden), or
  the native PlayerTest's (playerTestSeatFlag, now bound to flags240 & 0x800 instead of the OG-636 0x400 stand-in; the
  occupancy without the player car clips, as before).
- updatePlayerAnimation / updateLocoFight / updatePlayerFight (updateAnim's updatePlayerReaction) test playerMeshHidden,
  which now holds the driving half too: they skip the seated frames between case 5 and the exit press.
- Toggle OPENGANGSTAR_OG639_LEGACY_NO_MESH_BIT=1 (cityOg639LegacyNoMeshBit: the variable, cityOg636LegacyHiddenMeshFeed()
  and so every toggle implying it, or OPENGANGSTAR_OG532_NO_ARREST=1, whose Respawn leaves the clock's copy alone so a
  seated 0x800 would outlive a death in the car): CityPlayerCarHost stores nothing, playerTestHideMesh leaves the
  native copy alone, and the binding reads 0x400. That is the pre-OG-639 behaviour.

The port's setAnimation call sites, and which can run while the bit is set (the original refuses each of those):
- Native PlayerTest copy (CityPlayerCarHost::setAnimation / setAnim / stop, via RetailPlayer):
  - updateCarInteraction case 5's setAnimation(-1) (retail_player.cpp, 0x3042a4): always, right after enterCar's
    hideMesh. Refused now: currentAnimation stays 25 / 24 while seated.
  - cityPlayerGoToIdleFrom (Character::goToIdle, ScriptManager::setState State1) and ScriptManager's setNextAnimation(-1)
    (0x33f426): whenever a script reaches them while the player is seated or sniping. Refused now on both copies.
  - Cases 1, 3, 12 (on foot, before the entry), switchAnim (only at a door clip's end, never seated; its only original
    caller is updateAnim), cases 6, 9, 14 (after stopDriving's showMesh), Vehicle::disable 0x311114 and teleportTo
    (stopDriving first), resetPlayerTest (teleportTo's, after that), initDriving / moveTo's setAnim (on foot, behind
    the enter press's !inVehicle), PlayerTest::Stop (onTargetCancelled, on foot) and cityRespawnPlayer's 165 (after
    flags240 = 0): never with the bit set.
- Character clock copy (meleeSetAnimation, combatSetAnimation's player 165, playerMoveToRunAnimation,
  cityPlayerRunReplacesClip, playerJumpOutAnimation):
  - updatePlayerReaction's switchAnim / get-up (164) and the off-clock root cache: they are updateAnim's, which no longer
    runs while the bit is set.
  - The reactions of the player Character (punched, shot, hit by a car, the death clips) and playerGoToIdle: refused by
    the shared guard while seated or sniping, as in the original.
  - The jump-out clips 7 / 8 and moveTo's run: after stopDriving's showMesh / on foot.
- NPCs: never set the bit (no hideMesh caller is an NPC; NPC::init is Character::init, 0x2fdab2), so the shared guard's
  test never refuses them.

What moved: nothing. The 34 smoke logs (frame timing lines ignored) and the 20 matrix cases (run239's list, 18+gun and
18+snipe included) are byte-identical to the references, and so are they under the toggle; the legacy-480 matrix
equals b229L. Why nothing reads the difference:
- Case 5's refused -1 leaves the seated clip (25 / 24) as the native PlayerTest's currentAnimation instead of -1. Its
  readers are isCurrentAnimation (cases 8 / 10 / 15, after stopDriving), switchAnim (only at a door clip's end, none
  while seated) and moveTo's run test (on foot). The exit clip, the jump-out's 7 and Respawn's / teleportTo's /
  Vehicle::disable's 165 differ from 25 / 24, so each is accepted as before.
- The skipped seated updateAnim: CityPlayback's clock is -1 while seated (the run ended at the door, the door clips are
  CityVehiclePose's), so it only refreshed the off-clock root cache. The first on-foot updateAnim after the exit press
  (stopDriving clears the bit before the exit clip) refreshes it before any clip on that clock starts from it.
- The other refusals left no trace either. The OG-639 review instrumented every refusal (scratch build, not kept) over
  the smokes and the matrix. Seated, the only ones are on the native copy: case 5's -1, ScriptManager::setState State1's
  goToIdle (setAnimation(165) with +372 = 0 after case 5, the pier and payphone cinematics: cont, ped, retry, arrest*,
  death18 and every matrix case with a seated cinematic) and State0's setNextAnimation(-1). On CityPlayback's clock
  goToIdle never calls setAnimation (its -1 reads as the idle 165), and setNextAnimation is refused there as before.
  The exit clip (case 6) overwrites the native +124 and +0xf4 before anything logged reads them. No player reaction,
  death clip, Stop or setAnim is refused while seated. Sniping, the only refusal is the clock's request for 71 at the
  exit sight button (ped, 18+snipe), as before OG-639.

Tests: tests/retail_player.cpp testDoorEntryMeshBit (the door feed's entry and exit on RetailPlayer with RecordingHost,
whose hideMesh / showMesh / setAnimation now model the bit as the production hosts do: case 5's -1 after hideMesh is
refused, setNextAnimation refused while seated, showMesh before case 6's exit clip) and testCityPlayerTestHideMesh
(CityPlayback::playerTestHideMesh on both copies; playerTestMeshHidden reads 0x800, not 0x400; the clock refuses clip 7
and updateAnim does not run while it is set); tests/retail_character.cpp setAnimationRefusedWhileMeshHidden (the shared
RetailCharacter::setAnimation body refuses -1, a new clip, the current one and a protected one, changing nothing;
Character::init zeroes +0xec). Mutation: playerTestHideMesh without the playerTestMeshStore call fails
testCityPlayerTestHideMesh.

# OG-637: +336 stored ahead of the lock block (the door feed's side)

COMBAT.md "OG-637" has the ARM and the lock block's turn. The door feed's side:
- PlayerTest::Update stores +336 at 0x3051c2 (0x30519c..0x3051c2: getRealTime() - +332, __aeabi_ui2f, / 1000.0f). That
  is after the reload 0x30510a and the 0x8000 turn, and before the stick moves and the lock block 0x3051f0, whose
  orientTowards 0x3056d0 reads it. OG-602 above gives the store as "0x304fa8", and retail_player.h did too (now
  0x3051c2). The store is 0x3051c2.
- With the feed split (OG-633), the pass now stores +336 between the reload and the lock block
  (storeCityPlayerUnknown336BeforeLock, vulkan.cpp). The feed's move-to part (feedCityPlayerDoorAnimation with
  destinationChecked) stores none. It runs updateMoveTo and the dispatch on the value stored before the lock block.
  storeCityPlayerUnknown336 is the one body of the store.
- The store runs on every pass the move-to part runs (blocked passes too, as that part stored there) and on every pass
  the lock block runs. Both are on the on-foot path only (playerTestMeshHidden, the test the move-to part asks), so the
  set of passes that store, and the value stored, are as before. Only its place moved.
- Guards (std::logic_error):
  - a second store before the move-to part;
  - a move-to part with no store before it, or with one under the legacy order;
  - the whole feed after a store;
  - the on-foot test changing between the store and the move-to part;
  - the lock block with no store before it in the pass.
- The whole feed, and the split under OPENGANGSTAR_OG637_LEGACY_NO_LOCK_ORIENT=1 (and the toggles implying it), store it
  in the feed as before.
- The move-to block and the dispatch read the same +336 as before, so the move alone moves no line. What moved comes
  from the lock block's turn (COMBAT.md "OG-637").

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
The destructor looked the words up, so quitting while the Player sat in a car, or walked to one, ended the process. The
control handler (CControlManager::lock's releaseKeyboardKeys) and the EvPlayer(10) listeners look the car up as well.
- RetailVehicle::beginDestruction is D2's start, up to and including the Player's block. The world session calls it from
  GameObjectManager's setDestroying, right before the last owner lets go. Nothing runs between it and the destructor, so
  the original's order is kept.
- It compares through RetailVehicleHost::playerVehicleIs and playerMoveTargetIs. The K09 rows compare identities
  (RetailPlayerObject::getVehicleIs, with getVehicle's cinematic NULL, and moveTargetIs). A word
  left dangling by a car that died hidden in a cinematic, as the original leaves it, is only unequal to the next car.
  RetailPlayerObjectWords::object and require still throw for every dead object.
- The destructor runs it for a Vehicle nobody began. If the Player names that Vehicle, the process ends with the reason.
- A host that holds plain pointers (CityRender, fixtures) keeps the default rows, which compare them as before.

Tests: tests/world_host_player_vehicle.cpp `og661` (the seat; +368; both; the seat in one car and +368 on another; an
unrelated car; the cinematic's dangling words; the words inside the destructor) over the production Player, words, K06
and K09 rows. tests/world_session.cpp retailSeatedTeardown (a car destroyed while the world runs, unload, tearDown).

# OG-689: a police officer getting out of his car as an explosion victim

OG-537's police car crew has Character +236 bit 0x10000 from getOutOfVehicle 0x2f4ead (0x2f4ede) until exitVehicle 0x2f6001.
A car that exploded within reach of him in that time ended the game: `retailCityExplosionPreflight` stopped at the bit.

## Original (`build/reviews/OG-689/arm`)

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

## Port

- `retail_mission_car_explosion.h/.cpp`: `RetailCityExplosionVictim::inVehicle` (the +4 word, the two setVisible rows, Lock's
  test and clear). The Host runs the branch of the shared `retailApplyExplosionDamage` over them. The preflight has no stop
  for the bit; it only refuses (std::logic_error, nothing applied) a victim with the bit whose rows the caller left unbound.
- `city_view.cpp`: `appendExplosionWorldVictims` binds the rows (`CityMeleeState::flags4`, `CityPedestrianNpc::hidden`,
  `shadowHidden`, `locoLockTarget` / `lockTargetDied`); `updatePedestrian` runs Character::Update's tail (`crewExitsReplaced`).
- `vulkan.cpp`: a hidden pedestrian's blood puddle is not placed (its node hangs from the hidden scene node).

## Evidence (`build/reviews/OG-689/logs`)

`--pedestrian-hit-smoke-test` with OPENGANGSTAR_OG689_CREW_BLAST=survive / =dead: a civilian car explodes 650 / 400 cm from the
officer during his exit clip. Before the change both runs ended with the preflight's error.

# OG-546: the doors of SpawnPoint cars

Traffic, parked and police cars were drawn with their doors shut while people got in and out.

## Original (`build/reviews/OG-546/arm`)

- Vehicle::Load 0x31017e..0x3101d4 constructs the animators of the Car record's two door libraries (+768 / +772), stores them at
  +760 / +764 and adds them to the scene root. A NULL one is dereferenced by its drop.
- openDoor 0x313a7d ("car_open_door") and openDoorFromInside 0x3139f9 ("car_exit_car"): the closed word (+1002 / +1003) = 0,
  toggleInterior(true), enableSkinning(true), enableBackfaceCulling(false), setDoorAnim 0x30a52d (clip, scale = the record's
  doorAnimationScale, callback) and sound 122.
- closeDoor 0x30a58d: the transition word and "car_close_door". doorTransitionCallback 0x313955 at the end of a close or exit
  clip: the closed word = 1 and onDoorClosed 0x3138d5: with both doors closed the interior and the skinning go off and the
  culling on; sound 113. An open clip is held at its end.
- Vehicle::Update closes an open door above 10 km/h; OnDespawn 0x310e75 (repair 0x30b9a5) closes both without a sound.

## Port

- One body: `RetailVehicle`'s. `CityVehiclePhysics` builds the two animators when the car loads (`loadDoorAnimators`); the world's
  frame advances them. `movedDoor` answers the clip and its time, `effects()` the interior, skinning and culling words. This
  replaces OG-595's door stand-in (`NpcDoor`). The database is the one of `cityBindExplosionAnimators`; without it a car has no
  animators, and opening a door throws.
- The player at a SpawnPoint car (`CityVehiclePose::ownsDoors`): `beginDoorAction`, `beginJumpOutDoor` and `closePlayerCarDoor`
  (PlayerTest::switchAnim's closeDoor) call the Vehicle; his own clips stay on `doorAction`. A door that already stands open is
  not opened again, and neither is one that is still closing: updateCarInteraction case 1 (0x3041d0) reads only the closed word. NPCs, the police crew and the officer who pulls the player out use the
  same calls (`CityPullerTransition`, `CityCrewTransition`).
- A level car keeps `doorAction` / `jumpOutDoor` for the player's own use of its doors; a door an NPC opens is its Vehicle's.
  When the player enters through a door that an NPC left open, the Vehicle goes on moving, drawing and sounding it
  (`DoorAction::vehicleDoor`), and switchAnim's closeDoor closes it.
- Drawing: `appendCitySpawnMesh` marks the interior-node and car_body-node surfaces. A shut car draws the authored, unskinned
  mesh, without its interior, its body culled. While the skinning word is on, `citySpawnCarScene` / `poseCitySpawnMesh` re-skin the
  body over the nodes the door animators move. The explosion turns the same word on, so its doors fly off.
- The Limo's body skin has 96 vertices without influences. They are nonfinite once skinned (SKINNING.md), so their triangles are
  not drawn while a door is open; the shut car draws them.

## Limits

- No draw slot is added: a car has its 7 surfaces in every state, 6 while it is shut (the interior is not queued).
- A SpawnPoint car's drawn mesh has no damage morph and its wheels do not turn, as before.
- Despawn: a pooled car gets a new Vehicle, with both doors closed.

# OG-703: the seated player

- PlayerTest::startDriving 0x303ab9 calls hideMesh 0x300d85 at 0x303b26 without a test, so the player is drawn in no car he drives.
  CityRender drew him in a level car (OG-504's exception). `citySurfaceVisible` now shows him only when an NPC opens the door
  (Character::openVehicleDoor 0x2f5046).
- He sat turned by 90 degrees in the close-door and seated clips, with his legs through the door. switchAnim 0x303bb9 turns nobody
  between the entry clip and the close-door clip, and the retail Bip01 rotations join there (0.9 cm at the left door).
  `vehicleCharacterTransform` keeps the entry's yaw; `CityVehiclePose::seatedYaw` keeps it while he drives
  (UpdateSceneNode 0x302685: updatePosition(GetRotation())). It is therefore fixed in the world: when an NPC opens the door of a car
  that has turned since the entry, the player is shown out of line with the seat until stopDriving 0x304701 turns him to the car.

# OG-691: a driven car's front wheels left the car (CityRender)

The loose pair of wheels in script 36 belongs to the car the player drives, aPickup_00 (`car_ford150.bdae`). Its body was
never missing. Its front wheels turned about a point far from their axle and circled it as the car drove.

Original: `Vehicle::Load` 0x30ffb5 binds the four wheel nodes +676..+688 by UID (`wheel_front_left-node`,
`wheel_front_right-node`, `wheel_back_left-node`, `wheel_back_right-node`; `RetailVehicle::bindSceneNodes`) and turns those
nodes. The mesh hangs below one of them.

Cause: `appendScene` (city_view.cpp) took the pivot from the mesh's own node, unless that node was named like its parent
plus "1". Three kinds of model name it otherwise:
- `car_ford150.bdae` and `car_ford150_green.bdae`: `wheel_front_*-node1_PIVOT`.
- `car_cooper.bdae` and `car_cooper_green.bdae`: `wheel_*-node_PIVOT`.
- `car_plymouth_flames.bdae`: the right rear wheel is `wheel_back_left-node2`, a second mesh under the left wheel's node.

Port: the pivot is the origin of the wheel node at the mesh. Side and steering come from that node, so the flames
Plymouth's right rear wheel has its own ground contact and no longer counts as a second left one in the chassis tilt. A
wheel mesh farther than its radius from all four nodes is an error when the car is loaded. SpawnPoint cars are drawn
rigid and were not affected.

Deviation: the original turns and lifts both rear wheels of `car_plymouth_flames.bdae` with the left node. The roll is the
same, but here the right wheel follows its own ground height.

Test: `city_collision_assets` (`retailVehicleWheels`) turns and steers the wheels of all 21 vehicle models and of every
mission car. No wheel's centre may move by 1 cm (the largest is 0.013 cm).

# OG-707: the car button between the exit clip and finishedStopDriving

CityRender gave the controls back at the end of the exit clip. PlayerTest still had +372 7 (movingOut) and its driving handler for
that frame, so a press ran stopDriving without a seated car (the OG-604 error). The original unlocks in finishedStopDriving 0x301e9a,
after CControlManager::exitCar. `endDoorAction(keepLock)` leaves the lock to it (`CityPlayerCarHost::unlockControls`).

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

CityRender needs none of this. It clears the word of every car when the driver's slot is released (`despawnCitySpawnSlot`, OG-686),
and a despawned car's Vehicle is not used again.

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

The review added rows of its own (`tests/retail_vehicle_og756_review_original.inc`, written by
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
A traffic car in its first life therefore fades from whatever its memory held. The port cannot copy that, and until OG-536 it
started at 0: the wreck faded at once.

The port starts at -5000. It is the only value the game ever stores there, and the constructor of the iPad version stores it too.
Every wreck without a name now lies for 5 seconds and fades in 3. `--car-damage-smoke-test` shoots a car in its first life and
checks both times.
