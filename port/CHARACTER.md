# Canonical Character (OG-111)

Status: **implemented and original-verified for the listed functions**, in
`retail_character.h/.cpp` with `tests/retail_character.cpp`. `RetailCharacter`
derives from the OG-106 `RetailLevelObject`. It composes the existing verified
components and does not copy them. Functions that this work did not port are
listed under "Not ported". Callees that belong to other systems are required
interfaces that name their original addresses. None of them has a default.

Reference: the pinned Android `libsanangeles.so` (SHA256
`b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`) and its
Character vtable `_ZTV9Character` at `0x4aa030`.

## Composition (one physical object)

| Original state or callee | Native owner (existing component) |
| --- | --- |
| LevelObject base: flags4, scene, list hook, name, PhysicAttributes*, tables | `RetailLevelObject` (OG-106) |
| Character+260 target, raw `SetTarget` 0x2f147d | the one `RetailCharacterTarget`, bound to `*this` |
| flags240 (+236), destination, turn (+272..+288), animation clock (+124..) | one `RetailDirectPlayerState`, shared with the Player controller and the binding |
| `setAnimation(int,..)` 0x2f1d91 | `selectRetailActorAnimation` (the guards, reload and commit shared with `RetailActorAnimationBinding::select`, OG-018/OG-036) over this Character's own clock and flags, with the accepted interval read from `Character::s_timelineController` (OG-145); no bound animator is required |
| `getSpecificAnimation` 0x2f1a31 | `retailCharacterSpecificAnimation`, the mapping shared with `RetailDirectPlayerController` |
| `turnToward(point)` 0x2f3e99, `turnToward(dir,step)` 0x2f22d5 | `retailActorTurnTowardPoint/Direction` (heading component) |
| `checkForWeaponReload` 0x2f207d | `checkRetailCharacterWeaponReload` (CHARACTER_RELOAD.md) |
| collisionBody (+180), `removeCollisions` / `resetCollisions`, the SetPosition body sync | `RetailActorPhysics` inside `RetailCharacterPhysics` |
| PhysicAttributes (+24), info[0] buffer id | `RetailCharacterPhysics` (`selectedBuffer` reads height slot 0's `triangle.buffer`) |
| shadowNode (+176) | the binding's actual shadow node, which lives as a global-root subtree |
| scene/pool/list operations | `RetailLevelObject`, `RetailScenePoolManager`, `RetailGameObjectManagerLists` |

## Ported functions and their executed order

All of these were executed in the original. "v:" means a virtual self-call.

* **Update 0x2f405d**:
  1. Run LevelObject::Update.
  2. If PhysicAttributes info[0].buffer (uint16) equals `MATERIAL_TYPE_DEATH_WATER`, set health = 0.
  3. If neither flags240 bit 0x4000 nor 0x2000 is set and health <= 0, call v:die(true).
  4. If there is a follow target (+264):
     * If v:isDead, or the target's v:isDead, clear the follow target.
     * Otherwise, if the vehicle field (+188) is empty, call GetPlayer. When the follow target is the Player, call GetPlayer again, test the Player's flags240 bit 0x400 and then the Player's v:getVehicle. If both are set, skip the next step.
     * Otherwise read v:GetPosition (self), then the target's GetPosition. Compute the squared distance as (dx²+dy²)+dz². If it is > 90000, call v:runToLocation(target pos). If it is > 22500, call v:walkToLocation. Otherwise call goToIdle, then turnToward(target pos). Each target position is a fresh call.
  5. If turning and turnToward(turnDir, turnSpeed) returns true, call v:setAnimation(specific(165), 1, false, false, false), then turning = 0 and turnDir = 0.
  6. Call checkForWeaponReload.
  7. If the exit is pending (+256) and the current animation is not 15, 13, 16 or 14, clear flags240 bit 0x400, call resetCollisions and v:setVehicle(NULL), and clear the exit-pending flag.
* **initInVehicle 0x2f48b1**:
  1. Call hide().
  2. Call v:setVehicle, then the field's `Vehicle::setDriver(this)`.
  3. Set flags240 |= 0x400 and call removeCollisions.
  4. Call v:SetPosition(vehicle GetPosition).
  5. Set the scene rotation directly to `quaternion(0,0,1.5707964) * quaternion(vehicle absolute matrix)`.
  6. Choose offsets from isLowVehicle: 111/11 for a low vehicle, 118/21 otherwise. Compute the point as (leftDoor abs + Right·r) + Front·f. Read the door first, then Right, then Front.
  7. Call `body->SetXForm(point/100, 0)`, with no refilter.
  8. Call v:setAnimation(getSeatedAnimation, 1, false, false, false).
* **hide 0x2f31bd** (reached through initInVehicle):
  1. Clear flags4 bit 2.
  2. If there is a scene, hide it and then the shadow.
  3. If not the Player: Lock (if Lock+4 is this, Lock again and setTarget(0)), then objectList Remove and GOM Add(this, 2).
* **show 0x2f4659** (OG-349, `RetailCharacter::show`):
  1. Set flags4 bit 2.
  2. If there is a scene, show it (vt+0x50 setVisible(true)) and then the shadow (+176).
  3. Return when Character::isPlayer.
  4. With a Character +188 Vehicle (read directly): SetPosition(vehicle GetPosition) through vt+0x40, then the scene rotation `quaternion(0,0,1.5707964) * quaternion(vehicle absolute matrix)` (vt+0xac, no NULL test), then isLowVehicle (111/11 low, 118/21 otherwise). When Vehicle +696 (driver) is this Character the point is (leftDoor abs + Right·r) + Front·f; otherwise (rightDoor abs - Right·r) + Front·f (`adds #0x80000000` negates GetRight). Door, then Right, then Front. `body->SetXForm((x/100, y/100), 0)` with no refilter (+180, no NULL test).
  5. objectList Remove, then GOM Add(this, 0).
  The seat arithmetic is the shared `retailCharacterSeatRotation` / `retailCharacterSeatPosition` (OG-326). Callers: the K21 AI binding (`RetailWorldSessionAiParts::show`: AI), Vehicle::initializeDriver 0x30a8e4 (`RetailWorldGs3d`, OG-649), K39 side missions, the sniper '4' development key. `RetailCharacterVehicle` gained `rightDoorAbsolutePosition` (+320 vt+0xb8) and `driver` (+696) for it.
* **die 0x2f2d95**:
  1. Clear the follow target. If not the Player, call Lock and clear it when it targets this.
  2. With `animate` and the current animation not in {86, 162, 175, 24, 25, 17..21}: call v:setAnimation(175) when bit 0x08000000 is clear, otherwise 86, then set flags240 |= 0x2000. In every other case set flags240 |= 0x4000.
  3. Call showBloodPuddle(shadow absolute position).
  4. If the Player, call removeBloodPuddle.
  5. Call `AchievementManager::recordDeath`.
* **shooted 0x2f6b31** (slot 0x9c):
  1. Return if isDying, the animation is 164, v:isDead, or bit 0x10000.
  2. Call v:applyDamage(amount, src, false).
  3. If not the Player: call v:setAnimation(162) when isDown. Otherwise draw lrand48: an even value gives 84, an odd value gives 85.
  4. If the Player, play sound 129.
  5. If Lock+4 is this, call Lock again and activate its billboard.
* **punched 0x2f6c45**:
  1. Return on bit 0x10000.
  2. Call v:applyDamage(damage, attacker, true).
  3. If not the Player and lrand48 % 100 < 30, choose the voice with lrand48 % 3 and driverBehavior.
  4. Run the animation switch: 90/91 gives 162, 92 gives 85, 93/94 gives 84, 95 gives 86, 144 gives 83. Each case plays its Player sound and then its voice.
  5. Play a hit sound chosen by lrand48 % 3 (152, 128 or 139).
  6. If s_type is 5, raise EvNPC(8). If NPC word 428 is 3, also raise EvPlayer(428).
  7. Activate the Lock billboard when Lock targets this.
* **hitByCar 0x2f6299**:
  1. Return on bit 0x10000.
  2. If speed < 50: call isPlayer, then v:getMaxHealth. The damage is int(max/3·0.29999998) for the Player, otherwise int(max·0.29999998). Set speed to 1.
  3. Else if speed >= 50: the damage is int(max/3) or int(max). Set speed to 2. A NaN speed takes neither branch: the damage is 0 and the speed stays NaN.
  4. Call v:applyDamage(damage, src, true).
  5. Choose the animation from the direction: 0/1 gives 19, 2 gives 18, 3 gives 17, 6/7 gives 20, 4/5 gives 21. Pass the chosen speed with rootMotion set.
  6. For the Player: call GetPlayer, set Player byte 384, then play sound 151 or 129 from lrand48 % 100 < 50.
  7. For anyone else: call v:die(false) when health <= 0, then `NPC::setHitByCar(true)`.
* **LevelObject slot overrides**:

| Slot | Function | Address | Behavior |
| --- | --- | --- | --- |
| 0x18 | OnSpawn | 0x2f2bb5 | v:grabSceneNode(0,0) when there is a pool and no scene; v:setAnimation(-1); flags4 \|= 2; LevelObject::OnSpawn; show the scene, then the shadow; v:init |
| 0x1c | OnDespawn | 0x2f2a0d | LevelObject::OnDespawn; ResetPhysicInfo; v:setVehicle(0); flags4 &= ~2; hide the scene, then the shadow; v:clean; v:dropSceneNode when there is a pool |
| 0x20 / 0x24 | spawnType | 0x2f1451 / 0x2f1449 | stores and reads the spawnType field |
| 0x40 | SetPosition | 0x2f2c61 | LevelObject::SetPosition, then body SetXForm(p/100, angle) and a refilter of every shape |
| 0x4c / 0x50 | max health / health | | |
| 0x54 | isDead | 0x2f1f1d | flags240 bit 0x4000 or 0x2000 |
| 0x74 | enable | 0x2f19d9 | reads isEnabled, then LevelObject::enable; if it was disabled, v:setAnimation(-1) and v:init |
| 0x78 | disable | 0x2f19b9 | if enabled, LevelObject::disable, then v:clean |
| 0x7c | init | 0x2f1715 | health = max; flags4 &= ~0x10; flags240 = 0 |
| 0x80 | clean | 0x2f3039 | flags4 is stored as 0 and then as (old & 4); follow = 0; turnDir = 0; turning = 0; cleanPhysic; the vehicle field is set to 0 (not through the virtual); the raw target is set to 0; removeBloodPuddle |

The `clean` rule means that disable and OnDespawn also wipe LevelObject bits 1, 2 and 0x80.

* **Destructor D2 0x2f2af5** (D0 0x2f2a79 is the same plus delete). The steps are:
  1. With no node pool and a shadow, remove the shadow from the global root.
  2. With a blood puddle, set the **global** `s_bloodpuddle` to -1 and clear the field.
  3. Run LevelObject D2.

  The C++ destructor order (derived, then base) matches this.
* **Helpers**:
  * isPlayer 0x2f1999 is `GetPlayer` (NULL-checked) +4 compared with this.
  * isDown is the animation -1 or 162. isDying is 86 or 175.
  * goToIdle reads specific(165) twice.
  * removeBloodPuddle 0x2f172d runs only when b_isBloodOn and there is a puddle. It hides the puddle, calls scene->removeChild(puddle) when there is a scene, and clears the field. It never returns the puddle to its pool.
  * cleanPhysic releases the PhysicAttributes and body.

## Required interfaces (no defaults)

* `RetailCharacterVehicle` (owned by OG-108): `setDriver` 0x308e49, `isLowVehicle` 0x308ef1, `getSeatedAnimation` 0x308f1d, vehicle vt+0x30/0x38/0x3c (GetPosition/Right/Front), the sceneNode vt+0x38 absolute matrix, leftDoor vt+0xb8 and (OG-349, Character::show) rightDoor vt+0xb8 and the +696 driver.
* `RetailCharacterHost`:
  * `player()` is GetPlayer 0x300dc9 (nullable).
  * `inCinematic()` is ScriptManager 0x33d04d.
  * `playSound` is SoundManager::playEx 0x352b69 with the fixed arguments, bracketed by +140. The execution checks the arguments and the bracket.
  * `activateLockBillboard` is the inlined Lock+8 billboard byte 0x1fc.
  * `recordDeath` is 0x345ba5.
  * `raiseNpcEvent` / `raisePlayerEvent` are EventManager::raise 0x35494d with type 16 / type 22.
  * `showBloodPuddle` is the whole of 0x2f2cd9: SNM grab from s_bloodpuddle, material flags, the nested addChild, the attached timeline setLoop and setPosition, then the shadow hide. It records the puddle with `recordBloodPuddle`.
  * `reloadRocket` is Weapon 0x330581.
* `RetailCharacterPhysics::resetPhysicInfo`: PhysicAttributes::ResetPhysicInfo 0x319d65. Its PhysicInfo::Reset 0x319cd5 is unported.
* Derived-class pure virtuals:
  * `applyDamage` (slot 0x84: NPC 0x2fed91, Player 0x301a28)
  * `walkToLocation` / `runToLocation` (slots 0xd0/0xd4: Player wrappers through `RetailDirectPlayerController`, NPC 0x2fd7c5/0x2fd789)
  * `getWeapon` (0xd8)
  * `npcCategory428` (NPC word 428)
  * `setNpcHitByCar` (0x2fef75)
  * `setPlayerHitByCar` (PlayerTest byte 384)
* Producers:
  * `attachAnimation` records the result of bindAnimation 0x2f23fd. It checks that the binding's shadow node is the node it is given.
  * `detachAnimation` (OG-164) records the stores of 0 to AnimationInfo +164/+168 and shadowNode +176 in `NPC::dropSceneNode` 0x2fdbc5 (NPC.md). It does not destroy the binding. Only `RetailNpc::dropSceneNode` calls it. The Player and `~NPC` do not, and their original code has no such stores. `animationBinding()` reads +164.
  * `adoptCharacterPhysics` records the result of initPhysic 0x2f4465.
  * `recordBloodPuddle` records the puddle.
  * `setFollowTarget` takes the Script VM Follow/StopFollow writes to +264.

## Execution evidence

`port/build/reviews/OG-111/og111_cases.py` (oracle `og111_oracle.py`, extending a copy of the OG-099 harness) runs the real Character.cpp text, the weak LevelObject defaults, LevelObject.cpp and the real Irrlicht helpers. The helpers are CMatrix4 copy, quaternion operator=(matrix), set(f,f,f), operator*, normalize, vector normalize, fromAngleAxis and rotationFromTo. Every self-virtual slot is a recording endpoint or a recording forward to the real code. Every other callee is a captured endpoint, and any other PC fails the run. Soft-float, sin/cos and lrand48 are endpoints. The cases cover 257 original executions:

| Family | Cases |
| --- | ---: |
| update | 61 |
| die | 46 |
| hitByCar | 40 |
| punched | 33 |
| initInVehicle (with hide) | 20 |
| show (OG-349, `og349_oracle.py`, `tests/retail_character_show_original.inc`) | 211 |
| shooted | 18 |
| clean (with cleanPhysic and removeBloodPuddle) | 18 |
| enable | 4 |
| destructor | 4 |
| disable | 3 |
| OnSpawn | 3 |
| SetPosition | 3 |
| OnDespawn | 2 |
| init | 2 |

`gen_inc.py` embeds the projection in the test. For each case, the test checks three things:

* The ordered native calls through the virtual and required-interface boundaries must equal the projection of the original call timeline.
* Every listed field must have the original after-value. The fields are flags4, flags240, health, follow, vehicle, target, turning, turnDir, exit pending, puddle, Lock target and s_bloodpuddle.
* Effects owned by real native components must have the original resulting state:
  * scene and shadow visibility
  * the scene rotation, bit-exact, including the vehicle seat quaternion over seven matrices that cover all four quaternion-from-matrix branches
  * the Box2D body position and angle, bit-exact
  * GOM list membership and type counts
  * graph removal of the shadow
  * PhysicAttributes release

A mutation check confirmed that the replay fails on a changed die branch.

Native-only tests cover:

* the ctor defaults
* `setAnimation` committing through a real binding into this Character's clock, including the lock bit and repeat
* the shared specific mapping
* checked domains: no body in initInVehicle, no PhysicAttributes in Update, an expired follow target, no weapon in context 0, and an unwritten spawnType
* the corrected LevelObject GetPosition, GetRight and GetFront

## Component changes (minimal, each justified)

1. `RetailLevelObject::getPosition` now returns the cached absolute translation. Original GetPosition 0x31684d calls scene vt+0xb8 (getAbsolutePosition, sret). Character::die uses the same slot on the shadow, and ACTOR_FLOOR.md documents the same value path. The previous code returned the relative translation. That is equal only for a root with an identity parent and a refreshed absolute. LEVEL_OBJECT.md's mapping row "GetPosition (scene translation)" should read "cached absolute translation".
2. New `RetailLevelObject::getRight` / `getFront`: LevelObject slots 0x38/0x3c (0x317855/0x31782d). They read the scene vt+0x38 absolute matrix and return its columns 0 and 1 with the sign bits flipped. Character's turns and initInVehicle reach them virtually.
3. New protected `RetailLevelObject::setFlags` / `releasePhysics`: Character writes the LevelObject flags4 word directly (init, clean, hide, OnSpawn, OnDespawn), and cleanPhysic deletes and NULLs the PhysicAttributes field.
4. `retail_actor_heading`: the existing quaternion `operator*` 0x24eb35 is now public as `retailActorQuaternionMultiply`, with an unchanged body. `retailActorQuaternionFromMatrix` ports `quaternion::operator=(const matrix4&)` 0x1c8db1, which initInVehicle needs.
5. `retail_actor_controller`: the specific-animation mapping moved, with an unchanged body, to the free `retailCharacterSpecificAnimation` over a new `RetailSpecificAnimationHost`. `RetailDirectPlayerHost` now derives from that host and keeps the same three pure operations. This lets Character and the Player controller share one mapping.

## Native adaptations (checked or memory-only)

* **NULL dereferences**: every original NULL dereference throws a checked error. This covers missing PhysicAttributes, scene, shadow, body or vehicle, getWeapon in context 0, and a missing scene after the OnSpawn grab, which faults at 0x2f2bfe.
* **Weak targets**: the follow and vehicle fields are weak and distinguish a known NULL. An expired identity throws instead of becoming NULL, the same policy as the Character target.
* **Unwritten fields**: `spawnType` (+268) and `driverBehavior` (+240) are not written by the original ctor. They stay unknown, and reading them first throws.
* **PhysicAttributes and body**: PhysicAttributes owns the body here. cleanPhysic therefore destroys both together, with the actor body destroyed before the height bodies, as RetailActorPhysics specifies. The original deletes the body's user data and destroys the body, then the attributes.
* **Death-water test**: the native comparison is exactly `int(buffer) == MATERIAL_TYPE_DEATH_WATER`. The test maps the original material/constant equality onto the native slot's buffer value.
* **Cinematic read**: `setAnimation` reads `inCinematic` before the guard, which consumes it lazily. The read is a side-effect-free getter.
* **GetPlayer in disable**: the inherited LevelObject::disable GetPlayer in the oracle disable cases returned NULL. NULL+264 is mapped only in the harness, so the native case supplies a non-matching Player target.

## Not ported (remaining boundaries)

* **Vehicle transitions**: all are ported (show 0x2f4659 by OG-349, positionInVehicle on an NPC by OG-326, openVehicleDoorFromInside 0x2f4fa1 and goToVehicle 0x2f2ed9 by OG-362, the rest by OG-350 below). openVehicleDoorFromInside has no caller in the original (only its symbol entries reference it), so no binding reaches it. goToVehicle's only Character is the Player (the NPC overrides vt+0xe0 with NPC::goToVehicle 0x2fe169): `retailPlayerGoToVehicle` (OG-276) runs the shared body over `RetailCharacterVehicleApproach`. The Player's other Character transitions (world_host_player_context.cpp combat rows, the Player getOutOfVehicle in world_host_script_npcs.cpp) throw on purpose: OG-368 found that the original never runs any of the ten OG-350 bodies with the Player as `this`, so no Player `RetailCharacterVehicleTransition` exists (OG-760 traced the callers again; PLAYER.md, "OG-760", lists how the Player leaves a car). None of them is virtual or address-taken (each address word appears only in .dynsym / .symtab; no .rel.dyn entry names them; PlayerTest's Character vtable, address point 0x4aaf6c with offset-to-top -4 at 0x4aaf64, ends at slot 0xe0 goToVehicle and holds none). Their only bl sites are: Character::switchMoveAnimation 0x2f661d (hijacked, exitVehicle, getInVehicle, closeVehicleDoorFromInside, throwOutDriver), reached only through Character::switchAnimation 0x2f6af1 from NPC::switchAnim 0x2fd99a; NPC::Update 0x30071a / 0x300970 (enterVehicle, which alone reaches openVehicleDoor; positionAtDoor is reached from getInVehicle, openVehicleDoor and exitVehicle); and for getOutOfVehicle, NPC::Update 0x30099c, CopVehicleController::onEvent 0x341c00 (the spawnNPCInVehicle NPC), VehicleController::switchState 0x34272a / 0x3427d6 (the Vehicle +696 driver, which the K21 driverNpc owner requires to be an NPC), TaxiSideMission::dropOff 0x347f60 (the passenger NPC) and Script::executeCommand opcode 39 ActorGetOut 0x33af2e. That last one compares the actor with `GetPlayer() + 4` first (0x33af16..0x33af24) and branches to PlayerTest::stopDriving for the Player (retail_script_vm.cpp case 39). The Player's car transitions are RetailPlayer's own (initDriving / startDriving / stopDriving, OG-140).
* **Combat and animation**: shoot, attack, punch, kick, nextPunch, nextKick, switchAnimation, switchMoveAnimation, switchCombatAnimation, goToCombatIdle, ready, showBloodSplash, isFacingTarget, both turnTowardTargets, isTargetInRange and runToTarget are now ported by OG-143 as free functions over `RetailCharacterCombat` (COMBAT.md). `RetailCharacter` gained the combat words +156, +228, +244 and +252 with the ctor values. Still unported: block, updateAnimation, goFromCombatToIdle, switchWeapon, set/getCameraOffset and debug.
* **Setup**: initPhysic is a producer boundary. The body itself is RetailActorPhysics::initializeLive, and the vehicle PhysicInfo copy is unported. bindAnimation is the existing host/binding. loadBloodObjects is ported (`RetailSessionHost::loadBloodObjects`, load step 11). `Character::freeBloodObjects` 0x2f185c has no body: the pools end with the session (ORIGINAL_ADDRESSES.md).
* **Owners**: OG-112's `RetailNpc` and OG-158's `RetailPlayerObject` (PLAYER.md) derive from
  RetailCharacter. The PlayerTest Update order is ported there; the session runs it.

## OG-158 changes (minimal)

* `exitPendingWord()`: a reference to +256, which the Player binds into the OG-140 car words so
  the car state machine and the Character share the one byte.
* The shared setAnimation guard (`guardRetailAnimationSelection`, retail_animation.cpp) compares
  the cursor with `end - start`, the stored frame count +0x88 that 0x2f1d91 reads. It previously
  threw for a zero interval. A zero interval is what PlayerTest's ctor leaves (animation 999999
  over the cleared clock); the original compares `0 < 0` and accepts the next selection.
* `RetailLevelObject` gained two protected stores the PlayerTest ctor and switchContext make:
  `storeObjectType` (+36 = 254) and `storeSceneNode` (+16 = the context scene).

## OG-145: setAnimation without a bound animator

`Character::setAnimation(int, float, bool, bool, bool)` 0x2f1d91 never reads the
object's own animator. After the guards (+0xec bit 0x800, clear on -1, repeat,
the non-interruptible deferral through vt+0x98 `setNextAnimation`) and the
rocket reload when leaving 67 with weapon type 7, the accepted path stores
`+0xf4 = -1` and `+0x7c = id`. It then reads GOT+0x4570, which is
`Character::s_timelineController` (0x4b7db4), and stores vt+0x20
`getClipStart(id)` at +0x80, vt+0x24 `getClipEnd(id)` at +0x84 and vt+0x28
`getClipLength(id)` at +0x88. Finally it stores `rate = float(+0x98) * speed`,
the three option bytes and `cursor = 0`. A pooled NPC at world-load step 10
(NPC::init) has no `bindAnimation` and still selects through this global
controller, which the Player's first `bindAnimation` (switchContext, step 9)
retained.

Native:

* `RetailCharacterGlobals::animation` points at the application's
  `RetailActorAnimationGlobals`. Its `sharedTimeline()` is
  `s_timelineController` (retained by `RetailActorAnimationHost::retainAnimatorTimeline`).
* `RetailCharacter::setAnimation` runs `selectRetailActorAnimation` over
  `movementState()` with `RetailCharacterTimelineIntervals` (clipStart and
  clipEnd of the shared timeline; length is end - start). The binding's own
  `select` is the same function over its catalogue.
* The interval source is resolved only on an accepted change. A NULL
  controller there throws (the original NULL dereference at 0x2f1dea). The
  clear, repeat, reject and defer paths need neither a controller nor a binding.
* Native adaptation: when `RetailCharacterGlobals::animation` is unset, an
  attached binding's catalogue supplies the interval (the same clips the first
  retained timeline aliases). Without either, the accepted path throws.

Evidence: the OG-145 world-load comparison (WORLD_LOAD.md) executes the real
NPC::init, Character::init, SetWeapon, getSpecificAnimation, setAnimation and
the real CTimelineController getters for all 118 retail NPCs.

## OG-350: the Character vehicle transitions

`retail_character_vehicle.{h,cpp}` ports the transitions as free functions over the abstract
`RetailCharacterVehicleTransition`. Each original callee is one row: the Character words, the self virtuals,
the Character +188 Vehicle, the AI / event / sound / controls owners, and `show` / `positionInVehicle` on
any Character. Bodies, in executed order:

* **closeVehicleDoorFromInside 0x2f1921**: +188 NULL returns. If the door on that side is opened: the close-from-inside
  animation (low 3/4, else 1/2), then closeDoor.
* **positionAtDoor 0x2f3805**: +188 NULL returns. The door dummy (+316 left / +320 right) vt+0x38 matrix; the scene
  rotation `quaternion(0,0,pi) * quaternion(matrix)`; `SetXForm((x/100, y/100), 0)` with y divided first.
* **getInVehicle 0x2f390d**: +188 NULL or flags240 bit 0x10000 returns. Sets 0x10000, removeCollisions, immobilize,
  positionAtDoor. Left: with a +696 driver set 0x20000, else the enter animation (+308 scale) and setDriver(this).
  Right: the enter animation, then 0x40000 with a driver, else setDriver(this).
* **throwOutDriver 0x2f4cf9**: +188 NULL or no driver returns. SetPhysicInfo. A Player driver: Stop, the throw
  animation, `PlayerTest::stopDriving(14, true)`. Otherwise positionInVehicle(driver), show(driver), then the
  left throw/thrown pair and setDriver(NULL), or the right seat swap (positionInVehicle(this, right), show(this), openDoorFromInside(left door), the driver's
  eject animation, setDriver(this)).
* **ejectFromVehicle 0x2f4e19**, **getOutOfVehicle 0x2f4ead** (stores +289 = 1 when asked, +256 = 1, flags240
  |= 0x10000 and &= ~0x400, showHighlight(-1)), **openVehicleDoor 0x2f4fed** (lockControls for a Player driver and
  for the Player itself, animation 22/23), **enterVehicle 0x2f50c9** (+188 read without a test; flags240 0x60000 /
  0x100000 / 0x40000).
* **exitVehicle 0x2f6001**: Vehicle +344 &= ~0x800, setDriver(NULL) when the driver, mobilize (and unlock for a
  Player driver) when immobilized; flags240 &= 0xfffcfbff; animation getSpecificAnimation(165); the scene aligned
  to up (`rotationFromTo((0,0,1), matrix column 2) * GetRotation`); positionAtDoor; resetCollisions;
  setVehicle(NULL); +256 = 0. A category-5 NPC then: +428 == 3 removeAI + addAI(8); +289 set: addAI(8) and
  attackTarget(the +260 target, or its Vehicle's driver); +428 <= 2: EvNPC(16, 1).
* **hijacked 0x2f64b9**: flags240 &= 0xfffefbff, animation 164, align to up; with +188: SetPhysicInfo,
  resetCollisions, setTarget(vehicle), setVehicle(NULL). Not the Player: `lrand48() % 2 == 1` plays 90 / 61, else
  233 / 235 (+240 driverBehavior non-zero / zero), then flags240 |= 0x40000000.

`RetailCharacter` gained `exitMarkWord()` (+289, ctor 0). Production: `RetailWorldNpcCombatBindings::Transition`
(world_host_npc_combat_binding.cpp) binds the rows on an NPC: its own words, the K20 seat's `RetailVehicle`,
K18 / K17 / K20 owners, `RetailCharacter::show` (OG-349), the OG-326 NPC positionInVehicle, and the K07 player
script for positionInVehicle on the Player. The K20 NpcSeatPart `enterVehicle` / `getOutOfVehicle` rows forward
to it.

`LevelObject::isVisibleOnScreen 0x31696d` is `retailLevelObjectIsVisibleOnScreen` (retail_level_object.h): a
NULL getSkinMesh (vt+0x5c) is false; otherwise `SViewFrustum::intersects` 0x2178cd (`retailBatchFrustumIntersects`)
of the camera frustum with the node's transformed bounding box.

OG-363 routes the scene-node path. `retailWorldSkinMesh` (world_host_npc_combat_binding.h) is vt+0x5c getSkinMesh:
the retail vtables hold LevelObject::getSkinMesh 0x2f74f9 (NULL), Character::getSkinMesh 0x2f1485 (+172; NPC and
PlayerTest's Character vtable 0x4aaf64) and Vehicle::getSkinMesh 0x307b19 (+324). Native owners: the NPC's +172
(`RetailNpc::skinMeshNode`), the Player's +172 (`RetailPlayerObject::skinMeshNode`: the attached context binding's
FindAMesh node, which switchContext copies with +164..+176; NULL before the first switchContext) and the Vehicle's
+324 (`RetailVehiclePooledScene::skin`, written by Vehicle::Load / setupSceneNode). A Character that is neither an NPC
nor the Player throws. CameraManager::getCamera 0x331dd5 ->getViewFrustum (vt+0x150) is
`RetailWorldSession::viewFrustum` through `RetailWorldNpcCombatOwners::viewFrustum`: retailVisibilityFrustum of the
application CameraManager node at the screen aspect, the same read (and the same documented compute-at-read
deviation) as `visibilityBox`. Evidence: port/build/reviews/OG-363/og363_oracle.py executes the original camera
recalculation and isVisibleOnScreen 0x31696d (240 cases, tests/retail_level_object_visible_original.inc): call order,
ViewArea words and results match in world_host_npc_combat_binding_test.

Evidence: `port/build/reviews/OG-350/og350_oracle.py` (OG-217 unicorn harness) runs the real Character.cpp bodies
and Irrlicht helpers and writes `tests/retail_character_vehicle_original.inc`. 496 cases (enterVehicle 64, the
other nine 48 each) replay in `retail_character_vehicle_test`: the ordered row trace, the flag words and the
bit-exact rotation and body values.
