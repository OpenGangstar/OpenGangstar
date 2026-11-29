# Native Vehicle physics core (OG-108)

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
`RetailVehicleMotion` carries `Vehicle::step`'s velocity history (+116/+104).
Deriving drive force, speed and direction from throttle/brake amounts and the
gear profile is `Vehicle::Update`'s job and belongs to OG-109.

The world pass uses the existing `RetailWorldUpdate`: `updatePhysics` maps to
`updatePhysic(1/60)`, the shared native Box2D 2.0.1 `Step(1/60, 10)` runs, and
`synchronizePhysics` maps to `stepPhysic`.

## Ownership and boundaries

* Bodies: the main body, the front (steering) wheel body and the rear (drive)
  wheel body are created in the shared world with the original revolute and
  prismatic joints. The original `Box2DUserInfo` is the existing
  `RetailPhysicsBodyData` (owner state, live GetPosition / skin node reads), so
  the shared `RetailContactFilter` reads it. The native destructor destroys the
  three bodies before their user data (native ownership; the full `~Vehicle`
  order is OG-109).
* `RetailVehiclePhysicAttributes` (a `RetailLevelObjectPhysics`) is the
  original five-slot `PhysicAttributes`: material type, heightmap presence,
  slot normal, `GetHeight`, `GetHeightFrom`, `IsPositionOnJump`, jump flags,
  `SetIsOnGround` and the pool index (collision group). CreateBody adopts it
  from `RetailVehicleHost::createPhysicAttributes(5, body)`.
* `RetailVehicleHost` is the required boundary for everything the physics core
  calls but does not own: the Player identity and its vehicle, player drift/
  jump/distance statistics, `recordOnJump`, `_adjustEnginePitch` (CarSounds),
  the light/trail/siren tail, the non-pooled Load scene block (door
  animators, textures, shadow node, skinning/culling/interior) and the Load
  tail (explosion and sound initialisation). There are no silent defaults.
* The scene is the LevelObject scene root (the original sceneNode). Load's
  non-pooled block looks up the skin (`car_body-mesh-morpher-skin`) and wheel
  nodes by UID; pooled vehicles get them from the pool setup through
  `bindSceneNodes`.

Prepared for OG-109: `Update`, `step`, `collision`, `explode` and damage can be
added on this class. Their inputs and outputs (controls, motion history,
health, skid, suspension, contact flags, wheel bodies and joints) are named
members with accessors.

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
* The control script feeds controller fields directly; Update's derivation of
  them is OG-109. Velocity history from `step` stays zero in these runs.
* Contact-driven behaviour (collision, explode, damage) and Vehicle::Update /
  step are OG-109. No production caller constructs vehicles yet.
* Retail Box2D bodies whose residual parity rows are unresolved in
  BOX2D_PARITY.md (Island::Solve, polygon constructor, ComputeOBB) were
  exercised here only through the vehicle shapes and joints of these runs.
