# Original camera system (OG-126)

`retail_camera.h/.cpp` ports the original `CameraManager` and its cameras as a
renderer-independent component. `tests/retail_camera.cpp` replays fixtures from
an execution of the original code and compares the results bit for bit.
Production does not use the component yet: `city_view` and `vulkan.cpp` keep
their own camera. This file sets out the contract for wiring it in (below) and
lists where the production camera differs from the original.

## Original structure

`CameraManager::getInstance` 0x332539 builds the singleton with
`CameraManager(50.f, 8000.f, 0x3f5f66f3, NULL)`. The constructor sets up:

- one parentless Irrlicht camera node at (0,0,0), with target (0,0,100) and
  up vector (0,0,1);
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

## Production camera deviations

These are the differences from the original in the current `city_view.cpp` and
`vulkan.cpp`. They are the reason to integrate the component.

1. **On-foot follow pose.**
   - Production `followCamera` places the eye rigidly at
     `target + (−d·sin yaw, d·cos yaw, h)`, from `followCameraYaw`, d = 450 and
     h = 150, and targets the player's position.
   - The original look-at is 180 above the ground, not the player position.
     The eye height above the ground is kept from `init`. The eye only
     translates with the player along the Character's `cameraOffset` at
     exactly 450 horizontally. Its direction changes only through `init`,
     `goBehind`, drag and resync.
2. **Drag units and limits.**
   - Production `orbitCamera` treats `((dx/480)·60)·s` as **degrees**. The
     original applies the same rate as **radians** through `fromAngleAxis`, a
     factor of 57.3.
   - Production sums the drag of the frame. The original uses the last touch
     event's displacement.
   - Production limits the pitch with `(polar ≥ 45 || Δ > 0) &&
     (polar ≤ 40 || Δ < 0)`. The original polar angle from +Z must stay in
     **[45°, 80°]**: `(p ≥ 45 || step > 0) && (p ≤ 80 || step < 0)`.
   - Production lets the vehicle camera pitch (it changes `eyeHeight`). The
     original vehicle `updatePosition` only yaws.
   - Production never rewrites the Character camera offset after a drag. The
     original does, on every drag frame and on the release frame.
3. **Vehicle camera.**
   - Production `CityVehiclePose::updateCamera` uses `|speed|·0.036` km/h.
     The original uses `Vehicle::GetSpeed` (vt+0x58) directly.
   - Production measures the alignment from `rear·forward`. The original uses
     the dot between the camera facing `(0,0,1) × (vehicle − eye)` and the
     +0x50 axis, and takes the orbit sign from the +0x44 axis.
   - Production gates the orbit on the sign of the speed. The original gates
     it on `getVelDirec` 1 or 3.
   - Production applies `radians` to a turn already in degrees for its own
     rotation. The original `rotateXYBy` takes degrees.
   - The asset parser's mapping is unverified against `Vehicle::Load`:
     word152 setback (side), word100 eye height, word144 target height,
     word140 target forward, word164 minimum. Production also clamps the
     minimum to [1, setback] and converts the words to float; the original
     keeps the +0x3a4..+0x3b4 ints and has no clamp.
4. **Transitions.**
   - Production `CityCameraTransition` blends on double milliseconds of
     playback time towards a live, moving `followCamera()` pose. The original
     AnimatableType accumulates `progress += elapsed/duration` in float
     seconds, towards the frozen `init` pose of the new camera. The camera
     does not update until the transition ends, and a 0 s transition still
     costs one frame.
   - Production durations are 100 and 300 ms, which matches
     `enterCar`/`exitCar`. The original then calls `enter()`
     (`Vehicle::onCameraEnter`) once the transition ends. Production has no
     equivalent.
5. **Re-entering follow.** Every original `enterMode(0)` re-runs
   `FollowCamera::init`:
   - the eye goes 450 behind (or, with flags 1, in front of) `GetFront()`;
   - the eye goes to `owner.Z + 150`;
   - the look-at goes to the physics ground + 180;
   - `cameraOffset` is rewritten.

   Production keeps or sets `followCameraYaw` from the player or car yaw
   instead. These are the checkpoint loads, vehicle exit and mission
   CamDefault (`restoredFollow` blending into `followCamera(...)`).
6. **Shake.** Production multiplies `(remaining/1000)·step` with its own
   camera-local lrand48 stream. The original computes
   `(100·t/1000)·((lrand48 % 100)/100)`: different float rounding, from the
   global `lrand48` sequence shared with the rest of the game. Production also
   decrements the timer by the raw delta. The original adds `elapsed·−1000`,
   and does not advance the timer in release-only frames. The original applies
   the shake in every mode except scene; production applies it only to the
   follow pose. Explosion sets 1000 in both.
7. **FOV and up vector.**
   - Production always uses the fixed FOV of 50° and up (0,0,1).
   - The original FPS camera zooms between 6° and 50° (`setFOV`). The driving
     tilt rolls the up vector (`updateUpVector`, a rotation of (0,0,1) about
     the view direction). Neither exists in production.
8. **Missing cameras.**
   - Production has no LockCamera: the lock-on view at 300 behind and 80
     right, looking at the target +120.
   - It has no FPSCamera: the sniper or photo view, scroll, pinch zoom and
     the side effects.
   - It has no tap targeting through `getClickedTarget`.
9. **Cinematic shots.** Production samples authored moves
   (`CityCameraMove first→second`) for the opening and mission cinematics.
   The original only ever interpolates from the current camera's pose to the
   SceneCamera pose, over CamSet's `ms/1000`. The startup path's `from =
   previous target` agrees with the original: currentCamera is the previous
   SceneCamera, not the in-flight node. Opening and mission cameras built from
   authored pairs do not.
10. **Double tap.** Production recenters only in a vehicle, and only when
    `|speed| ≤ 0.001`. The original checks `getVelDirec() == 0`, also clears
    the lock target, and on foot clears the player target. Production compares
    `< 500` ms; the original compares unsigned `now − last ≤ 499`. Production
    does not reproduce the original's carried-over drag sums, which turn a
    later id −1 tap into a drag.

## Limitations

- The oracle's libm results (`sinf`, `cosf`, `acosf`, `sin`, `cos`) are
  ucrtbase, like the native build. The device's bionic libm can differ by an
  ulp. Those values only feed rotations and pitch-limit comparisons.
- The LevelObject, Character and Vehicle inputs are scripted, not taken from
  a live original game. The meaning of the vehicle's +0x44 and +0x50 axes, and
  the `Vehicle::Load` source of the +0x3a4..+0x3b4 ints, are not established
  here.
- `processTouchRelease`'s target actions, `tappedTarget`'s screen ray
  (`getRayFromScreenCoordinates`), the FPS HUD and control side effects, and
  `PhysicAttributes::GetHeight` are host calls. They were not executed.
- The production integration is not done (owned by the city_view work). The
  production deviations above were found by reading the code; none was run
  against the original.
