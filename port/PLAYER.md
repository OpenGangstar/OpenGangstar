# Canonical Player (OG-158)

Status: **implemented and original-verified for the listed functions**, in
`retail_player_object.h/.cpp` with `tests/retail_player_object.cpp`
(fixture `tests/retail_player_object_original.inc`). `RetailPlayerObject` derives from the
OG-111 `RetailCharacter` and ports PlayerTest (`src/game/ai/PlayerTest.cpp`, every function
`matched` in `config/functions.tsv`). It composes the existing verified components and copies
none of them. Callees that are not ported are required `RetailPlayerObjectHost` methods naming
their original addresses; none has a default.

## Composition (one physical object, no second copy of any state)

| Original state or callee | Native owner |
| --- | --- |
| Character base (+4): flags240, animation clock, health, target, collisions, PhysicAttributes, scene | `RetailCharacter` (OG-111) |
| +372 car state, +324 door, +376/+377, +356, the car functions (updateCarInteraction, switchAnim, stopDriving, finishedStopDriving, initDriving, startDriving, onTargetReached) | the one `RetailPlayer` (OG-140), its Character words (`flags240`, current/next animation, animation speed, Character +256) **bound by reference** to the Character's own `RetailDirectPlayerState` and exit-pending byte (`RetailPlayerCharacterWords`) |
| switchAnim cases 54/58/63/96 and 190/193/198/204/207/212 | `RetailPlayerCombatCases`, bound by the Player (a standalone `RetailPlayer` keeps the OG-140 behaviour) |
| +312 / +368 | the Player's `RetailPlayerScriptState` (the Script VM's `player` hook borrows it) |
| walkToLocation 0x301535 / runToLocation 0x3014ed | the one `RetailDirectPlayerController` (OG-018) over the same `RetailDirectPlayerState` |
| getWeapon 0x301745 (`WeaponManager::getCurrentWeapon`), isWeaponUsableFromVehicle, Weapon::show/hide | the application `RetailWeaponManager` (OG-153) and its `RetailWeaponState`s |
| +0x1a0 rich, +0x1a4 cash, +0x1f8 weapon-switch lock | `RetailPlayerWeaponState` (OG-153) |
| +428 context | the application word that `RetailWeaponAmmo` borrows (`RetailPlayerWorld::context`) |
| Character +0x38 facing, +0x50 cameraOffset, +0x44/+0x48, +0xa0 shadowBaseHeight | Player members (`facing`, `cameraOffset`, `floor`); +0x44/+0x48 are the clock's `cachedRoot[0]` / `[1]`, which `root68` / `root72` name (OG-643) |
| Update's floor statements (GetPosition, GetHeight(GetPosition(), 0, false), setPosition, updateAbsolutePosition) | `updateRetailActorFloor` (ACTOR_FLOOR.md) |
| UpdateSceneNode's Character::updatePosition 0x2f42cd | `updateRetailActorPosition` (ACTOR_POSITION.md) |
| quaternion set(0,0,z) 0x2185c9, operator* 0x24eb35, operator*(vector) 0x251d99, vector normalize 0x20a2d1, rotationFromTo 0x2f03a1 | `retailSceneYawQuaternion`, `retailActorQuaternionMultiply`, `retailVehicleRotate`, `retailSceneNormalizeVector`, `retailSceneRotationFromTo` |

The Character vehicle field (+188) of the Player is the OG-140 store (`carState().vehicle`).
PlayerTest overrides `getVehicle`/`setVehicle`, and the Player overrides `clean` to clear the
field, which is Character::clean's direct +188 store. A Vehicle object is resolved through
`RetailPlayerObjectHost::vehicleObject` / `vehicleWord`.

OG-255: +188, +312 (`nearVehicle`), +316 (`lastUsedVehicle`), +368 (`moveToTarget`), the Vehicle
driver word and GS3DStuff::s_vehicle hold a `RetailPlayerObjectWord` (retail_player_object_word.h),
not a name. The original stores the Vehicle* itself (PlayerTest::getVehicle 0x301231 returns
[this+0xc0]; setLastUsedVehicle 0x301ebd stores [r4,#0x13c]; setVehicle 0x301f01 compares +316 with
the new Vehicle before the retype), and SpawnGameObject 0x315a15 deletes a spawned object's name, so a
name store could not hold a traffic car. The production Player issues the words
(`RetailPlayerObject::objectWords()`: one word per live object, by its shared ownership; a word whose
object died throws, the empty word is NULL). The K05 / K06 / K07 parts resolve a word through the
Player (`RetailWorldPlayerFrame::vehicle`); the Script VM's name-keyed rows map a name to a word
through `RetailTravelHooks::playerObjectWord`.

## Ported functions

* **PlayerTest(b2World*) 0x303701**: the field defaults (cash 10000, context -1, contexts and
  photo targets empty), the movement mode 1, `currentAnimation = 999999`, `unknown332 = 0`,
  `new PhysicAttributes(1, 0)` (host producer), `_SetTarget(0, false)`, the body (zero position,
  circle radius 0.5, density 1, friction 0.3, filter category 2 / mask 0xffff / group index + 1,
  `SetMassFromShapes`, then `SetMass` with mass 0.01 and the computed inertia and centre), the
  world, `unknown388 = getRealTime()`, health and max 300, flags4 = 3, objectType = 254,
  `s_type[254] = 8`, `Factions::init`.
* **switchContext 0x301a75**: the early return, `freezeRunningScripts(0, old context)`, the
  store, `unlockFrozenScripts`, the scene position/rotation save, `resetWantedLevel`, the
  first-time context scene (`constructScene` of `./char_pthug.bdae` / `./char_pthug_jail.bdae`,
  `bindAnimation("Bip01-node")`, the material/colour/culling/CleanNode block, root `addChild`)
  or the kept one, the rotation/position restore, the body user data, facing = GetFront,
  `setAnimation(165)`, `resetCollisions`, the HUD weapon/cash, sky, map, retro effect, and the
  save when asked and the old context is not -1.
* **Update 0x304ec9**, in exact order: the turn completion, `now`, CheckDestination or the
  cinematic copy, death water, the death branch (die, lrand48 % 2 sound 138/127) and the wanted
  level, angular velocity 0, the hidden-mesh branch or: checkForWeaponReload, the scripted
  destination (turnToward, root motion, arrival: Stop, startTurn(8)), `unknown336`, the four
  movement keys (`move`), the locked-target block, the +368 move-to block, the +372 car dispatch,
  scene/shadow visibility, `updateAnim`, the floor, the idle 164 fallback, the exit-pending
  collision reset, `unknown332`; then `CControlManager::update`, the vehicle speed or SetSpeed,
  the shop proximity HUD, `unknown388 = now`.
* **move 0x3026b9**: the complete original state machine. The interruptible test, the car states
  14/15, the water clamp, the animation speed for walk (`m*0.3 .. m*2.5`) and run
  (`m*0.75000006 .. m*1.25`). Locked target: the yaw toward the target, the walk/run transitions
  and steady clips (forward 200/180/202 and 0/179/188, backward 150/154/155 and 156/173/148/149
  with the rocket variants), `unknown308` (+100 up to 200 walking, 625 running), the strafe or
  front+strafe facing. Free movement: the camera (or target) direction, the side vector, the
  heading `quaternion(0,0,direction) * LevelObject::GetFront()`, the three turn arms (> 0.1,
  < -0.1, `dot * -700 * magnitude * unknown336`), the scene yaw, the transitions **179 with
  flags 0x204** (or 0 from walk) and **200 with 0x202** (or 180 from idle), the steady **188 /
  202** only while bit 0x200 is clear, `unknown308`, the camera offset and the facing.
* **updateAnim 0x303fe9**: `Character::updateAnimation` (host) and switchAnim on its end, then the
  cliff push (`velocity += PhysicInfo normal xy * 5`).
* **UpdateSceneNode 0x302685**: isFacingTarget 0x3025cd when there is a target, then
  updatePosition(GetRotation()).
* Also: setAnim 0x3018d1, playCurAnimFromStart (resetAnimation), stopMoving 0x3019c9, SetSpeed
  0x301f69, hideMesh / showMesh, onTargetCancelled 0x301569, getAmbientSound 0x300e0d, Stop
  0x301a3d, setVehicle 0x301f01 with setLastUsedVehicle, getVehicle 0x301231, applyDamage
  0x30142d, walk/runToLocation, getWeapon, startDriving / stopDriving entry points, and the
  switchAnim combat/idle cases.
* **teleportTo 0x304895 (OG-179)**: `RetailPlayerObject::teleportTo` runs the OG-140
  `RetailPlayer::teleportTo` over this Player. From a seat (flag 0x400 and `getVehicle`):
  `stopDriving(MovingOut, true)`, `getVehicle()->Stop()` (getVehicle answers null in a cinematic
  once stopDriving has hidden the car, so the Stop is skipped there), `setAnimation(165)`,
  +324 = 0, `exitCar(!isInCinematic)`, `Weapon::show`, `setVehicle(0)`. Then, also on foot:
  +372 = 0, `setNextAnimation(165)` (Character 0x2f1f35, not while flags240 & 0x800),
  `GS3DStuff::s_vehicle = 0`, **ResetPlayerTest 0x3013bd** (facing = GetFront, camera offset
  (0,1,0), `setAnimation(165)`, `resetCollisions`), `CHudManager::walking`, the scene node
  rotation and `SetPosition` from the target, and `PhysicAttributes::Init(GetMatID, GetTriID,
  GetPosition())`. The Player answers facing, camera offset, scene rotation, SetPosition and
  GetPosition itself; `s_vehicle`, the HUD and `PhysicAttributes::Init` are host methods. The
  target is a `RetailPlayerTeleportTarget`: its four reads, which for a Transformation (the
  script targets) are its rotation and position fields and its authored GetMatID / GetTriID. A car hidden by
  the seated branch (+376 = 0) is released by the next Update (`finishedStopDriving`).

## Stores and readers (SCRIPT_VM.md, SAVES.md)

* +312 / +368: `scriptState()` (the Script VM's `RetailPlayerScriptState`). The new readers are
  Update's move-to block (+368, +312) and the car dispatch; the old ones are OG-140's.
* +372, +376, +377, +324: `carState()`.
* Save block 1 (cash +0x1a4) and the weapon words: `weaponState()`; block 12 (context +0x1ac):
  `context()` / `switchContext`; block 17 (armor +0x1fc): `contextArmor`; block 14 (+0x17f):
  `flag383`; block 4: the Character position.

## Required interfaces (no defaults)

`RetailPlayerObjectHost` (derives the OG-140 `RetailPlayerHost`, whose world methods it keeps;
the Player answers that interface's self calls itself): timer, wanted level, controls update,
shop HUD, camera position, `Character::updateAnimation` 0x2f3489, the root bone position (+168),
EvNPCVehicle, Vehicle isDead / Stop / applyDamage, `PlayerTest::moveTo` 0x302361,
`onObjectKilled` 0x304c05, `_SetTarget` 0x301261, `orientTowards` 0x302241, `exitSniping`,
`recordDamage`, the setVehicle spawn-type bookkeeping and `rent(false)`, the PhysicAttributes
producer, `Factions::init`, the switchContext callees (scripts, wanted reset, constructScene,
bindAnimation, scene preparation, body user data, HUD, sky, map, retro effect, SampleAndSave),
`Character::switchCombatAnimation` 0x2f517d and `Character::ready` 0x2f26ad (OG-143 free
functions over the Player's combat view in production). `RetailPlayerObserver` is an optional
observer of the natively ported callees (no behaviour).

## Evidence (original execution)

`port/build/reviews/OG-158/tools/og158_player.py` (cases `og158_cases.py`) executes the ORIGINAL
PlayerTest Update, move, updateAnim, setAnim, playCurAnimFromStart, SetSpeed, getVehicle,
getWeapon, switchAnim, updateCarInteraction, finishedStopDriving, startDriving (the tail of the
recorded CControlManager::enterCar), setVehicle / setLastUsedVehicle, stopMoving, hideMesh,
showMesh, getAmbientSound, UpdateSceneNode, isFacingTarget, with the real Character
setAnimation (and canAnimationBeInterrupted, setNextAnimation), getSpecificAnimation,
isCurrentAnimation, isInHitByCarAnimation, resetAnimation, isDead, setVehicle,
updatePosition, the real LevelObject GetPosition / GetRotation / GetRight / GetFront /
SetPosition / SetRotation, the real Weapon getters, the real CTimelineController getters
through `Character::s_timelineController`, the real Irrlicht quaternion / vector helpers and
**real `irr::scene::CEmptySceneNode` objects** for the scene node, its shadow and their root
(ISceneNode setRotation / setPosition / updateAbsolutePosition / getAbsoluteTransformation /
isVisible / setVisible / addChild). Every other callee is a listed endpoint; any other PC fails
the run. Stated endpoint effects: `Character::CheckDestination` stores adjusted = destination
and reachable = 1 (what the native empty world answers); `CControlManager::enterCar` continues
into the real startDriving; `Character::updateAnimation` returns the scripted end flag.

The fixture holds numeric data only: per case 22 int32 parameters, the lrand48 values, the
frames `{time, keys, animation end, cinematic, stopMoving, UpdateSceneNode}`, the line count and
the FNV-1a 64 digest of the projected original lines (the ordered endpoint calls and, after
every frame, a state line with flags240, the whole animation clock, unknown308/332/336/357/388,
speed, facing, camera offset, the root bone words, the adjusted destination, health,
shadowBaseHeight, +372/+376/+256, the body velocities, the scene rotation, position and
absolute matrix bits, the scene/shadow visibility and the shadow rotation/position).

| Family | Cases | Frames |
| --- | ---: | ---: |
| idle to run (179 with 0x204, its end clears 0x200, steady 188), release | 1 | 8 |
| turns while running (keys right/back/left, combined keys) | 1 | 7 |
| run to walk (water clamp: 200 with 0x202, steady 202), walk from idle (180) | 2 | 10 |
| armed: two-handed (166/167/189), rocket (169/170/192, backward key), one-handed | 3 | 13 |
| cinematic CheckDestination bypass, non-interruptible animation, death water, death, exit-pending reset | 5 | 11 |
| stopMoving from run (198) and fast from walk (212), their switchAnim idle case | 2 | 7 |
| UpdateSceneNode after Update | 1 | 3 |
| in car: +372 = 5 (enterCar into the real startDriving, setVehicle bookkeeping, setDriver, the weapon test), seated hidden-mesh frames | 1 | 4 |
| exit: animation 13 ends (switchAnim case 13, scene-up alignment, idle), MovingOut (finishedStopDriving), on foot | 1 | 4 |
| **Total** | **17** | **67 frames, 880 lines** |

`retail_player_object_test` (CTest `retail_player_object`) replays every case natively and
matches every digest. Native-only checks (source order, not original execution) cover the
constructor's host calls, words and body, switchContext's first-time scene for both contexts,
the kept-scene path, the same-context return and the save rule, and applyDamage's armor. A mutation (the run transition's 0x204 to 0x206 and the turn constant
-700 to -701) failed 10 of the 17 cases.

## Production binding (OG-151; not done here)

* Ownership: one application `RetailPlayerObject` (shared_ptr, never in a GameObjectList),
  created at world-load step 9 by `retailWorldLoadCreatePlayer` with the session's
  `RetailPlayerWorld`: the session `RetailCharacterWorld` (the same one the NPCs use),
  `RetailPlayerGlobals` (cliff/water constants from LoadArrays), the application
  `RetailWeaponManager`, the context word that `RetailWeaponAmmo` borrows, and the player's
  `RetailPhysicsOwnerState` (the contact filter's genuine player). `RetailCharacterHost::player()`
  must answer this object from the constructor on (`s_player = this`).
* Step 9 host: `createPlayer` = `retailWorldLoadCreatePlayer(player, world, s_world)`;
  `initWeaponManager` = `RetailWeaponManager::init`; `setWeaponManagerPlayer` =
  `setPlayer(player)`; `followPlayerOnMinimap`; `switchPlayerContext0` =
  `player->switchContext(0, false)`, whose `bindContextAnimation` is the
  `RetailActorAnimationBinding` over `RetailActorAnimationHost(scene, graph, animationGlobals)`
  (it retains `s_timelineController`, WORLD_LOAD.md).
* `RetailWeaponObjects::createWeapon` (WeaponManager::createWeapon / init, NPC SetWeapon's
  createWeapon(0) "Fists") = `RetailWeaponGameObjects` over the GOM, whose factory
  `createWeapon` is `retailCreateWeaponObject` (OG-153).
* Frame (GS3DStuff::update order): `player->update()`, then (after the world step)
  `updateSceneNode()`. Input: the four movement keys (`movementKeys`), the enter press
  (`carState().initDriving`), the exit press (`stopDriving(6, ...)`); `enterCar` must call
  `startDriving()`.
* `RetailPlayerObjectHost::updateAnimation` is the bound animator's advance
  (`RetailActorAnimationBinding::advance` and its root-motion step through the controller's
  `applyAnimationStep`); `rootBonePosition` the binding's root bone local translation.

## Native adaptations (checked)

* Original NULL dereferences (no scene, shadow, body, PhysicAttributes, weapon, vehicle) throw
  `RetailPlayerNullDereference`. A context outside 0..1 throws where the original indexes the
  two-entry arrays.
* The body is `RetailActorPhysics::initialize` (category 2 for the genuine player) followed by
  `AllowSleeping(true)` and the ctor's `SetMass`: the same final body. Its user data is the
  native collision metadata from creation; the original's switchContext `Box2DUserInfo` is the
  host's `bindBodyUserData`.
* `Character::setAnimation` compares the stored frame count (end - start); a clock no accept
  wrote (the ctor's 999999 over the cleared interval) has 0, as in the original. The shared
  guard (`retail_animation.cpp`) previously threw an interval error there.
* Stop 0x301a3d is one sequence on foot and with a vehicle (OG-643): Character::Stop (`retailCharacterStop`),
  `vehicleStop` when there is a vehicle, the body clear and `_SetTarget(0, false)`. The composed controller's own
  Stop is not used.

### teleportTo (OG-179)

`port/build/reviews/OG-179/tools/og179_oracle.py` executes the original teleportTo 0x304895 under
unicorn on the OG-140 PlayerTest world, with the original stopDriving 0x304701, ResetPlayerTest
0x3013bd, PlayerTest::getVehicle 0x301231 (and its non-virtual thunk), Character::setNextAnimation
0x2f1f35 and Character::setCameraOffset 0x2f1771 running too. `og179_cases.py` writes 30 cases
(on foot from several +372 states and flags 0x800 / 0x1000; seated in and out of a cinematic, with
and without skipped blocking commands, moving and stopped, with the car hidden in a cinematic;
other targets) into `port/tests/retail_player.cpp` (`teleportCases`). The projection drops the
natively ported getVehicle / setNextAnimation entries (their callees and stores stay compared)
and the target's own reads (the `RetailPlayerTeleportTarget` fields). The RetailPlayerObject
binding is checked natively (`og179Checks`, tests/retail_player_object.cpp).

## Not ported (remaining boundaries)

OG-276 ports `PlayerTest::attack` 0x305a1d, `snipe` 0x30577d, `photo` 0x303079, `acquireTarget`
0x3035d1, `getAttackableTarget` 0x303315, `shoot` 0x303b6d (Character::shoot, then EvPlayer 2),
`Vehicle::shoot` 0x310909 and `Character::goToVehicle` 0x2f2ed9 on the Player
(world_host_player_attack.cpp, world_host_script_npcs.cpp; oracle replay in
tests/world_host_player_attack.cpp).

The host methods above, and: _SetTarget / toggleLock / orientTowards / moveTo / onObjectKilled /
Respawn / debug / the destructor's context-node removal, Character::updateAnimation,
and the self operations OG-140 left to its host (positionInVehicle, moveToDoor,
syncBodyToPosition, faceAwayFromVehicleRight, rotateSceneToVehicle, copyVehiclePhysicInfo).
switchContext and the turn completion / scripted destination / locked target / +368 branches of
Update are ported but not executed in the original comparison (their callees are host methods);
the world-load comparison executes the real constructor (WORLD_LOAD.md, OG-158).

OG-318: the K07 host part (world_host_player_script.cpp) now runs Character::positionInVehicle
0x2f4a79 on the Player (oracle: tests/world_host_player_script_seat.inc, 240 original cases),
the Vehicle field reads of vehicleFields (0x307e15 / 0x307e1d / 0x307e25 / 0x307e79, +0x2b8,
+308 / +312 / +1006) and ScriptManager::playerDrives 0x33d141 (RetailScriptManager::playerDrives;
RetailWorldPlayerScript binds it in the session). PlayerTest::justStoleCar 0x301759 is ported there too.

## OG-760: how the Player leaves a car

The Character transitions of COMBAT.md (hijacked 0x2f64b9, exitVehicle 0x2f6001, throwOutDriver 0x2f4cf9,
getInVehicle 0x2f390d, closeVehicleDoorFromInside 0x2f1921) never run with the Player as `this`. Every call of them
leads back to NPC::Update 0x2ffe0d: through NPC::switchAnim 0x2fd995 (called at 0x3005a2), Character::switchAnimation
0x2f6af1 (0x2fd99a) and switchMoveAnimation 0x2f661d (0x2f6b1c), or through Character::enterVehicle 0x2f50c9
(0x30071a, 0x300970). NPC::Update is only in the vtable of NPC. So `RetailWorldPlayerCombat` refuses the five calls.

The Player gets in through PlayerTest::startDriving (after updateCarInteraction 0x30406d or CControlManager::enterCar
0x32d3ac) and gets out through PlayerTest::stopDriving 0x304701. Each of its callers has its place in the session:

| Caller in the original | When | Port | Test |
| --- | --- | --- | --- |
| Character::throwOutDriver 0x2f4d6e, with the NPC as `this` | an NPC (gang member, policeman) pulls the Player out | retail_character_vehicle.cpp, world_host_npc_combat_binding.cpp | retail_character_vehicle (original cases "throwOutDriver") |
| CDrivingControlHandler::onEvent 0x32dd2a, 0x32e190, 0x32e216 | the exit button | retail_controls.cpp, world_host_controls_foot.cpp | world_host_controls_drive (original cases), world_host_controls_foot |
| PlayerTest::teleportTo 0x304968 | teleport, respawn after death or arrest | retail_player.cpp | retail_player (original cases of teleportTo) |
| Vehicle::disable 0x3110fc | the car is disabled by a script or an explosion | world_host_script_objects.cpp, world_host_vehicle_physics.cpp | retail_vehicle, world_host_script_objects (original cases) |
| ~Vehicle 0x311454, 0x311696 | the car is destroyed | world_host_vehicle_physics.cpp | world_host_player_vehicle |
| Script::executeCommand 0x33bfaa, 0x33c78a | ActorGetOut (39): while blocking commands are skipped, otherwise | world_host_script_player.cpp | retail_script_get_out |
| Script::executeCommand 0x33cb10 | the end of a checkpoint (64, 105) while the Player gets out | world_host_script_player.cpp | retail_script_vm (OG-708) |
| ScriptManager::moveObject 0x33f1d6 | a script moves the Player | world_host_script_flow.cpp | retail_player (OG-635) |

## OG-700: a Player who dies on the way into a car (deviation)

The failure screen follows +0xf0 bit 0x4000 (dead), which ScriptManager::updateScripts tests. `Character::die` 0x2f2d95
sets it at once for a seated Player; on foot it sets 0x2000 (dying) and starts the death clip 86 / 175, and only the end of
that clip (`Character::switchCombatAnimation` 0x2f517d) turns 0x2000 into 0x4000. No statement on the way into a car asks
for either bit: not the move-to block 0x3052c8..0x305354, not onTargetReached 0x3017b0, not updateCarInteraction 0x30406c.

So in the original a Player killed on the walk to a door still arrives. updateCarInteraction case 1 plays the door clip 22 or
23, which `Character::setAnimation` 0x2f1d91 puts behind the uninterruptible death clip as the next animation (+0xf8).
`PlayerTest::switchAnim` 0x303bce takes a next animation before it asks switchCombatAnimation, so the end of the death clip is
lost. He opens the door, sits down and stays there with health 0 and no failure. The original instructions, executed under
unicorn, do the same (port/build/reviews/OG-700/arm/og700_oracle.txt).

The port does not reproduce this. Two rules end in the normal death and failure:

* `RetailPlayer::switchAnim`: while 0x2000 is set and the current clip is 86 or 175, the next animation is dropped.
* `RetailPlayerObject::update`: a Player with 0x2000 and health 0 whose death clip cannot end any more gets 0x4000. The clip is
  gone (replaced by setAnimation(-1) or in a cinematic, or overwritten while it waited), or the mesh is hidden (0x800), and
  updateAnim does not run.

One case of the original comparison (tests/retail_player_update.cpp, case 6) is such a Player on the idle clip; the test takes
the deviation back before it compares the digest.

## OG-701: the control lock of a hit by a car (deviation)

`ContactListener::Add` 0x320c64 locks the controls when a car hits the Player, and `Character::hitByCar` 0x2f6299 plays one of
the clips 17..21. Its end leads to -1, PlayerTest::Update plays the get-up 164, and the end of 164 (switchCombatAnimation
0x2f5542..0x2f555e) is the only unlock.

The hit clip waits as the next animation when it meets an uninterruptible clip, for example the get-up after a jump out of a
moving car. `PlayerTest::switchAnim` 0x303bd2 starts every next animation as a loop, and `Character::setAnimation` lets any
clip replace a loop. When the Player was already walking to a car, `PlayerTest::moveTo` plays 188 in the following frame. No
get-up follows, and the controls stay locked. In the original (og700_oracle.txt, part B) only the car can release them: when
the walk ends in the seat, updateCarInteraction case 5 unlocks at 0x304288. When the walk is cancelled (onTargetCancelled
0x301568 has no unlock) or never arrives, they stay locked for good, because a second hit needs +0xc8 to be free.

The port releases the lock: `RetailPlayerObject::hitLockHeld`, not an original word, is set with +384 and cleared with it.
`releaseLostHitLock` runs the four statements of the get-up's end as soon as neither the current nor the next clip is 17..21 or
164, so already during such a walk, as on any other walk to a car. It waits while a car interaction (+372) or a cinematic holds the same lock, and leaves a dead Player to the failure.

A car interaction holds the same lock, and some can never end: the car was disabled (`Vehicle::disable` 0x311082 clears +312, for
example when `Script::rewind` takes the script's car after a failure), its driver left before case 12, or a cutscene replaced
the clip whose end is the next step. The original then dereferences NULL or stays in +372. `endLostCarInteraction` runs before the
+372 dispatch and ends such an interaction with finishedStopDriving 0x301df9 and its unlock. For a dying Player it only clears
+372, and in a cinematic the unlock stays with `ScriptManager::setState(0)`. After a cutscene, the car he stood at is mobilized
(case 1 immobilized it), so its driver goes on.

A car disabled in a cinematic while the Player is getting out of it stays in +192 and in the MiniMap's +0x44: `Vehicle::disable`
0x310fd6 asks `PlayerTest::getVehicle` 0x301231, which answers NULL there. The next reader of its position goes through a NULL
scene node. `RetailWorldSession::releaseGoneVehicle` lets both words go.

The driver whom the Player throws out stays in Vehicle +696 until the Player sits there himself (case 5's `Vehicle::setDriver`).
If the interaction ends earlier (a checkpoint's Stop or a cutscene took the clip, or the Player died), the car would keep a driver
who has left it, and the next theft would dereference his NULL +188 (`Vehicle::initializeDriver` 0x30a8de, `positionInVehicle`
0x2f4a79; found by the OG-708 soak, seed 7009). `releaseThrownDriver` takes him out, as `Character::throwOutDriver` 0x2f4dca does.

## OG-706: a lock without a target (deviation)

`LevelObject::disable` 0x316e81 clears the Player's target with the raw store (vt+0xdc, `Character::SetTarget` 0x2f147d) and the
Lock's, but not targetLocked +0x162. Only the constructor and `_SetTarget` 0x301261 store +0x162. `NPC::disable` 0x2fecbe calls
`_SetTarget(NULL, true)` for its own target, but compares after the clearing, so never. `PlayerTest::Update` skips its lock block
without a target (0x3051f4), the lock camera stays, and the next armed attack dereferences NULL (`isFacingTarget` 0x3025dc;
executed under unicorn, `build/reviews/OG-706/arm/og706_oracle.txt`). With fists the lock and its camera stay until the lock
button, a tap or a new target.

The port releases such a lock with `setPlayerTarget(nullptr, false)`: in `RetailPlayerObject::update` before the lock block, and in
`retailPlayerAttackArmed` before isFacingTarget, for a target that vanished later in the same frame. That attack then shoots
without a target. The camera leaves mode 1 (the lock's) only.

`OPENGANGSTAR_CONTROL_WATCH=<frames>` is a diagnostic for automated runs, off without the variable. The retail session prints one
line to stderr when, for that many frames in a row and with no cinematic, menu, tutorial or failure up, the controls are locked,
a car interaction does not end, or the Player has health 0 (`RetailWorldSession::ControlWatch`).

## OG-721: a turn that ends in a scripted walk (deviation)

ActorWalkTo 0x33b37c and ActorRunTo 0x33b1e4 (commands 25 and 26) do not end a turn that `Character::startTurn` 0x2f1781 began.
`PlayerTest::Update` goes on turning the Player, and when the heading is within 8.1 degrees of the direction it selects the idle 165
and ends the turn
(0x305460..0x30547c), whatever he does. If that happens in a scripted walk, the idle replaces the walk clip and its root motion.
The Player stands with flags240 0x8002, and WaitForStop (5) waits for ever. Executed under unicorn
(`build/reviews/OG-720/arm/og721_oracle.py`): with a turn on at the start of the walk, the original hangs when the way to the
marker is within 8.1 degrees of the direction the marker gives, and walks on otherwise.

Play can reach it. MoveTo (24) of a Player who stands within 10 cm of the target starts a turn of up to 23 updates instead of
moving him. In script 65 the target is the checkpoint that starts the scene, and the walk follows 500 ms later in nearly the
marker's direction; in script 27 (commands 43 and 44) the walk follows at once. Both need the Player within 10 cm of one point, so it is rare.

The port does not end the turn while a scripted walk runs (0x8000 with 0xfe in the low byte). The walk keeps its clip, and the turn
ends after the arrival, which starts one towards the marker's direction in any case.

`Character::Update` 0x2f405d has the same statement for NPCs (0x2f4232..0x2f425e), and commands 25 and 26 for an NPC hang the same way:
he stands in clip 165 with +356 bit 1 or 2 set, never arrives, and WaitForStop waits for ever
(`build/reviews/OG-720/review/arm/og721n_oracle.py`). `NPC::Update` 0x2ffe0d starts a turn at each arrival (0x30087c), at the moment
WaitForStop ends, so two walks in a row are enough if the second goes nearly in the direction of the first marker. `RetailNpc`
therefore keeps the turn on while he walks or runs to a location (`turnWaitsForWalk`). An NPC on a path (bit 4) is left as in the original:
the idle sends him to his next point (0x30029a).
No script reaches it at the usual frame rate (`build/reviews/OG-720/review/logs/geo721n.log`, 340 walks). Three depend on the frame rate, because the turn counts updates and
the wait before the walk counts time: script 66 (command 36, then WaitForStop 39: 90 degrees, 12 updates in 800 ms), script 63 (177: 12 in
500 ms) and script 51 (116: 17 in 800 ms, 122: 10 in 500 ms). Below 15 to 24 frames per second, or with a stall in that wait, the turn is still on.

Tests: tests/retail_player_update.cpp (`turnInWalkChecks`), tests/retail_npc.cpp (`turnInWalk`).

## OG-713: a car whose door is open

updateCarInteraction case 1 goes to +372 2 with `Vehicle::openDoor` at a closed door, and straight to 3 at a door that is not
closed. switchAnim tests the driver only at the end of the open clip, so 12 (pull the driver out) follows 2 and never 1. Executed
under unicorn for both sides, each door state and each driver (`build/reviews/OG-720/arm/og713_oracle.py`):

| Door | Driver inside | Driver none, or out before the clip ends |
| --- | --- | --- |
| closed | 1, 2, 12 | 1, 2, 3 |
| opening or open | 1, 3 | 1, 3 |

At an open door the Player therefore sits down although a driver is inside. That is the original, and both modes do it. The retail
session reads the Vehicle's door words +1002 and +1003. CityRender took the door as closed before the entry and went to 2 and 12.

Test: tests/retail_player.cpp (`testEntryByDoorAndDriver`).

## One animation body for both players (OG-643)

`RetailPlayerObject::move` was a second body of PlayerTest::move 0x3026b9. It now builds a `RetailPlayerMoveHost`
(`RetailPlayerObject::MoveHost`) over this Player's words and runs `retailPlayerMove` (retail_player.cpp), the body
CityRender's player has run since OG-622. Each owner keeps its own state.

The two bodies were compared line by line and each difference was settled from the ARM. In all four the shared body was
wrong and is fixed:

| Difference | ARM | Shared body before |
| --- | --- | --- |
| +0x165 (`unknown357`) = 0 | stored at 0x3026fe, after the two early returns | no store; `RetailPlayerMoveHost::unknown357` now takes it |
| The water clamp | 0x302c52..0x302c7a: min(max(magnitude, 0), limit) with "less than" tests | an unordered magnitude stayed, and a magnitude below 0 over a negative limit became 0; both become the limit |
| The locked half's 100 cm test | GetPosition and +0x108 with its GetPosition are read again after setAnim (0x3028f8..0x302906) | used the positions read before setAnim |
| The locked target's first read | only with +0x162 set (0x302766..0x302780) | read on every move |

None of the four changes a value CityRender produces today: its magnitude is 0..1, its multiplier is positive and its
setAnim moves nobody.

The other functions OG-622 ported:

* **setAnim 0x3018d1**: `retailPlayerSetAnim`. The session was wrong here. The ARM stores the root node's X / Y to
  PlayerTest +0x48 / +0x4c (0x301906 / 0x301908), which is Character +0x44 / +0x48, the root cache that
  Character::updateAnimation reads at 0x2f351c / 0x2f3526. `root68` / `root72` were a separate copy that nothing read, so
  the clock's cache kept the previous clip's last sample, and the first step after setAnim was measured from it. They are now
  names for `movementState().animation.cachedRoot[0]` / `[1]`.
* **Character::Stop 0x2f1d3d**: `retailCharacterStop`. `RetailPlayerObject::stop` now has the ARM's one sequence (Character::Stop,
  the vehicle's Stop when there is one, the body stores, `_SetTarget(0, false)`). It no longer goes through the on-foot
  controller's Stop.
* **switchAnim's idle cases** 54 / 58 / 63 / 96 (0x303dcc) and 190 / 193 / 198 / 204 / 207 / 212 (0x303eee):
  `retailPlayerSwitchAnimToIdle`. No difference.
* **Respawn's tail 0x304bbc..0x304bd6**: `retailPlayerRespawnAnimation`. No difference.
* **stopMoving 0x3019c9** (OG-545) and **orientTowards 0x302241** (`retailPlayerOrientTurn`, OG-625) already had one body.

CityRender's setAnim, Character::Stop, stop-clip case and Respawn's tail (city_view.cpp) and `RetailCharacter::characterStop`
(retail_character.cpp) call these bodies too. Character::Stop is still written out in `MeleeNpc::npcStop` (city_view.cpp),
in the City door machine's `stop` (vulkan.cpp) and in `RetailDirectPlayerController::stop`, which only its test reaches.

Tests: the OG-158 / OG-110 original cases (tests/retail_player_object.cpp, tests/retail_player_update.cpp) replay through the
shared body with unchanged digests. `og643Checks` adds what they do not reach: the root cache and the step after it, the locked
half, the water clamp, Stop on foot and seated, and the ends of 198 and 96.
