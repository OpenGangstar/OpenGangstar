# Original camera system (OG-126)

`retail_camera.h/.cpp` ports the original `CameraManager` and its cameras as a
renderer-independent component. `tests/retail_camera.cpp` replays fixtures from
an execution of the original code and compares the results bit for bit.
Since OG-148 the production camera is this component: one `RetailCameraManager`
per loaded world drives rendering, visibility and the player movement basis
(see "In the game"). This file sets out the contract, how
production meets it, and the limitations.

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
| CameraManager::tappedTarget | 0x332f95 | `ApplicationPlayInput::tappedTarget` (application_input.cpp) over `retailCameraClickedTarget` |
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

## In the game

The application owns one `RetailCameraManager`. `RetailWorldSession` binds it to the world ("World camera host part
(OG-202)", below), and `ApplicationPlayInput` (application_input.cpp) gives it the touches.

- **Load.** Before the first frame:
  - `setFarValue(9000)`;
  - `enterMode(0, player, 0, 0)`;
  - the touch input is on outside a cinematic.

  The load frame precedes the first GS3DStuff::update, so it does not update
  the camera.
- **Frame.** `CameraManager::update` runs in GS3DStuff::update after ScriptManager::update (rule 2).

- **Reading the camera.** Everything reads the node:
  - `cityCameraMatrix(node, aspect)` builds the Vulkan view-projection from
    `node.position`/`target`/`up` (with OnRegisterSceneNode's +0.5 X
    adjustment) and `node.fov`/`nearValue`/`farValue`;
  - `RetailVisibilityCamera` gets the same node fields;
  - the transparent sort eye and the spawn points use the node too.
- **Object queries.**

  - `GetFront`/`GetRight` are the negated placement matrix columns 1 and 0,
    and the scene Z axis is column 2.
  - `GetSpeed` is `|speed| / 100 / 1000 * 3600` (km/h, `GetSpeed` 0x307ba5).
  - +0x50/+0x44 are GetRight/GetFront of the unrolled heading:
    `Vehicle::_setYaw` rotates (−1,0,0) and (0,−1,0) by the body yaw.
  - +0x3a4..+0x3b4 are `Structs::Vehicle` +164/+152/+100/+144/+140. Vehicle.cpp
    `Load` confirms this mapping (cameraMinDistance, cameraSideDistance,
    cameraPositionHeight, cameraLookHeight, cameraLookAhead).
- **Callers.** The PlayerTest car interaction makes these camera calls:
  - `enterCar`: `enterMode(2, car, 0.1)` after the close-door clip;
  - case 6: `goToSide(left)`;
  - `_SetTarget(0, changeCamera)`: the mode-1 / flags240 rule;
  - `exitCar(true)`: `enterMode(0, player, 0.3)`;
  - case 9/16: `enterMode(0, player, 0, 1)`;
  - `setTouchScreenInputs`.

- **Script cameras.** CamSet runs:
  - `setSceneCamera(SceneCamera::Load(position, look-at words))`;
  - `enterMode(3, 0, ms/1000)`;
  - `setTouchScreenInputs(false)`.

  CamDefault runs:
  - `enterMode(2, car, 0.1)` for an occupied car, otherwise
    `enterMode(0, player, ms/1000)`;
  - `setTouchScreenInputs(true)`.

- **Input.** Every camera touch is a finger on the touch screen: the left mouse button, the right mouse button and the right
  stick (CONTROLS.md "Keyboard and gamepad"). `CHudManager::update` hands the first unclaimed finger to
  `processTouch`, and the manager classifies tap, double tap and drag with its own thresholds.
  - The double tap runs the original action:
    - in a car: Lock clear, and `enterMode(2, car, 0.3)` when
      `getVelDirec() == 0`;
    - on foot: `PlayerTest::_SetTarget(0, true)`.
  - The gamepad right-stick click is a double tap on the screen.
- **Movement basis.** `PlayerTest::move` takes
  player − `CameraManager::getPosition()`, or target − player while the
  player has a target. It moves along that forward
  and the screen right `cross(forward, +Z)`, the basis of the rendered camera.

  With a freshly initialized follow camera, that direction is the player's front.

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

The port is `ApplicationPlayInput::tap`, `doubleTap` and `tappedTarget` (application_input.cpp). It walks object list 0 of the
session's GameObjectManager with the live scene boxes, and builds the ray from the last drawn camera's frustum. A tap in the
frame that ends the load hits nothing.

Script 27's allies (+4 0x240) cannot be tapped, as in the original.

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
  cinematic.

The port runs these original parts: the touch screen, `retailHudRouteTouches` and `RetailControlCameraReceiver`
(CONTROLS.md). `tests/win32_input.cpp` checks the window input.

### What a tap can hit

The original's non-primary pass (`getClickedTarget(ray,
false)`, 0x33307a) takes any list-0 object with +4 bit 2, a scene node,
`isDead` false and a skin mesh. `LevelObject::isDead` 0x2f74f5 returns
true and `LevelObject::getSkinMesh` 0x2f74f9 returns NULL, so only
Characters and Vehicles can be hit. `Vehicle::getSkinMesh` 0x307b19
returns +0x144 (the skin, +324) and `Vehicle::isDead` 0x307b71 tests
health (+0x398) ≤ 0. All 44 vehicle metatypes carry +4 0x244 (bit 2
set), so on foot a tap on a car locks it.

`PlayerTest::initDriving` 0x301911 stores +312 (the car in
proximity) into +368 just before `goBehind(+368)` (OG-174), so the object is the car being entered.

The original has no 3D listener: `SoundManager::setListenerPos` 0x352841 is `bx lr` (OG-199).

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
- **Managers without the attributes.** A manager with nothing bound holds the SetIsOnGround tail of
  `RetailFollowCamera::init` in `groundTailPending` instead of running it.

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
owners are world objects. They run through `RetailWorldCamera`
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

## Camera placement at the start (OG-400)

The opening smoke's camera at update 36, (-50752.6, -32711.9, 1002.01), about 60 km from the actors, is the
original's opening-cinematic camera. The test rigs' (0, 450, 150) is the follow camera on a Player that nothing has
placed yet.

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
- The actors the smoke camera culls (x > -3100: pooled pickups and an unplaced pthug) are far from the cinematic's
  city view, so culling them is the original's behaviour (SCENE_MANAGER.md, OG-396 review; OG-405 runs the original
  isCulled on the smoke's own rows).
- **Load step 4's camera.** No CameraManager camera exists before load step 5, so the compile drawAll's +0x230 is
  (0, 0, 0). See SCENE_MANAGER.md "The compile drawAll's light registrations". With OG-400 the session boundary makes
  the camera active in `addCameraNode` (load step 5's addCameraSceneNode 0x218a45, setActiveCamera at 0x218a9a)
  rather than at construction.

## Script scenes and the car exit (OG-680)

**The scenes.** `cinematic_cameras_test --assets` takes the
CamSets of every script from the Script VM decoder, with their transitions, and the positions and
look-at words from the SceneCamera records. It then runs `RetailCameraManager` over every scene. Every frame lies on the
straight line between the two script cameras, with
the CameraManager's own projection (50 degrees, 50 to 9000 cm).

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
the car. There a wall can stand closer than that.

**The car exit.** `PlayerTest::stopDriving` 0x304701 puts the player in the seat
(`positionInVehicle` 0x2f4a79) and turns him to the car before `updateCarInteraction` case 6 calls
`_SetTarget(0, true)`, which enters the follow camera over 0.3 s. `FollowCamera::init` fixes the transition's end from
the player's position at that moment. `retailStealOccupiedCar` (tests/world_session.cpp) checks it in the session.

The jump-out (`updateCarInteraction` case 9) and the pull-out (case 14) leave the seat before their camera call, so
the camera reads the player's pose there: the door dummy, or the seat. The jump-out enters the follow camera twice in one
frame (`_SetTarget` and `exitCar`). The second entry starts where the first one ends, so the view cuts at once; that is
the original's.

When the exit clip ends the player stays where the clip's root motion brought him.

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
  host answers are production state, not a live original game. The opening smoke frame's static draw list was
  re-checked against the original batch-grid code (VISIBILITY.md).
