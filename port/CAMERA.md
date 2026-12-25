# Original camera system (OG-126)

`retail_camera.h/.cpp` ports the original `CameraManager` and its cameras as a
renderer-independent component. `tests/retail_camera.cpp` replays fixtures from
an execution of the original code and compares the results bit for bit.
Since OG-148 the production camera is this component: one `RetailCameraManager`
per loaded world drives rendering, visibility and the player movement basis
(see "Production integration (OG-148)"). This file sets out the contract, how
production meets it, and what remains unbound.

## Original structure

`CameraManager::getInstance` 0x332539 builds the singleton with
`CameraManager(50.f, 8000.f, 0x3f5f66f3, NULL)`. The constructor sets up:

- one Irrlicht camera node at (0,0,0), with target (0,0,100) and
  up vector (0,0,1). `addCameraSceneNode(NULL, ...)` (CSceneManager 0x218a45)
  replaces the NULL parent by the scene manager's root (0x218aa8), so the
  camera is a root child (OG-358);
- one instance of each of FollowCamera, LockCamera, VehicleCamera and
  FPSCamera, each `init`'d with NULL;
- the SceneCamera pointer, which `setSceneCamera` sets;
- two `AnimatableType<vector3d<float>>` transitions, one for the position and
  one for the target.

`GS3DStuff::load` step 5 then sets the far value to 9000 (VISIBILITY.md).

| Original | Address | Port |
| --- | --- | --- |
| CameraManager::enterMode | 0x3322bd | `RetailCameraManager::enterMode` |
| CameraManager::update | 0x332771 | `update` |
| CameraManager::updateTransition | 0x33257d | `updateTransition` |
| CameraManager::goToSide / goBehind | 0x332145 / 0x332201 | `goToSide` / `goBehind` |
| CameraManager::updateUpVector | 0x332081 | `updateUpVector` |
| CameraManager::setFOV / getFOV | 0x331d8d / 0x331db1 | `setFov` / `fov` |
| CameraManager::processTouch | 0x332bf1 | `processTouch` |
| CameraManager::processTouchRelease | 0x333095 | `processTouchRelease` (returns the decision; see below) |
| CameraManager::getClickedTarget | 0x332cf5 | `retailCameraClickedTarget` |
| CameraManager::tappedTarget | 0x332f95 | `cityCameraTap` + `CityPlayback::tappedTarget` (city_view, OG-449) |
| CSceneCollisionManager::getRayFromScreenCoordinates | 0x282681 | `retailVisibilityRayFromScreen` (retail_visibility, OG-449) |
| aabbox3d::intersectsWithLine(line3d) and its (middle, vector, half) form | 0x27e441, 0x27e141 | `retailCameraBoxIntersectsLine` |
| AnimatableType<vector3d<float>>::Update | 0x331df5 | `RetailCameraTransition::update` (all four modes) |
| FollowCamera init / goBehind / updateAngles / update / updatePosition / getFacing | 0x333789 / 0x3339bd / 0x33321d / 0x333ab1 / 0x333451 / 0x3336ad | `RetailFollowCamera` |
| LockCamera init / update | 0x334a81 / 0x334c25 | `RetailLockCamera` |
| VehicleCamera init / goToSide / updateAngles / enter / update / updatePosition / getFacing | 0x33530d / 0x3351dd / 0x3350fd / 0x3351a1 / 0x335849 / 0x33560d / 0x335769 | `RetailVehicleCamera` |
| FPSCamera init / enter / exit / incVerticalAngle / zoom(int) / zoom(list) / scroll / updateTouchInputs / update | 0x333fed / 0x333f71 / 0x3340c1 / 0x333db9 / 0x333f59 / 0x3342ad / 0x333e41 / 0x334389 / 0x3344f5 | `RetailFpsCamera` |
| FreeLookCamera updateHorizontalAngle / updateVerticalAngle / setPosition / updatePosition | 0x334645 / 0x334695 / 0x334761 / 0x3347f9 | `RetailFreeLookCamera` (init/update/debug are empty) |
| SceneCamera::Load (init/update are empty) | 0x334fe9 | `RetailSceneCamera::load` |

`RetailCameraHost` receives every external call at its original call point:

- LevelObject virtuals: `GetPosition` vt+0x30, `GetRight` vt+0x38 and
  `GetFront` vt+0x3c, plus the scene node's absolute Z axis;
- Character fields and virtuals: +0x9c height, `get/setCameraOffset`
  vt+0xcc/+0xc8, `PlayerTest::_GetTarget`, and the FollowCamera's own
  `PhysicAttributes::GetHeight`;
- Vehicle: `getVelDirec`, `GetSpeed` vt+0x58, the +0x44/+0x50 axes, the
  +0x3a4..+0x3b4 camera ints and `onCameraEnter`;
- the FPS side effects: sniping HUD, `_SetTarget`, hide/show mesh, scene-node
  visibility and the control lock;
- the FPS touch list, `MenuManager::consumedCursors`, the player rotation, the
  sound listener, `lrand48` and `Explosion::s_cameraShakeTimer`.

Leaf maths reuse the verified ports:

- `retailSceneNormalizeVector` (0x20a2d1);
- `retailSceneAngleAxisQuaternion` (0x27b345);
- `retailSceneNormalizeQuaternion` (0x1c8d11);
- `retailVehicleRotate` (0x251d99);
- `retailVehicleMultiply` (0x24eb35);
- `retailSceneEulerQuaternion` (0x2185c9).

`rotateXYBy` 0x254f81 is ported locally. `__aeabi_f2iz` saturates the way
libgcc does.

### Behaviour worth knowing

- **Transitions.** While a transition runs, `update` does not call the current
  camera's `update`. The node interpolates linearly from the old camera's
  position and look-at to the new camera's `init` pose. Both poses are frozen.
  A transition of 0 still takes one frame, which writes the end pose. When the
  transition finishes, the next frame calls `enter`. For a vehicle, `enter`
  calls `Vehicle::onCameraEnter` once. For FPS, it runs the sniping sequence
  and resets the vertical angle to 0. During a transition the node gets no
  shake and the sound listener is not updated.
- **Follow camera on foot.** The eye does not rotate with the player. Each
  frame, the camera checks `int((eye - owner)²)`:
  - Anything other than 202500 (450²) moves the eye to
    `owner + cameraOffset * 450`.
  - Exactly 202500 leaves the eye where it is and sets the resynchronize flag.
    On the next move, the camera first rewrites the Character's
    `cameraOffset` from the facing (`(0,0,1) × (owner - eye)`, normalized).

  The eye keeps its height above the ground: Z = previous eye Z − previous
  ground + ground, where ground = `owner.Z - height(+0x9c)`. `init` starts it
  at `owner.Z + 150`. The look-at is (owner X, owner Y, ground + 180). `init`
  places the eye 450 behind `GetFront()` (flags 0), or 450 in front of it
  (flags 1), and rewrites `cameraOffset`.
- **Drag.** `processTouch` stores the last displacement of the frame as rates:
  - yaw = `((dx/480)·100)·600/1000`, with dx doubled on foot;
  - pitch = `((dy/320)·100)·-600/1000`.

  `update` applies them once, as radians times elapsed seconds, through
  `fromAngleAxis`:
  - yaw: around (0,0,1);
  - pitch: around the horizontal side axis, only while the angle from +Z stays
    inside [45°, 80°] or the step moves back towards that range.

  Both rotations pivot on the target position, at the current distance. The
  rates reset once they are used. A release that ends a long press or a move
  (more than 499 ms, or more than 9 summed pixels on either axis) sets
  `released`. That frame runs with elapsed 0, so the camera does not rotate and
  the shake timer does not advance. The frame only rewrites `cameraOffset`.
  The summed pixels reset only on the next touch that carries an id.
- **Vehicle camera.** `distance` starts at `sideDistance` (+0x3a8). It changes
  only while the camera is close to the vehicle's +0x50 axis (|dot| > 0.9):
  - behind: + side · (Δspeed/1000) · elapsed;
  - in front: + min · (Δspeed/−1000) · elapsed.

  It is clamped to [min (+0x3a4), side]. When |dot| > 0.5 and the direction
  matches (`getVelDirec` 3 behind, 1 in front), the camera orbits by
  `speed·1.5·elapsed` degrees (`rotateXYBy`). The sign comes from the dot with
  the +0x44 axis. The eye height above the vehicle stays what `init` or
  `goToSide` set, and the look-at is `pos + front·lookAhead`, with Z =
  `pos.Z + lookHeight`. Dragging only yaws this camera; its pitch rate is
  ignored.
- **FPS camera.**
  - The eye is `pos + zAxis·75`.
  - The look-at is `pos + 300·(rotate(front, verticalAngle around GetRight))`.
  - One finger scrolls:
    - yaw: `GetRotation() * set(0, 0, (fov/320)·dx·−0.017453292)` (fov is
      `getFOV`);
    - vertical angle: `−(fov/480)·dy`, limited to (−55, 30).
  - Two fingers pinch: the zoom FOV moves by 0.1 per pixel of distance change,
    clamped to [6, 50] degrees, and goes through `setFOV(int)`.
  - `exit` restores `setFOV(50)` (word 0x3f5f66f3).

  `getFOV` truncates. At the initial FOV it returns **49**, not 50.
- **Lock camera.** The eye is `owner − 300·dir(owner→target) + 80·right`, at
  `owner.Z + 150`. The look-at is the target at `target.Z + 120`. If the player
  has no target, the camera leaves its pose unchanged.
- **Scene camera.** CamSet calls `setSceneCamera` and then
  `enterMode(3, NULL, ms/1000)`. The scene camera's position is the
  LevelObject position, and its look-at is the record's int words as floats.
  The record's FOV, near and far values are never applied. In mode 3, `update`
  returns after the listener: the node holds the end of the transition and
  gets no shake.
- **Shake.** `t += elapsed·−1000`, clamped at 0. The amount is
  `(100·t/1000)·((lrand48 % 100)/100)` per axis, with three `lrand48` calls in
  X, Y, Z order. The same offset is added to the eye and the target.
  `Explosion::drawExplosion` sets the timer to 1000.

## Evidence

`port/build/reviews/OG-126/og126_oracle.py` runs the original ARM code under
unicorn, using the OG-118 harness:

- `CameraManager` and the sub-cameras, through their real vtables
  (`_ZTV12FollowCamera`, `_ZTV10LockCamera`, `_ZTV13VehicleCamera`,
  `_ZTV9FPSCamera`, `_ZTV11SceneCamera`, `_ZTV14FreeLookCamera`);
- `quaternion::set` and `operator*`, `fromAngleAxis`, `normalize` and
  `rotateXYBy`;
- the AnimatableType, aabbox and `getClickedTarget` code.

Only true externals are endpoints:

- soft-float, libm and `lrand48` from the PLT. `sinf`, `cosf`, `acosf`, `sin`
  and `cos` come from ucrtbase, like the native build;
- scripted LevelObject/Character/Vehicle state;
- Application, TouchScreen, Timer, MenuManager, ScriptManager, PlayerTest, HUD,
  control and sound stubs.

The scenarios record 694 `update` frames in 738 snapshots of 122 words each:

1. **On foot (170 frames).**
   - Standing, walking, running and turning, at five frame times of 16 to
     66.6 ms.
   - A stair height bump and a +0x9c jump height.
   - `goBehind`, followed by a 0.3 s transition.
   - A 10-event drag and its release.
   - A tap and then a double tap.
   - An explosion shake.
2. **Lock-on (106 frames).**
   - The lock target moves while the player turns.
   - The target is lost, then re-acquired.
   - The camera returns to follow with a 0.5 s transition and flags 1.
   - 30 standing frames are followed by a move, which covers the 450 ²
     resynchronization.
   - A tap with id −1 at the end.
3. **Car (220 frames).**
   - Acceleration to 1450 and braking.
   - Reverse with `getVelDirec` 3, then forward again with `getVelDirec` 1.
   - Turns in both directions, with the body axes lagging the heading.
   - `goToSide` left and right.
   - A drag in the car.
   - Two `updateUpVector` angles and a shake.
4. **FPS (98 frames).**
   - One-finger scroll in both directions, which rotates the player.
   - Two-finger pinch out and in, through the 6° and 50° clamps.
   - Frames with the menu consuming the cursors.
   - The exit back to follow.
5. **Scene (100 frames).**
   - A scene camera with a 1.5 s transition while touch input is disabled.
   - `setFOV(35)`.
   - The CamDefault return with 0.75 s.

Each snapshot holds:

- the node's eye, target, up and FOV;
- the manager fields and both transitions, word for word;
- every camera's fields;
- the Character camera offset;
- the player rotation that FPS scroll writes;
- the shake timer;
- the listener's position, look-at and up;
- the `fpsEnter`, `fpsExit` and `vehicleEnter` counts and the remaining
  `lrand48` count.

Five release decisions are compared as well.

The leaf vectors cover:

- 48 `AnimatableType::Update` calls, in modes 0 to 3;
- 40 FreeLookCamera angle and position steps;
- 300 `intersectsWithLine` rays, including a zero-length one;
- 60 `getClickedTarget` lists of 1 to 6 candidates. These mix types 1, 2, 3
  and 5, visibility, enabled, clickable, dead and mesh flags, the primary mode
  and player flag doubling.

Branches the oracle confirmed it hit:

- follow far, near, exactly 450 and resync;
- pitch step, drag orbit and drag offset;
- vehicle distance change, both clamps, and the reverse and forward orbits;
- shake;
- transition step and done;
- FPS scroll, `zoom(int)` and `setFOV`;
- lock placement.

`retail_camera_test` matches **90,036 camera words and 800 leaf words**,
90,836 in total, in both Release and Debug. A one-character change to the
shake arithmetic makes the test fail at update #163.

## Integration contract

These are the rules for replacing the production camera in `city_view` and
`vulkan.cpp`.

1. **Construction.** Create one `RetailCameraManager` per loaded world. Set
   `node.farValue = 9000` where GS3DStuff::load step 5 does. World load calls
   `enterMode(0, player, 0, 0)` (`RetailWorldLoadHost::cameraEnterPlayerMode`)
   and `setTouchScreenInputs`. Call `enterMode` before the first `update`:
   the original constructor leaves the transition progress uninitialized.
2. **Frame order.** This is GS3DStuff::update:
   - vehicle `Update`;
   - the 60 Hz physics steps and `stepPhysic`;
   - player `UpdateSceneNode`;
   - vehicle `step`;
   - vehicle and pickable proximity;
   - `ScriptManager::update`;
   - **`CameraManager::update(elapsed ms)`**;
   - WantedLevelManager, trails;
   - `updateVisibility`.

   The host must answer `RetailCameraHost` queries with the poses after the
   physics and scene-node updates of that frame.
3. **Rendering and visibility.** Read the camera only from `node`:
   - `RetailVisibilityCamera{node.position, node.target, node.up, node.fov,
     aspect, node.nearValue, node.farValue}`.

   The node has no parent, so its absolute position is `node.position`.
   `retailVisibilityFrustum` then gives the projection, the view and the
   OnRegisterSceneNode up adjustment. The sound listener is
   `setListener(position, lookAt, (0,0,1))` from the current camera, not from
   the shaken node. `retail_visibility.h` needs no change.
4. **Host identities.** The cameras keep `RetailCameraObject` handles, as the
   original keeps pointers. The host must keep these working:
   - the follow camera's owner, which stays across `enterMode(2)`;
   - the lock camera's player;
   - the vehicle.

   `cameraOffset`/`setCameraOffset` must be the Character field that movement
   code reads (see deviations 1 and 2). `followPhysicsHeight` must run the
   FollowCamera's own `PhysicAttributes`: `SetPhysicInfo` with the owner's
   physic info, then `GetHeight(pos, 0, false)`.
5. **Callers.** Route the original callers to the port:
   - **`enterMode`**:
     - mode 0: `PlayerTest` (0 s with flags 1 after leaving a car),
       `Vehicle` (0.3 s), `SniperControlHandler` (0.3 s) and Script
       CamDefault (`ms/1000`);
     - mode 1: `PlayerTest` lock-on (0.3 s);
     - mode 2: `CControlManager::enterCar` and CamDefault (0.1 s),
       `GSFailure` (0 s), and `CameraManager::processTouchRelease`'s
       stationary double tap (0.3 s);
     - mode 3: Script CamSet;
     - mode 4: `SniperControlHandler` (0.3 s).
   - **`goToSide`**: `PlayerTest` state 6, when getting out of a car.
   - **`goBehind`**: `PlayerTest` (+368).
   - **`updateUpVector`**: `CDrivingControlHandler` tilt (`-tilt`, and 0 on
     reset) and ScriptManager (0).
   - **`processTouch` / `processTouchRelease`**: the default touch receiver
     (`CHudManager::defaultReceiver`).
   - **Script VM.** It already exposes `setSceneCamera`, `cameraEnterMode` and
     `setTouchScreenInputs` (SCRIPT_VM.md). Bind them directly. `SceneCamera`
     comes from `RetailSceneCamera::load` with the placed object's position
     and the record's int words +0x58/+0x5c/+0x60.
6. **Release actions.** `processTouchRelease` returns the decision; the host
   then performs the original's action:
   - `doubleTap`: in mode 2, `Lock::setTarget(0)`, then
     `enterMode(2, vehicle, 0.3, 0)` when `getVelDirec() == 0`. Otherwise
     `PlayerTest::_SetTarget(0, true)`.
   - `tap`: `tappedTarget(touchPoint, current position)` builds the ray with
     `getRayFromScreenCoordinates`. It tries `retailCameraClickedTarget` with
     primary set, then without, and ignores dead hits. Then:
     - in mode 2, `Lock::setTarget(hit)`;
     - otherwise, only when the camera target is the player: a hit equal to
       the current target clears it, another hit becomes the target, and a
       miss clears an existing target.

   The enterMode-inside-release order has no observable effect: enterMode only
   clears flags and the touch time, which the release clears too.
7. **NULL dereferences.** The original crashes in these cases; the port throws
   `std::logic_error`:
   - mode 3 without a scene camera;
   - `goBehind` without an owner.

   The port also requires `enterMode(4)` with a player, as the original does.

## Production integration (OG-148)

`city_view` owns the production host and `vulkan.cpp` owns the frame and the
callers.

- **Ownership.** `CityRender::camera` is one `CityCameraWorld` per loaded
  world: the `RetailCameraManager`, the camera's `RetailRandom48`, the lock
  target identities and the listener arguments. `CityPlayback` holds the two
  original fields the cameras share with gameplay:
  - `playerCameraOffset`, the Character camera offset. It starts at (0,1,0),
    as `PlayerTest::ResetPlayerTest` sets it;
  - `cameraShakeTimer`, `Explosion::s_cameraShakeTimer`.
- **Load.** `loadCityCamera` runs when the world exists, before the load
  frame is presented:
  - `setFarValue(9000)`;
  - `enterMode(0, player, 0, 0)`;
  - `setTouchScreenInputs(!inCinematic)`.

  The load frame precedes the first GS3DStuff::update, so it does not update
  the camera.
- **Frame.** The game loop accumulates each frame's elapsed time. The frame's
  `presentCity` then calls `stepCityCamera`, after the player, vehicle, door
  feed and script updates of that frame. It applies, in order:
  1. this frame's script camera commands;
  2. PlayerTest::_SetTarget's camera switch;
  3. `CameraManager::update(elapsed ms)`.

  Smoke-test fixtures that present without a loop frame update with 0 ms.
- **Reading the camera.** Everything reads the node:
  - `cityCameraMatrix(node, aspect)` builds the Vulkan view-projection from
    `node.position`/`target`/`up` (with OnRegisterSceneNode's +0.5 X
    adjustment) and `node.fov`/`nearValue`/`farValue`;
  - `RetailVisibilityCamera` gets the same node fields;
  - the transparent sort eye and the spawn query use the node too.
- **`CityCameraHost` objects.**
  - **Player:** `CityPlayback::player`, or the opening placement before the
    player spawns.
  - **Vehicle:** `CityPlayback::vehicle`.
  - **Payphone pursuer:** a lock target.
  - **Loco opponents:** lock targets, `lockTargetBase + i`.

  The host answers each call from production state:
  - `GetFront`/`GetRight` are the negated placement matrix columns 1 and 0,
    and the scene Z axis is column 2.
  - Character +0x9c is the Bip01 world height above the floor in the
    player's gameplay clip (run, punch or idle loop). The production keeps
    Bip01 in the skeleton above a floor placement, so `GetPosition().Z` is
    floor + that height.
  - `PhysicAttributes::GetHeight` is `CityTerrain::groundContact` under the
    point.
  - `getVelDirec` is the sign of the production speed along the heading
    above 0.00001 m/s.
  - `GetSpeed` is `|speed| / 100 / 1000 * 3600` (km/h, as `GetSpeed`
    0x307ba5 computes it from m/s).
  - +0x50/+0x44 are GetRight/GetFront of the unrolled heading:
    `Vehicle::_setYaw` rotates (−1,0,0) and (0,−1,0) by the body yaw.
  - +0x3a4..+0x3b4 are `Structs::Vehicle` +164/+152/+100/+144/+140. Vehicle.cpp
    `Load` confirms this mapping (cameraMinDistance, cameraSideDistance,
    cameraPositionHeight, cameraLookHeight, cameraLookAhead).
- **Callers.**
  - The OG-140 PlayerTest car interaction (`CityPlayerCarHost`) now performs
    its camera calls:
    - `enterCar`: `enterMode(2, car, 0.1)` after the close-door clip;
    - case 6: `goToSide(left)`;
    - `_SetTarget(0, changeCamera)`: the mode-1 / flags240 rule;
    - `exitCar(true)`: `enterMode(0, player, 0.3)`;
    - case 9/16: `enterMode(0, player, 0, 1)`;
    - `setTouchScreenInputs`.

    `CityPlayback::drive` no longer starts camera transitions.
  - Checkpoint restore and the production mission re-staging sites
    (`activatePostLcDrive`, `activateNextMissionVehicle`, the smoke fixture)
    call `enterMode(0, player, 0, 0)`, the world-load camera. The script-30
    departure that seats the player calls `enterMode(2, car, 0, 0)`.
- **Script cameras.**
  - The startup Script VM's `setSceneCamera` + `cameraEnterMode` arrive
    through `RetailMissionHooks::selectCamera`. `CityStartupPlayback` queues
    them, and the host applies them as CamSet:
    - `setSceneCamera(SceneCamera::Load(position, look-at words))`;
    - `enterMode(3, 0, ms/1000)`;
    - `setTouchScreenInputs(false)`.

    A command without a scene is applied as CamDefault:
    - `enterMode(2, car, 0.1)` for an occupied car, otherwise
      `enterMode(0, player, ms/1000)`;
    - `setTouchScreenInputs(true)`.
  - The production cinematics that city_assets decodes are replayed by
    `CityCameraTimeline`. Each `CityCameraMove` is replayed as CamSet of
    `second` over `durationMs`; the authored `first` is ignored. The
    timelines are:
    - the opening track (`opening.cameras`/`followCameraMs`);
    - the payphone cinematic;
    - every mission cinematic (`cameras`/`followCameraMs`/
      `followCameraTransitionMs`).

    The opening timeline skips the CamSets before `handoffMs`, which the
    startup VM already executed.
  - Some production cinematics end while a SceneCamera is still active,
    because no decoded CamDefault exists for them: the payphone, and scenes
    without `followCameraMs`. Those get CamDefault with 0 ms.
- **Input.** The Windows camera input is a right-button drag or the right
  stick, in 480x320 units summed per frame.
  - A frame with movement is one `processTouch` with id 0 and that
    displacement.
  - The first still frame is `processTouchRelease`.
  - Each tap is a zero-displacement touch, then a release at its time.
  - The manager classifies tap, double tap and drag with its own thresholds.
  - The double tap runs the original action:
    - in a car: Lock clear, and `enterMode(2, car, 0.3)` when
      `getVelDirec() == 0`;
    - on foot: `PlayerTest::_SetTarget(0, true)`, which clears
      `locoLockTarget` and the payphone lock and returns to follow per the
      flags240 rule.
  - The gamepad right-stick click performs the double-tap action.
  - OG-449 / OG-454: the left button is the camera finger. It is a
    `processTouch` with its point and displacement in each frame it is
    down (its drag turns the camera), then the release (see "Tap
    targeting (OG-449)" and "The camera finger (OG-454)").
  - OG-454: every camera touch (left button, right button, right stick)
    takes one shared sequence number. The closed-frame rule below drops the
    right button's taps and drags too.
- **Movement basis.** `CityPlayback::walk` takes `cityCameraMoveForward`:
  player − `CameraManager::getPosition()`, or target − player while the
  player has a target, as in `PlayerTest::move`. It moves along that forward
  and the screen right `cross(forward, +Z)`, the basis `cityCameraMatrix`
  renders with.

  With a freshly initialized follow camera, that direction is the player's
  front, so the OG-101 regression still holds unchanged: four headings and
  four input directions all agree with the rendered right and forward axes.
  `verifyGameplayMovementAxes` also checks that after a drag, right input
  follows the rotated camera.

### Tap targeting (OG-449)

The original, on foot (ARM, `llvm-objdump --mcpu=arm1136jf-s`):

1. **`CameraManager::processTouchRelease` 0x333095.**
   - A release counts only with touch input on, no menu-consumed cursors
     and no cinematic.
   - It is a drag when more than 499 ms (literal 0x1f3, `bhi`) passed since
     the first `processTouch`, or when a summed per-axis displacement
     (+0xa4 / +0xa8) is above 9.
   - Otherwise it is a double tap within 499 ms of the last tap (+0x24),
     else a tap.
   - A tap calls `tappedTarget(this + 0x9c, Camera::getPosition())`
     (0x333160). Then:
     - mode 2: `Lock::setTarget(hit)`;
     - otherwise, only when the camera target (+0xc) is `PlayerTest + 4`:
       - a hit equal to `_GetTarget` gives `_SetTarget(0, true)`;
       - another hit gives `_SetTarget(hit, true)` (0x333194);
       - a miss with a target gives `_SetTarget(0, true)` (0x3331f8).
2. **`tappedTarget` 0x332f95.**
   - It casts `getRayFromScreenCoordinates(touchPoint, getCamera())`. The
     vector it normalizes is unused, and the position argument is never
     read (r2 is overwritten at 0x332fa4).
   - It tries `getClickedTarget(ray, true)`, then `(ray, false)`.
   - It drops a hit whose vt+0x54 `isDead` is true.
3. **`getClickedTarget` 0x332cf5** walks `GetFirst(0)` and needs, in this
   order:
   - s_type 5 when primary;
   - `isEnabled`;
   - a visible scene node;
   - `isVisibleOnScreen`;
   - +4 bit 2 (`lsls #0x1d`);
   - not `isDead`;
   - `getSkinMesh`.

   It pads the mesh box by `d² / 40000`, doubled for s_type 5 with
   `PlayerTest +240 & 0xfe`, and tests the line (`retailCameraClickedTarget`,
   oracle-tested since OG-148).
4. **`CSceneCollisionManager::getRayFromScreenCoordinates` 0x282681.**
   - The far plane's `getIntersectionWithPlanes` with (top, left),
     (top, right) and (left, bottom) gives farLeftUp, farRightUp and
     farLeftDown.
   - dx = x / viewport width and dy = y / viewport height. The device
     viewport is the 480 x 320 touch space.
   - The ray starts at the frustum's camera position and ends at
     `(farLeftUp + leftToRight·dx) + upToDown·dy`.
   - It is `retailVisibilityRayFromScreen` (retail_visibility.cpp).

The port, on the default Play path:

- **Input.** `Win32TouchInput` reports the left-button touch outside a menu
  in each frame it is down (`takeCameraTouchHold`: its point in 480 x 320
  units and its displacement since the last frame), and when it is released
  (`takeCameraTouchReleases`: the down and up times, the last point, and the
  displacement from the first point).
- **Frames.** `cityCameraFingerFrame` (city_view.cpp, OG-454) passes the held
  touch to `processTouch` in each frame, with its point and displacement, so
  the left drag turns the camera as the right one does. The release is
  `processTouchRelease` in the next frame, and the manager classifies it as
  drag, tap or double tap. There is no pre-filter in vulkan.cpp any more.
- **Quick touches.** A touch that began and ended between two frames is one
  `processTouch` at its down time with its displacement, then the release at
  its up time. The device's CHudManager would never see such a touch
  (TouchScreenBase::touchEnded 0x34c3c9 deactivates the slot at once). The
  port keeps it so that a click shorter than a frame, and the harness tap,
  still work.
- **Closed frames.** A touch that began before a frame in which the camera took
  no touch (a shop menu, a failure, a mission title, a cinematic, or a
  GSBlockingTutorial caption, which is a pushed GameState) is dropped: GSGameplay's
  CHudManager never passed it to `processTouch`. Each touch carries a sequence
  number for this test (see "The camera finger (OG-454)").
- **Tap.** `cityCameraTap` (city_view.cpp) runs the tap action:
  - The ray comes from `CityPlayback::viewFrustum` (the frustum OG-447 binds
    for `isVisibleOnScreen`).
  - `CityPlayback::tappedTarget` builds the candidates: the same list-0
    objects as `playerAttackableTarget`, each with the meleeSkinBox mesh box
    (SKIN_BOUNDS.md: the skinned node's box has no node transform).
  - A hit Loco becomes `locoLockTarget`. A hit payphone attacker sets
    `payphoneTargetLocked`.
  - A release clears the lock as the double tap does.
  - `cityCameraTrackTarget` then enters the lock camera.
- **Allies.** Script 27's allies (+4 0x240) cannot be tapped, as in the
  original.

### The camera finger (OG-454)

The original (ARM, `llvm-objdump --mcpu=arm1136jf-s`):

- **`CHudManager::update` 0x324399.** Each HUD element claims the touch that
  began in its region (`getTouchIDInitiatedInRegion`, vt+0x38). The touch list
  (`getTouchIDList`, vt+0x54) is then compared with the claimed list. The first
  unclaimed touch goes to the default receiver's `processTouch(id)` (vt+0,
  0x3245fc), in every frame. With no unclaimed touch, and while the receiver
  is used (vt+8), it calls `processTouchRelease` (vt+4, 0x3245f6).
- **`CameraManager::processTouch` 0x332bf1.** It returns when touch input is
  off, in mode 4, for menu-consumed cursors, or in a cinematic. Otherwise:
  - the first call stores the time (+4);
  - it adds |`getTouchDisplacement`| per axis to +0xa4 / +0xa8, resetting them
    on the first call of a drag (+0x9a);
  - it calls `FollowCamera::updateAngles(2·dx, dy)` 0x33321c or
    `VehicleCamera::updateAngles(dx, dy)` 0x3350fc for the current camera;
  - it stores `getTouchPoint` at +0x9c / +0xa0 and sets +0x99 (used).
- **The touch screen clear.** A pushed GameState stops GSGameplay's updates,
  because StateMachine::update 0x2d6368 updates only the top state.
  `GS3DStuff::resume` 0x2dc361 and `wakeup` 0x2dc32d, through
  `StateMachine::popState` 0x2d63f9's resume, call `TouchScreenBase::clear`
  0x34c399, which makes every slot inactive. `GSBlockingTutorial::ctor`
  0x2e0cf5 and the shop, busted and fade states' constructors do the same.
  `touchMoved` 0x34c78d returns for an inactive slot, and `getTouchIDList`
  0x34cbc1 lists only active slots. So a touch begun before a pushed state
  never reaches the camera again. While +0x99 is still set, the first
  GSGameplay frame after the pop finds no touch and calls
  `processTouchRelease`.
- **Cinematics clear too.** `ScriptManager::update` tests `isInCinematic`
  (0x33f586) and, in a cinematic frame, branches to 0x33f8c0: it updates the
  skip button (+0x48) and, unless a touch began in the skip button's region
  (`getTouchIDInitiatedInRegion`, 0x33f8f0), calls
  `ScriptManager::checkScreenPress` (0x33f8fa). checkScreenPress 0x33f4c9
  ends with `TouchScreenBase::clear` (0x33f502). So every cinematic frame
  drops the touches begun so far, and a touch held into a cinematic never
  reaches the camera again. `processTouch` and `processTouchRelease` also
  return under `isInCinematic` (0x332c1a, 0x3330c6) without clearing +0x99,
  so the held touch's release is the first `processTouchRelease` after the
  cinematic. (The port's script layer models this branch in
  retail_mission.cpp, `skipButtonTouched` / `checkScreenPress`.)

The port (`CityCameraFinger`, `cityCameraFingerFrameStart`,
`cityCameraFingerFrame`):

- **Sequences.** `Win32TouchInput` numbers every camera touch with one
  counter (`cameraTouchSequence`): the left button's touch, the right
  button's touch, and the right stick from the moment it leaves its dead
  zone. Each left release and hold, each right tap
  (`CameraTap::sequence`) and the frame's drag (`cameraDragSequence`)
  carry their touch's number.
- **Frame start.** Each CityRender gameplay frame starts, before the shop and
  repair early returns, by recording the last touch begun so far. If the last
  frame was closed, every touch up to the one recorded before it is dropped.
- **Open frames.** A frame is open only when the camera block runs outside a
  cinematic and with no blocking caption. A cinematic frame is closed because
  the original's cinematic frame clears the touch screen (above); the
  touch that began on the skip button, which the original does not clear,
  has no counterpart on this path (the cutscene skip is a key,
  `takeCutsceneSkip`).
- **Right button and stick.** A drag is one `processTouch` per frame. Its
  release is the first open frame without one. A tap is a still touch and
  its release at its time, with no point. Both are dropped when their touch
  began before a closed frame, and a closed frame passes none.
- **Left button.** The held touch is a `processTouch` in each open frame. Its
  release in an open frame is `processTouchRelease`, and a tap runs
  `cityCameraTap`. A release that comes in a closed frame waits for the next
  open frame. A held touch that a closed frame dropped is released at the
  first open frame, as the original's release after the clear; its later
  moves and its release reach nothing.
- **Approximation.** The displacement is the frame's sum of moves (480 x 320
  units), not `getTouchDisplacement`'s last move delta, as for the right
  button (OG-148).
- **Tests.** `verifyCameraFinger` (tests/city_collision_lock.cpp) and
  `verifyCameraTouchReleases` (tests/win32_input.cpp).

### Deviations eliminated

The ten production deviations recorded before OG-148 are now covered by the
original code:

1. **On-foot follow.** The pose comes from FollowCamera
   init/update/resynchronisation.
2. **Drag.** Rates are applied in radians, a frame applies its last
   displacement, the pitch is limited to [45°, 80°], the vehicle camera only
   yaws, and the camera offset is rewritten on drag and release frames.
3. **Vehicle camera.** `GetSpeed`, the facing dots against +0x50/+0x44,
   `getVelDirec` gating, `rotateXYBy` in degrees and the int settings come
   from the original code. The `Vehicle::Load` mapping is now confirmed.
4. **Transitions.** AnimatableType runs towards the frozen `init` pose. A 0 s
   transition costs one frame, and `enter()` runs after the transition.
5. **Re-entering follow.** `FollowCamera::init` runs on every `enterMode(0)`.
6. **Shake.** The original formula is used. The timer advances by
   `elapsed·−1000` and is held during transitions and on release frames. The
   shake applies in every mode except scene.
7. **FOV and up vector.** These are read from the node, so `setFOV` and
   `updateUpVector` would take effect. No production caller changes them yet;
   see below.
8. **Lock and targeting.** LockCamera now runs for the production lock
   targets. OG-449 binds on-foot tap targeting. FPS mode is still unbound;
   see below.
9. **Cinematic interpolation.** Shots interpolate from the current camera to
   the SceneCamera only.
10. **Double tap.** The tap rule is unsigned `≤ 499 ms`, and the original
    actions apply in a car and on foot.

### Remaining and unbound

- **Tap targeting in a car, and taps on other objects.** OG-449 binds the
  on-foot tap (below). OG-454 confirmed both items are still blocked:
  - In a car (mode 2) the original calls `Lock::setTarget(hit)` (0x3331ea).
    CityRender has no Lock: `RetailLockInstance` exists only in the
    `--retail-session` world session (LOCK.md "Production duplicates"), so a
    car tap targets nothing.
  - The tap's candidates are the fight Characters, the payphone attacker and
    the player. The original's non-primary pass (`getClickedTarget(ray,
    false)`, 0x33307a) takes any list-0 object with +4 bit 2, a scene node,
    `isDead` false and a skin mesh. `LevelObject::isDead` 0x2f74f5 returns
    true and `LevelObject::getSkinMesh` 0x2f74f9 returns NULL, so only
    Characters and Vehicles can be hit. `Vehicle::getSkinMesh` 0x307b19
    returns +0x144 (the skin, +324) and `Vehicle::isDead` 0x307b71 tests
    health (+0x398) ≤ 0. All 44 vehicle metatypes carry +4 0x244 (bit 2
    set), so on foot a tap on a car would lock it.
  - The port has no player target that is a Vehicle. `locoLockTarget` and
    the payphone lock name fight Characters, the lock camera tracks only
    those, and the punch on a Vehicle target is not ported. Ambient
    pedestrians are not list-0 NPCs yet (OG-489). `playerAttackableTarget`
    has the same gap.
- **Right-button taps carry no point.** A right-button tap (the camera drag
  button) still only feeds the tap and double-tap timing.
- **Quick left touches (deviation, kept on purpose).** A left touch that
  began and ended between two frames reaches the camera as one
  `processTouch` and its release (see "Quick touches" above). The device
  would never see it. Win32 can deliver a click's down and up in one message
  batch, and the harness tap (S26) does, so dropping it would lose real
  clicks.
- **Displacement (approximation).** A frame's displacement is the sum of
  its moves, not `getTouchDisplacement`'s last move delta (0x34c8c5), for
  both buttons.
- **FPSCamera (mode 4).** The production has no SniperControlHandler or
  CControlManager sniping, so nothing enters mode 4. The FPS host calls throw
  `std::logic_error` if reached.
- **`updateUpVector`.** It has no production caller. CDrivingControlHandler's
  tilt has no Windows input, and the ScriptManager call (0) has no host. The
  up vector stays (0,0,1).
- **`goBehind(+368)` (OG-174).** `PlayerTest::initDriving` 0x301911 stores +312 (the car in
  proximity) into +368 just before the call, so the object is the car being entered.
  `CityPlayerCarHost::cameraGoBehind` binds it through `cityCameraGoBehind` when the name is the
  production player car (`CityCameraWorld::vehicle`). Any other name has no camera identity and
  still throws "unbound host".
- **Script VM camera calls outside the startup.** The mission-script
  `RetailMissionHooks` used by `vulkan.cpp` bind no `selectCamera`, so a
  mission script that executes CamSet/CamDefault, or the rewind camera reset
  (bits 512/1024), fails as unbound. This is unchanged from before OG-148:
  production mission cinematics are decoded timelines, not VM runs.

  The VM's own `setTouchScreenInputs` writes `RetailMissionFields` in
  retail_mission.cpp, which is not reachable here. The host applies the
  CamSet/CamDefault touch switch itself.
- **Commands city_assets does not decode.** city_assets keeps one CamDefault
  per decoded scene, and none for the payphone.
- **Other unbound callers.** GSFailure's `enterMode(2/0, 0)` and Vehicle's
  disable path `enterMode(0, player, 0.3)` have no production caller. The
  host applies the latter only when the car disappears while the vehicle
  camera follows it.
- **Approximations.**
  - Root height is taken from the production gameplay clips, not the
    original animation controller.
  - The shake timer is set at the production explosion event in
    `updateMission`, not in `drawExplosion`.
  - OG-345: the camera borrows the application's one lrand48 stream
    (`CityCameraWorld::random`, vulkan.cpp `gameRandom48`, seeded once at
    Application::Init); an unbound camera throws on a shaken frame.
  - city_assets clamps the minimum distance to [1, side]. A missing word 152
    keeps the old 720/390/130/0/720 default.
  - `Vehicle::onCameraEnter`, which starts the radio, is only counted:
    production keeps its own radio start.
- **No 3D listener.** `SoundManager::setListenerPos` is recorded in
  `CityCameraWorld` only; production audio has no 3D listener.

## World-load Player camera host (OG-173)

GS3DStuff::load step 11 calls `CameraManager::enterMode(0, playerTest, 0, 0)`.
Since OG-173 it runs natively on the application `RetailCameraManager`:
`RetailSessionHost::cameraEnterPlayerMode` is
`RetailPlayerCameraHost::enterPlayerMode` (retail_player_camera.h/.cpp).

- **Host.** `RetailPlayerCameraHost` is a `RetailCameraHost` over the
  `GS3DStuff::playerTest` slot (`RetailSessionOwners::playerTest`). The
  Player's camera identity is `retailPlayerCameraObject` (0);
  `identity(RetailTargetEntity&)` maps the Player to it and rejects every
  other object. FollowCamera::init 0x333789 reaches, on the PlayerTest
  LevelObject subobject (PlayerTest vtable 0x4aaf6c):
  - vt+0x30 `LevelObject::GetPosition` 0x31684d and vt+0x3c
    `LevelObject::GetFront` 0x31782d: `RetailLevelObject::getPosition` /
    `getFront`, the cached absolute matrix of the Player's current context
    scene (+0x10, stored by `PlayerTest::switchContext`). No position is
    cached or substituted; without a scene the native call throws where the
    original dereferences NULL.
  - `owner->+0x18->+8` (PhysicInfo[0]), then `SetPhysicInfo` 0x31eb15 and
    `GetHeight(position, 0, false)` 0x31ff49 on FollowCamera +0x24:
    `RetailFollowCameraPhysics::ownerHeight` over the Player's
    `RetailCharacterPhysics` height controller state.
  - vt+0xc8 `Character::setCameraOffset` 0x2f1771: `RetailPlayerObject::cameraOffset`
    (Character +0x50), the field movement reads.

  The other Player reads of the cameras are answered from the same owner:
  `GetRight`, the scene node and its absolute Z axis, Character +0x9c
  (`height156Value`), `getCameraOffset` and `PlayerTest::_GetTarget` (+264;
  a target other than the Player has no identity and throws). The Vehicle,
  FPSCamera enter/exit, MenuManager, touch, `SoundManager::setListenerPos`,
  `lrand48` and `Explosion::s_cameraShakeTimer` callees have no owner in this
  host and throw `std::logic_error` naming the original callee. enterMode(0)
  reaches none of them; `CameraManager::update` does.
- **FollowCamera +0x24.** `RetailFollowCameraPhysics` is the FollowCamera's
  private `new PhysicAttributes(1, NULL)` 0x31b29d: one slot, no body, no jump
  state (+0x70 is 0). It is a native `RetailHeightController` in the terrain
  context and world of the Player's own PhysicAttributes
  (`RetailHeightController::terrainContext` / `physicsWorld`), the one height
  context of the world. `RetailHeightController::setPhysicInfo` is the new port
  of `SetPhysicInfo` 0x31eb15 (vertices, node, triangle, normal, changed = 1,
  cached position, then UpdateEdgesCollisions). `RetailFollowCamera::init`
  now performs its tail `SetIsOnGround(0, false)` 0x33388c on the bound
  attributes.
- **Binding time (native adaptation).** The original allocates the
  attributes in the CameraManager ctor, at the first `getInstance` (world-load
  step 5, `setCameraFarValue`). The native manager has no height context
  there: the terrain is built later and belongs to the world. The first
  `enterPlayerMode` therefore binds them (`RetailCameraManager::bindFollowPhysics`,
  which also runs the ctor's init(NULL) tail) before enterMode; later calls
  keep them. The only difference is the pool slot order: the FollowCamera's
  slot is taken after the Player's instead of before. Pool slots only give
  collision groups (index + 1) to the bodies a PhysicAttributes creates, and
  the FollowCamera's creates none (its slot 0 is never on ground, so
  UpdateEdgesCollisions returns at once). Its own group differs from the
  Player's, as in the original.
- **NULL `playerTest`.** GS3DStuff::load NULL-guards the PlayerTest to
  LevelObject adjustment (0x2e035a..0x2e0362; 0x2e04b4 passes r2 = 0), so it
  calls `enterMode(0, NULL, 0, 0)`, and FollowCamera::init takes its owner-NULL
  branch (0x33379c to 0x333880): owner NULL, resynchronize 0, the tail
  `SetIsOnGround(0, false)`, no other read. `enterPlayerMode` does the same
  with `retailCameraNull`. Without a Player there is no height context, so
  attributes that are not bound yet stay unbound; the tail is held
  (`RetailFollowCamera::groundTailPending`) and applied by `bindFollowPhysics`
  after the ctor's tail, which gives the original ground flags.
- **Lifetime.** The original PhysicAttributes pool is a global static array
  of 50 bytes (`new[]` on first use) and the CameraManager a singleton, but the
  manager is per world: GS3DStuff::unload 0x2de9f4 calls
  `CameraManager::getInstance()->clean()` 0x332011, which deletes the cameras
  (`~FollowCamera` 0x3332c1 deletes +0x24, and `~PhysicAttributes` 0x321325
  frees its pool slot), deletes the manager and clears `s_instance`. The next
  world load's `getInstance` constructs a new manager, whose FollowCamera
  takes the freed slot again. Natively the pool belongs to the world's
  `RetailHeightTerrain`, so the contract is:
  - `RetailCameraManager::clean` is that call: it releases the FollowCamera
    attributes (the controller returns its slot to the terrain pool) and puts
    the manager back in its ctor state. It must run while the world's terrain
    and `b2World` are alive.
  - `RetailSessionHost::unloadCamera` performs it, and the session's
    destructor does so when the attributes are still bound: a session ends
    with the world it loaded and must be destroyed before that world's
    terrain.
  - Destroying the manager while the world is alive is also safe (its
    attributes return the slot to the living pool).
  - `enterPlayerMode` with attributes bound in another world's terrain context
    (no clean at that world's teardown) throws instead of reusing them.
- **Managers without the attributes.** city_view's `CityCameraHost` answers
  `followPhysicsHeight` from production terrain and binds no attributes; its
  `RetailFollowCamera::init` holds the SetIsOnGround tail in `groundTailPending` instead of
  running it (it stays pending there, since nothing binds); nothing reads the ground flags
  there. The OG-126 fixtures (no attributes) are unchanged.

Evidence. `port/build/reviews/OG-173/oracle/og173_oracle.py` (OG-118
harness) runs the original `CameraManager::getInstance` 0x332539: the real
ctor 0x3323d1, the real FollowCamera, LockCamera, VehicleCamera and FPSCamera
ctors, the FollowCamera's real `PhysicAttributes(1, NULL)` with
`PhysicInfo::PhysicInfo` / `Reset`, and `init(NULL)`. It then runs the real
`enterMode(0, player, t, flags)` six times and `enterMode(0, NULL, 0, 0)` once,
then the real `CameraManager::clean` (all camera destructors, `~PhysicAttributes`)
and a new `getInstance`, checking that the new FollowCamera takes the freed
pool slot. The Player's vtable slots are the
real `GetPosition`, `GetFront` and `Character::set/getCameraOffset`, its +0x18
is a real `PhysicAttributes(1, NULL)` prepared by the real `GetHeight`, and
its scene node getters return the absolute matrix of the native context scene
(`retail_player_camera_test --absolute`). Only the soft-float PLT,
`operator new` / `delete` / `delete[]`, `Application::GetInstance`, the scene manager's
`addCameraSceneNode` and the camera node setters it receives are endpoints.
The cases cover the world-load call (t 0, flags 0, four times: a fresh
PhysicInfo cache, a prepared cache, a tilted scene and a rotation past 180
degrees), the NULL-owner call, flags 1 and flags 2 with a 0.5 s transition.

`retail_player_camera_test` replays them on the canonical Player of
`tests/retail_player_object.cpp` (constructor and `switchContext(Context0,
false)`), through `enterPlayerMode` for the world-load cases (a host over an
empty `playerTest` slot for the NULL one). It matches 879 words: the camera
node, the manager words and both transitions, the follow words, the Player's
PhysicInfo[0], the Player camera offset and the FollowCamera's PhysicInfo[0],
after the ctor, after every case and after `clean`. Skipping the init tail
SetIsOnGround fails it at case 0, word 102. Native-only checks cover the
heightmap path (the copied state and the height on the fixture triangle), the
single binding, the identities, the throwing callees, the NULL-owner call
before any binding (the held tail), a Player before `switchContext`, and the
lifetime: two worlds loaded in sequence on one manager with `clean` at each
teardown, the rejected reuse of a previous world's attributes, and both
destruction orders (world after its clean, manager before its world), also
under the Debug heap and iterator checks.

The session test rig records the two original landmarks (`getInstance`,
`enterMode`; og159_world.py has enterMode as an endpoint). Its Player has no
context scene, so it checks that the native enterMode stops at
`LevelObject::GetPosition`'s scene read. The attributes were bound by then; the
rig's session destructor releases them before the rig's terrain is destroyed.

Not covered by original execution: the heightmap branch of `GetHeight` (the
oracle's PhysicInfo has no selected node; the native core is the
HEIGHT_SEARCH.md one). The pool index words are not compared (see binding
time).

## Leaving a car while the camera holds an earlier one (OG-751)

This is a deliberate deviation. `VehicleCamera::goToSide` 0x3351dd tests its vehicle (+0x1c) for NULL only. The
original then calls `LevelObject::GetFront` 0x31782d, which reads through the scene node (+0x10) at 0x317834. A
despawned car has no scene node, and the original reads address 0 there (run on the original code:
port/build/reviews/OG-743/review/arm/og751_oracle.py).

- **How the camera comes to hold such a car.** Nothing clears +0x1c when a car despawns; only `VehicleCamera::init` sets
  it. PlayerTest state 5 calls `CControlManager::enterCar` with "change the camera" off when the player sits down during a
  cinematic. The camera then keeps the car of an earlier ride. If the cinematic ends without a camera command, the player
  drives on in the new car, and state 6 calls `goToSide` when they get out.
- **What the port does.** `RetailVehicleCamera::goToSide` returns when the vehicle has no scene node, as it does for no
  vehicle. `VehicleCamera::init` 0x33530d has the same test in the original. The manager's two transitions still begin and
  have equal ends, and `exitCar` then gives the camera back to the player.

## World camera host part (OG-202)

HOST_INVENTORY.md cluster K24: the 16 `RetailCameraHost` callees whose
owners are world objects. Before OG-202 `RetailPlayerCameraHost` threw them.
They now run in production through `RetailWorldCamera`
(port/world_host_camera.h/.cpp).

- **No second camera.** `RetailWorldCamera` holds no camera state. It is a
  `RetailPlayerCameraWorld` (retail_player_camera.h). `RetailWorldSession`
  owns it (`camera()`, created right after the session host). The session
  binds it into the session host's OG-173 `RetailPlayerCameraHost` with
  `bindWorld`, and unbinds it in its destructor after the Player is
  released. The application's one `RetailCameraManager` and its
  Follow / Vehicle / FPS cameras stay the only camera state.
- **Owners.** `RetailWorldSessionOwners` is unchanged. The part borrows:
  - the step-9 `playerTest`, the menu manager, the touch screen and the
    application `RetailRandom48`;
  - the session's `RetailExplosionGlobals` (`Explosion::s_cameraShakeTimer`)
    and its K12 `RetailWorldSound`;
  - the session host's `RetailControlManager`;
  - a `RetailWorldVehicleRadioHost` per Vehicle (CHudManager::hide / show,
    ScriptManager::isInCinematic);
  - the K10 `RetailWorldVehicleWorld::objectSpeed` (LevelObject vt+0x58
    GetSpeed).
- **Identities.** The original passes LevelObject pointers. The Player stays
  `retailPlayerCameraObject` (0), with the OG-173 rows. Any other
  `RetailLevelObject` gets an identity i + 1, held in an OG-245
  `RetailObjectViews` (retail_object_views.h) keyed by its address and
  shared-owner identity. Identities are never reused. An
  object no shared owner holds is rejected. Resolving a destroyed object
  throws where the original reads a dangling pointer.
- **Rows.**
  - `position` / `front` / `right` / `hasSceneNode` / `sceneNodeZAxis` read
    the owner's context scene (`sceneNodeZAxis`: the root's absolute matrix
    [8], [9], [10]).
  - `followPhysicsHeight` runs on the Player or any `RetailCharacter`
    (`characterPhysics()->actor()`). Any other owner throws, naming
    FollowCamera::init 0x333789.
  - The Vehicle rows: `getVelDirec` 0x311cdd; the motion state's yaw basis
    +0x50 / +0x44; `tuning().camera`, Load's record words
    164 / 152 / 100 / 144 / 140.
  - `Vehicle::onCameraEnter` 0x30a379: `RetailVehicleRadio::onCameraEnter`
    over flags344 bits 23 (radio enabled) and 24 (started; set after the
    first `playRadio`).
  - FPSCamera::enter 0x333f71 and exit 0x3340c1 (the callees between their
    RetailFpsCamera word stores); scroll 0x333e41's
    SetRotation(GetRotation * set(0, 0, angle)).
  - updateTouchInputs 0x334389's TouchScreenBase calls vt+0x54, vt+0x44
    (result unused) and vt+0x40. A NULL point throws.
  - `MenuManager::consumedCursors` 0x2e3f19 (+0x19c).
  - CameraManager::update 0x332771's lrand48 and the shake timer.
  - K12's `SoundManager::setListenerPos` 0x352841 (`bx lr`, OG-199) is
    reused as the listener row.
- **`CHudManager::sniping` 0x323abd** is FPSCamera::enter's first callee. It
  swaps the active IHud to the CHudManager sniper (+0x10) or camera (+0x14)
  IHud by weapon type. OG-277: the session's owner calls the K11
  RetailWorldHud::sniping (RetailHud sniperHud / cameraHud); it throws naming
  the call only before that HUD exists.

### Evidence (OG-202)

`port/build/reviews/OG-202/og202_oracle.py` (unicorn, og108_oracle) runs
these on libsanangeles.so: `MenuManager::consumedCursors`,
`Vehicle::onCameraEnter` (7 flag words x cinematic 0 / 1),
`Vehicle::getVelDirec` (disabled vehicles), `FPSCamera::enter` / `exit`
(entered 0 / 1), `FPSCamera::updateTouchInputs` (10 touch lists) and
`CameraManager::update`'s shake (8 timer / dt cases, a seeded lrand48
stream). Their callee sequences and words are
`tests/world_host_camera_original.inc` (177 rows).

`world_host_camera_test` replays them through `RetailPlayerCameraHost` bound
to the part. Native-only checks cover:

- identity lifetime;
- the Vehicle words;
- the strict sniping stop;
- rotatePlayer;
- binding and unbinding.

`--assets` runs every retail Car record's +0x128 default radio station
(record word 96) through onCameraEnter over the retail RadioStation
catalogue: 44 records, 5 stations. Vehicle::Load itself reaches the K08
animator host. Its camera-word stores are covered by
tests/retail_vehicle.cpp's original Load hashes.

Not executed on the original:

- `getVelDirec` with an enabled vehicle (Box2D state);
- `followPhysicsHeight` for a non-Player Character;
- `setListener` (no body to observe).

### CityCameraHost duplicate (OG-151)

city_view.cpp's `CityCameraHost` still answers the
same rows over the approximate playback. It is a duplicate for OG-151 to
retire. It differs from the production part in these ways:

- It clamps and converts the vehicle camera words (city_assets.cpp's
  minimumSetback clamp).
- It derives the velocity direction from the car speed, and the basis
  vectors from the yaw.
- It keeps its own listener and playback shake timer; lrand48 is the borrowed application stream (OG-345).
- It counts `vehicleCameraEnters` instead of running the radio.
- Its FPS rows throw "Unbound camera host".

OG-202 does not edit city_view.cpp or vulkan.cpp.

## Retail-session camera placement (OG-400)

The `--retail-session` smoke camera at update 36, (-50752.6, -32711.9, 1002.01), about 60 km from the actors, is the
original's opening-cinematic camera. The test rigs' (0, 450, 150) is the follow camera on a Player that nothing has
placed yet. No camera code changed.

- **Load step 11** (GS3DStuff.cpp `case 11`): `CameraManager::getInstance()->enterMode(0, playerTest, 0, 0)`.
  FollowCamera::init puts the eye 450 behind GetFront at owner.Z + 150. The Player is at the origin:
  `new PlayerTest(world)` (step 9) sets no position, and the original load never moves it. So the first frame after
  the switch, in the smoke and in the rigs, is the follow pose (0, 450, 150) looking at (0, 0, 180).
- **The first GS3DStuff::update** runs ScriptManager::update before CameraManager::update (0x2e0a40 / 0x2e0a4a).
  Only the smoke runs the startup script. It issues two CamSets (Script::executeCommand case 12 0x33b5d6:
  setSceneCamera(findObject(arg1)), `enterMode(3, 0, arg2 / 1000)`, setTouchScreenInputs(false)), traced natively:
  - SceneCamera A, transition 0: position (-50753, -32712, 1002), look-at (-52441, -35747, 896)
    (SceneCamera::Load 0x334fe9 over the level object's position and look-at words);
  - SceneCamera B, transition 20 s: (-43260, -31545, 1119), look-at (-41832, -35302, 1159).
  The 0 s transition writes A's pose in one frame. AnimatableType::Update 0x331df5 then pans linearly towards B.
  At update 36 the node is at A plus the pan's first milliseconds. The pan moves about 0.4 units per smoke update,
  which is about 1 ms of device time (GS3DStuff::update's elapsed is getRealTime() - lastTime, not the 33 ms the
  smoke passes to Application::Update). OG-405: since OG-286b the smoke's device clock advances 33 ms per update, so
  the pan now moves about 12.5 units per update: the camera is at (-50728.3, -32708.2, 1002.4) at update 37 and
  (-46240.3, -32009.2, 1072.5) at update 400.
- **When the Player is placed (OG-405).** The startup script 94 never moves the Player (its 15 commands: the two
  CamSets, PlaySfx, FadeIn, Waits of 2000, 5000 and 7000 ms, SetDecal, FadeOut, StopSfx, the startup cinematic end
  and UnlockScript(17)). Script 17 starts with FadeOut, MissionStart (which waits for the mission title), the
  cinematic start and LimitToWeapon, PlayMusic, Enable(Juan_00), then **command 6, MoveTo(Marker_C2M0_P, Player)**,
  and CamSet(SceneCamera_C2M0_06) / CamSet(SceneCamera_C2M0_03, 4 s). In the smoke (33 ms per update) script 94 hands
  off at update 587 and the MoveTo runs at update 685: the Player goes to (-42632, -36816, 611) and the camera to
  (-43986.6, -32440.0, 1929.9), and the Player's skin is no longer culled. So (0, 0, 94.24) for the 400 pinned updates
  is the original's (traced natively with a temporary build, port/build/reviews/OG-405). See SCENE_MANAGER.md
  "OG-405".
- **Independent check.** The switch-off opening path decodes the same cinematic from city_assets (`opening.cameras`).
  Its opening smoke reports the camera words (-50659.3, -32697.4, 1003.46) looking at (-52308.4, -35741.4, 899.29).
  That point lies on the same A-to-B pan, later in the track.
- The actors the smoke camera culls (x > -3100: pooled pickups and an unplaced pthug) are far from the cinematic's
  city view, so culling them is the original's behaviour (SCENE_MANAGER.md, OG-396 review; OG-405 runs the original
  isCulled on the smoke's own rows).
- **Load step 4's camera.** No CameraManager camera exists before load step 5, so the compile drawAll's +0x230 is
  (0, 0, 0). See SCENE_MANAGER.md "The compile drawAll's light registrations". With OG-400 the session boundary makes
  the camera active in `addCameraNode` (load step 5's addCameraSceneNode 0x218a45, setActiveCamera at 0x218a9a)
  rather than at construction.

## Script scenes and the car exit in CityRender (OG-680)

**The scenes.** `cinematic_cameras_test --assets` decodes every script with the Script VM decoder and compares the
CamSets of all CityRender scenes with it: 177 CamSets, in order, with their transitions, against positions and
look-at words read from the SceneCamera records. It then runs the production timeline over every scene in 20 ms
steps (27,527 frames). Every frame lies on the straight line between the two script cameras within 1 cm, with
the CameraManager's own projection (50 degrees, 50 to 9000 cm). The scenes without a decoded CamDefault have
none in their script, or one of 0 ms (script 17), which is what `stepCityCamera` uses.

**Walls.** The original's cameras have no collision with walls: `FollowCamera` 0x333789 / 0x333ab1,
`VehicleCamera` 0x33530d / 0x335849, `CameraManager::update` 0x332771 and `enterMode` 0x3322bd query nothing but
the ground height in `FollowCamera::init`. The test cuts the pyramid from the eye to the near plane with the static
city's 140,879 triangles. Four script cameras of the retail data are inside it for 1 to 8 frames; the test pins
them:

- script 28: `SceneCamera_c2m601` (end of its transition) and `SceneCamera_c2m604` (start);
- script 29: `SceneCamera_C2M704`;
- script 36: `SceneCamera_C3M2_10`.

The blurred wall of scripts 19 and 31 while the player gets into the car is the original's too.
`PlayerTest::initDriving` 0x301911 calls `goBehind(car)`, which puts the camera 450 cm behind the player, away from
the car. There a wall stands closer than that behind the place where the test harness puts him.

**The car exit** was the port's fault. `PlayerTest::stopDriving` 0x304701 puts the player in the seat
(`positionInVehicle` 0x2f4a79) and turns him to the car before `updateCarInteraction` case 6 calls
`_SetTarget(0, true)`, which enters the follow camera over 0.3 s. `FollowCamera::init` fixes the transition's end from
the player's position at that moment. CityRender's player pose stays where he got in until
`CityPlayback::drive` starts the exit, later in the same frame. The camera therefore flew for 0.3 s towards the
place where he had got in, through whatever stood between, and then jumped back. `cityCameraSeatedPlayer` now
gives the camera host the seat, and during the exit clip the seat plus the clip's root motion. The seat equals
`retailCharacterSeatPosition` (checked against the original) within 0.1 cm.

The jump-out (`updateCarInteraction` case 9) and the pull-out (case 14) leave the seat before their camera call, so
the camera reads the player's pose there: the door dummy, or the seat. The jump-out enters the follow camera twice in one
frame (`_SetTarget` and `exitCar`). The second entry starts where the first one ends, so the view cuts at once; that is
the original's.

Open: when the exit clip ends, the player's pose changes from the clip's end to the place 210 cm beside the car that
`CityPlayback::drive` chose. That is a step of 27 to 66 cm in one frame, and the camera now takes it together with the
player. In the original the player stays where the clip's root motion brought him.

The spawn frustum follows the camera, so checkpoint 31's random streams changed with it (vulkan.cpp's pins).

`cinematic_cameras_test --assets <root> --trace <file>...` runs the wall checks over recorded frames. The probe that
records them is `port/build/reviews/OG-675/probe/og680-trace.patch`.

## The camera after a load, a death and an arrest (OG-754)

The original puts the camera behind the Player, and nothing moves it out of a wall.

* A load ends in `GS3DStuff::load` step 11: `ScriptManager::loadGame` (0x2e0330), then `CameraManager::enterMode(0, player,
  0, 0)` at 0x2e036e. A save's block 4 has run `SetPosition` and `PlayerTest::Respawn` 0x3049e5, which teleports him to the
  nearest Respawn object and turns him as that object is turned.
* `GSFailure::update` 0x2e20dd does the same `Respawn` and `enterMode` after a death or an arrest. After a mission failure
  the living Player stays where he is and only `enterMode` runs.
* `FollowCamera::init` 0x333789 places the eye 450 cm behind his front, 150 cm above his position, and looks at 180 cm above
  the ground. Neither `init` nor `update` 0x333ab1 has a ray test. From the second frame on the eye keeps its height over
  the ground and does not move while he stands.
* A New Game has no block 4. He stands at the origin while script 94 and then script 17 show their scenes, and script 17
  puts him on his marker before the player gets the game.

At two of the eight Respawn objects, both in Santa Monica, the eye is inside the building behind him. The original sees
through its walls from there, because their materials cull back faces (SMaterial flag 0x200). The session drew every surface
from both sides, so the wall filled the screen. The fault was in the renderer, not in the camera (ACTOR_RENDERING.md, "Back-face
culling").

The original code (`Respawn`, `teleportTo`, the scene node's matrices, `enterMode`, `init` and 30 updates) ran under unicorn
for all eight objects. Position, front, camera offset, eye and target equal the session's to 0.01 cm.

## Limitations

- The oracle's libm results (`sinf`, `cosf`, `acosf`, `sin`, `cos`) are
  ucrtbase, like the native build. The device's bionic libm can differ by an
  ulp. Those values only feed rotations and pitch-limit comparisons.
- The LevelObject, Character and Vehicle inputs are scripted, not taken from
  a live original game. OG-148 confirmed the `Vehicle::Load` source of the
  +0x3a4..+0x3b4 ints (Vehicle.cpp) and derived +0x44/+0x50 from
  `Vehicle::_setYaw`; neither was executed.
- `processTouchRelease`'s target actions, `tappedTarget`'s screen ray
  (`retailVisibilityRayFromScreen`, checked by projection round trips, not by
  an original execution), the FPS HUD and control side effects, and
  `PhysicAttributes::GetHeight` are host calls. They were not executed.
- The production integration (OG-148) runs this component unchanged; its
  host answers are production state, not a live original game (see
  "Remaining and unbound"). The opening smoke frame's static draw list was
  re-checked against the original batch-grid code (VISIBILITY.md).
