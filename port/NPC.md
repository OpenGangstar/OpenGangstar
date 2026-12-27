# Canonical NPC (OG-112)

Status: **implemented and original-verified for the listed functions**, in
`retail_npc.h/.cpp` with `tests/retail_npc.cpp`. `RetailNpc` derives from the
OG-111 `RetailCharacter` (one physical object: LevelObject, Character, NPC).
It composes the existing verified components and does not copy them. AI
controllers, events and every other unported callee are required interfaces
that name their original addresses. None of them has a default.

Reference: the pinned Android `libsanangeles.so` (SHA256
`b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`), NPC
vtable `_ZTV3NPC` at `0x4aad80` (slots 0x00..0xe0), object size 456.

## Composition

| Original state or callee | Native owner |
| --- | --- |
| Character state, Update, die, hitByCar, turnToward, setAnimation, follow, vehicle field | `RetailCharacter` (OG-111) |
| `getNextPoint`/`getNextWaypoint`/`goToNextPoint`, `setPathToFollow`, loop bit | `retail_npc_path` (path state + flags356) |
| `Character::CheckDestination` 0x2f2135 / `LevelObject::canGoToPoint` 0x317fb5 | new `RetailCharacter::checkDestination` over `retailCanGoToPoint` (retail_steering) |
| `PhysicAttributes::GetHeight` 0x31ff49, PhysicInfo[0] buffer and `vector48` normal | the actor's `RetailHeightController` (`height(p, 0, false)`, `state(0)`) |
| collisionBody velocities and the dead-body release | the actor's real Box2D body (`RetailActorPhysics`) |
| `SceneNodeManager::manage` 0x321699 | `RetailScenePoolManager::manage` |
| `GameObjectManager::AddGameObjectOfType` 0x314eed | `RetailGameObjectManagerLists::addGameObjectOfType` |
| `LevelObject::showHighlight(-1)` 0x316d09 | `RetailLevelObject::showHighlight` |
| skin node `getTransformedBoundingBox` (vt+0x34) | the bound `RetailActorSceneNode::transformedBoundingBox` |
| events (EventManager::raise 0x35494d, EvNPC type 16), GetPlayer, isInCinematic, playEx, lrand48 | the shared `RetailCharacterHost` and random source |

## Ported functions

* **NPC(int) 0x2fe3c9**: `+296..` zero, weapon 0, waitDuration 0, **waitElapsed -1**,
  flags356 0, search origin 0, scale 1, radius 0, +432 = 10, +436 = 1, pathToFollow 0,
  **currentWaypoint -1** (the `rsbs` at 0x2fe42e precedes the store at 0x2fe492; NPC_PATH.md's
  "currentWaypoint=1" and the `RetailNpcPathState` default of 1 do not describe the NPC ctor),
  +448 = 0, +452 = 0. Unwritten by the ctor (and therefore `std::optional`, rejecting a first
  read): weaponType, +404/+408/+412, cash, faction, word 428, hands. cleanTimer (+420) is unwritten by the
  ctor too, but starts at -5000 here ("OG-663" below).
* **Load 0x2fdcfd**: `LevelObject::Load(data, CGameFactory::getInstance())` (GOT+0x1070, not an
  argument), then `428 = w72`, `max = health = w96`, `+212 = w76`, `+240 = w92`, `weaponType = w112`,
  `cash = w80`, `faction = w88`, `+404 = w104`, `+408 = w100`, `+412 = w84`, `radius² = float(w108)`.
  With `s_nodePoolID[type] == 255`: `bindAnimation("Bip01-node", AnimationInfo at +164, NULL)`,
  left/right hand `getSceneNodeFromUID("l_h_weapon-node"/"r_h_weapon-node")`, then
  `SetColor(scene, SColor(255,63,63,63), Color3)`.
* **WarmUp 0x2fe395**: `LevelObject::WarmUp`, then `SceneNodeManager::manage(pool, this, 6)` when pooled.
* **init 0x2fdaad**: `Character::init` (direct), `SetWeapon(weaponType)`, `initPhysic` when flags4
  bit 0 or 0x80, `setAnimation(specific(165), 1, true, false, false)`, then targeting/lastHit/flags240/
  waitDuration/+340/+344 = 0, waitElapsed = -1, flags356 = 0. OG-145: targetingCharacter (+312) is
  now cleared natively, and the setAnimation of a pooled NPC (no `bindAnimation`) selects through
  `Character::s_timelineController` (CHARACTER.md). The real body runs for all 118 retail NPCs in
  the world-load comparison (WORLD_LOAD.md).
* **SetWeapon 0x2fda11**, **enable 0x2fda85**, **clean 0x2fd869** (removeAI, cleanTimer -5000,
  SetAlpha(255)/SetMaterialType(0) with a scene, Character::clean, flags356 = 0, +320 = 0) and
  **D2 0x2fdb79** (RemoveAndDestroy weapon, then NPC::clean).
* **Update 0x2ffe0d** (3,012 bytes) in the original order:
  1. `+296 = 0`. flags356 0x2000 lost-target check (+260 NULL, the Player not riding, a category-5
     target not riding, a category-3 target without driver) clears 0x2000 and raises EvNPC(13).
  2. Cinematic, unnamed (+28 NULL), word 428 != 3 and flags356 0x40: clear 0x40, EvNPC(13).
  3. `isOutsideSearchRadius` with a typed weapon: `isTargetInRange(float(range*2), float(cone))`,
     EvNPC(26) on false.
  4. Cinematic without 0x2800: adjusted = destination; else `CheckDestination`.
  5. `Character::Update`, then GetPlayer.
  6. Alive: `_detect` on 0x80; body angular then linear velocity zero; down with health > 0:
     `UpdateCarPosIfUnderWheel`, `+448 += elapsed`, under car: after 999 ms damage
     `int(max * 0.29999998)` from lastHitVehicle; otherwise (not animation 164) lastHitVehicle = 0 and
     after 2999 ms `setAnimation(164)`. Dead: destroy the body when animation -1; tagged:
     `tagForKill(false)` and `taggedKilled`. The port also sets 0x4000 on a dead man, a deviation (AI.md, OG-716).
  7. Animation -1 or no binding skips `updateAnimation(float(elapsed))` (`switchAnim` on true); with
     the animation run, flags4 bit 1 clear returns.
  8. Unnamed, dead and down: fade `alpha = clamp(int(cleanTimer/3000*-255+255))`; below 255
     SetMaterialType(25), SetAlpha; 0 calls `forceDespawn` and returns.
  9. Down: UpdateSceneNode, `+448 = 0` with a lastHitVehicle, return.
  10. Cliff buffer (`MATERIAL_TYPE_CLIFF`, .data 5): velocity += 5 * normal.xy. Position XY, then
      `GetHeight(GetPosition(), 0, false)` into Character+160; scene position (x, y, height + +156),
      `updateAbsolutePosition(false)`.
     The port gives a script's actor his order again after he got up, a deviation (AI.md, OG-716).
  11. Alive: the +320 vehicle (exploded: flags356 |= 2; else not riding 0x10000, no 0x800 and
      distance² >= 2250000 or target speed > 30: `goToVehicle(v, true, true, true, false)`); the
      follow target (+264, the Player or category 1/5): leader attacking 0x10000000 with another target
      → `attackTarget(leader target)`, else `SetTarget(0)` and for the Player follow the vehicle
      transfer (`goToVehicle(player vehicle, false, true, true, false)` / `getOutOfVehicle(true,false)`);
      the 0x800 and 0x2000 re-entries (vehicle field cleared directly, `goToVehicle(prev, entryDoor ==
      leftDoor, flags356 & 2, ...)`); then, without 0x400: combat (`triggerCombatSFX(+412)` unless
      attacking or down, `attackTarget()`), movement (turnToward(adjusted copy), +149 = 1, arrival
      within `destinationLimit`: clear 1|2, Stop without 0x400000, 0x800/0x2000 door entry at speed
      <= 10 through `getNearestDoorDummy`/`SetPosition`/`enterVehicle`, else 0x4000, EvNPC(1),
      `startTurn(8)`), wait (velocity zero, `waitElapsed/1000 > waitDuration` → EvNPC(5)) or frozen
      (velocity zero); path re-dispatch (flags356 4 and idle animation: 0x8000, `goToNextPoint(false)`).
  12. UpdateSceneNode.
* **UpdateCarPosIfUnderWheel 0x2fe785**: one transformed skin box read; for each of the four wheels
  an inclusive containment test writes `max.Z` to the wheel ground height.
* **isUnderCar 0x2fde51** (pre-zeroed corners, `getCollisionRect(.., 50)`, four signed edge tests),
  **isOutsideSearchRadius 0x2fd565**, **isCop 0x2fd635**, **GetPosition 0x2fd70d**.
* **setNpcHitByCar 0x2fef75**: true sets 0x400, `setVehicle(0)`, `recordRanOverPed`; false with 0x400
  raises EvNPC(21) and clears it.
* **Character pure virtuals**: `applyDamage 0x2fed91` (flags4 bit 2: health -= amount,
  `notifyAttacked 0x2fed45`: SetTarget(source) then EvNPC(9)); `walkToLocation 0x2fd7c5` /
  `runToLocation 0x2fd789` (mode bits over masks 0xffffbfe1/0xffffbfe2, `setDestination(p, 100)`,
  then the Character bodies 0x2f400d/0x2f3fa5); `getWeapon 0x2fd441`; word 428; and
  `setPlayerHitByCar`, which rejects (Player-only).
* **SetTarget 0x3009d1** (cop sound on lrand48 % 5, then the raw store and the 0x2800 clear),
  **goToVehicle 0x2fe169**, **Stop 0x2fd821**, **wait 0x2fd735**, **switchAnim 0x2fd995**,
  **tagForKill 0x2fd661** (the tagged branch reaches the unported `showHighlight(0)` and rejects),
  **goToLocation 0x2fd479**.

## OG-143 combat

`NPC::attackTarget()`, `equipWeapon`/`attachWeaponToHand`, `acquireTarget`, `_arrest`, `freeze`, both
`flee`s and `NPC::die` are free functions over `RetailNpcCombat` (retail_npc.h). `RetailNpcCombatBinding`
binds them to this `RetailNpc` (new accessors: +312, +316, +340..+400, +432/+436, the +308 store,
faction/cash). `RetailAiBoundNpcHost` binds `attackCurrentTarget`, `isTargetInRange`, `switchAnimation`,
`goToCombatIdle` and `die` of the host list below to them, so `NPC::Update`'s combat step runs the
original loop. Evidence: COMBAT.md.

## Required interfaces (no defaults)

* `RetailNpcHost`: AI (`_detect` 0x2ff181, `attackTarget(LevelObject*)` 0x2fe339,
  `attackTarget()` 0x2ff5d1, `triggerCombatSFX` 0x2fe615, `AIManager::removeAI` 0x3407e5);
  Character operations (`isTargetInRange` 0x2f3d41, `updateAnimation` 0x2f3489,
  `switchAnimation` 0x2f6af1, `goToCombatIdle` 0x2f2581, `updatePosition` 0x2f42cd through
  UpdateSceneNode 0x2fd801, `enterVehicle` 0x2f50c9, `getOutOfVehicle` 0x2f4ead, `NPC::die` 0x2ff01d,
  `initPhysic` 0x2f4465); since OG-157 the Load tail and `NPC::setupSceneNode` are native and only their
  scene operations (`animationScene`) are a host method; GS3DStuff (`SetMaterialType` 0x2dc0a5,
  `SetAlpha` 0x2df34d, `forceDespawn` 0x2db721); ScriptManager (`displayOnMinimap` 0x33e975,
  `taggedKilled` 0x33cfed); weapons (`WeaponManager::createWeapon` 0x33172d, s_gom
  `RemoveAndDestroy`, the weapon's `s_type`); `recordRanOverPed` 0x345a49; `GetNextRandomPos`
  0x31cf75 (the path host's PhysicAttributes); target `GetSpeed` (vt+0x58) and a category-3
  target's driver (+696).
* `RetailNpcVehicle` (OG-108): isEnabled 0x31683d, explosion bytes +421/+901, GetSpeed, the door
  identities (+316/+320) and absolute positions, `getNearestDoorDummy` 0x30b22d,
  `getCollisionRect` 0x30ae3d, wheel positions (+512) and ground heights (+656), and the
  Vehicle's LevelObject base.
* Producers: `setLastHitVehicle` (ContactListener +196), `setAvoidVehicle` (+320), `setEntryDoor`
  (+192), `attachSkinMesh` (bindAnimation's skin node), and the AI-written words through
  `flags356Word` and the setters.

## Execution evidence

`port/build/reviews/OG-112/og112_cases.py` extends a copy of the OG-111 harness (`og111_oracle.py`,
`og099_oracle.py`). It runs the real NPC.cpp text, Character.cpp, LevelObject.cpp, Path accessors,
Weapon getters and the Irrlicht quaternion/vector helpers on a copy of the NPC vtable. Forwarded slots
log `v:<name>` and run the real code; GetRight/GetFront, setAnimation and die are recording endpoints.
Every other callee is a captured endpoint, and any other PC fails the run. The scene node emulates its
relative/absolute position and rotation. `gen_inc.py` embeds the projection. 619 original
executions plus 80 retail Load replays:

| Family | Cases |
| --- | ---: |
| setTarget | 288 |
| update (single frame) | 162 |
| goToVehicle | 64 |
| hit (Character::hitByCar + 0..4 Update frames) | 26 |
| init | 15 |
| multiframe Update (path following across waypoints, under-wheel, wait, fade) | 12 |
| walk / run | 12 / 12 |
| applyDamage | 8 |
| load (synthetic, both tail branches, with WarmUp) | 6 |
| stop / wait / enable / warmUp / setHitByCar(false/true) / clean | 3 / 2 / 2 / 2 / 2+2 / 1 |
| NPC::Load + WarmUp over retail NPC records (`retail_npc_assets`) | 80 |

Each case checks the ordered native calls through the virtual and required-interface boundaries
against the original timeline, every listed field (flags4/240/356, health, target, vehicle,
lastHit, +320, entryDoor, destination/adjusted/limit/reachable, +149, Character+160, turning,
+448, waitElapsed, cleanTimer, path cursor, body velocity, scene position, absolute position and
rotation bits, wheel ground heights), and component-owned state (body transform, body destruction,
PhysicAttributes release, GOM type counts, highlight return, managed pool nodes). Retail Load
values come from `RetailGameObjectManager::createGameObjectFromMetatype` over every tag-5 metatype
(Structs::NPC::Read 0x3153a5); the fixture holds only the resulting numbers. A mutation check (wait
threshold `>` to `>=`, 2999 to 3000) fails the replay.

Projection rules: scene setPosition/updateAbsolutePosition, Box2D SetXForm/Refilter/DestroyBody,
`~PhysicAttributes`, `GOM.AddType`, `GetHeight`, `showHighlight(-1)` and `manage` are state checks.
The captured `canGoToPoint` maps to the native steering call's one `v:GetPosition` read (the native
steering takes the position once; the original reads vt+0x30 several times inside canGoToPoint).
GetHeight's oracle value is the native terrain fixture's height at the case position (10 on the flat
plane, the sloped plane's value and normal for the cliff case): GetHeight itself is the height
component's evidence, the case proves Update's use of it. sinf/cosf, soft-float and lrand48 are
host math / configured endpoints, as in OG-111.

## Component changes (minimal, each justified)

1. `retail_character.*`: the Character base bodies that NPC overrides reach directly —
   `setDestination` 0x2f2105, `characterWalkToLocation` 0x2f400d, `characterRunToLocation`
   0x2f3fa5, `characterStop` 0x2f1d3d, `startTurn` 0x2f1781 and `checkDestination` 0x2f2135 (over
   the existing steering); `hasAnimationBinding` (AnimationInfo +164); direct field accessors for
   Character+188 (`vehicleFieldValue`/`storeVehicleField`, protected), +216/+220
   (`maxHealthField`/`healthField`) and +240 (`driverBehaviorValue`). No existing behavior changed.
2. `retail_actor_physics.*`: `destroyBody()` for Update's dead-body release (0x2fffe0..0x30001a,
   PhysicAttributes stays alive), and `physicsWorld()`/`ownerState()` accessors that the steering
   actor needs. The native order destroys the body before its metadata.

## Native adaptations (checked)

* Original NULL dereferences throw: no body/scene/skin node in Update, no scene in Load (the retail
  metatype "NPC" has neither model nor pool; the original faults in `getSceneNodeFromUID`, which
  loads `this->vtable` at 0x273024), GetPosition in a vehicle without one, createWeapon NULL.
* Weak vehicle/target fields distinguish a known NULL; an expired identity throws.
* `CheckDestination` reads the position once for the steering actor (see projection rules).
* Unported NPC overrides (`grabSceneNode` 0x2fd949 and `dropSceneNode` 0x2fdbc5 until OG-161, `OnDespawn` 0x2fee69,
  `disable` 0x2fec29) reject instead of silently running the Character/LevelObject base.

## Not ported (remaining boundaries)

* AI: `_detect`, `attackTarget(LevelObject*)`, `triggerCombatSFX` and `clearOnAlert` are ported by
  OG-113 (AI.md). `attackTarget()` 0x2ff5d1, `acquireTarget`, `equipWeapon`, `freeze`, `flee`,
  `_arrest` and `die` are ported by OG-143 (COMBAT.md, `RetailNpcCombatBinding`). `isHostileTo`
  0x2fe0e9 is `retailNpcIsHostileTo` over the one `RetailFactions` (OG-181, COMBAT.md; its callers
  are unported). `notifyTargeted` 0x2fedad (the +312
  targetingCharacter producer) is in world_host_targets.cpp.
* `debug` is not ported. The session's host has the rest of the NPC's life (`OnDespawn`, `disable`, the Character vehicle
  transitions, `updateAnimation`, `updatePosition`, `initPhysic`; world_host_npc.cpp, world_host_npc_combat_binding.cpp).
* Retail level files (`*_gameplay.gmap`) were not replayed: their GOM load also creates the other
  object kinds, whose creators are unported. The pool-255 Load tail is reached only synthetically
  (every retail NPC metatype is pooled or scene-less).

# NPC scene setup and the pool-255 Load tail (OG-157)

* **Load tail** (`s_nodePoolID[type] == 255`). `Character::bindAnimation`
  0x2f23fd is the existing `RetailActorAnimationBinding` over the NPC's own
  clock and flags (AnimationInfo +164). It uses the Character catalogue
  (`RetailCharacterGlobals::animation`); a NULL catalogue throws. The steps
  then run in original order:
  1. The binding is recorded with `attachAnimation`, and the skin mesh with
     `attachSkinMesh` (FindAMesh).
  2. The `l_h_weapon-node` and `r_h_weapon-node` lookups.
  3. SetColor(node, ff3f3f3f, Color3).

  The NPC owns its scene operations and the binding.
* **`NPC::setupSceneNode` 0x2fd8bd** runs `LevelObject::setupSceneNode`,
  bindAnimation("Bip01-node", local AnimationInfo, node), SetColor(node,
  ff3f3f3f, 3), then the six words {AnimationInfo, root, skin mesh, shadow,
  left hand, right hand}. The local AnimationInfo is a `RetailNpcPooledAnimation`
  that `RetailNpcGlobals` owns.

  Native adaptation: the binding needs a live clock and flags word, which the
  original AnimationInfo does not have. The record therefore carries its own,
  and word 0 holds the record's binding instead of the animator pointer. The
  animator is retained by the scene's bound list, as the original's dropped
  local reference is. `NPC::grabSceneNode` 0x2fd949 (OG-161) rebinds the
  grabbing NPC's clock.

  A count below 6 or a NULL array throws (the original writes 6 words). In the
  world load, the first pooled NPC's setup at step 5 is the first bindAnimation,
  so it retains `s_timelineController`.
* **Host change.** `bindAnimation`, `sceneNodeFromUID`, `setColor` and
  `setupSceneNode` are removed. `animationScene(npc, scene)` must return the
  existing `RetailActorAnimationHost` over the genuine retained scene.
* **OG-112 replay.** The original captured bindAnimation as one endpoint, so the
  test's `LoadScene` host records the binding's operations as that single
  `bindAnimation` event. All 619 original cases and the 80 retail Load replays
  still match.

  The replay fixture (`Rig`) obtains its scene with the base grab, count 0 and
  no array. That is outside the original NPC domain (NPC::grabSceneNode passes
  6), so the fixture skips the setup for that scaffolding grab.

World-load evidence: WORLD_LOAD.md, "OG-157".

# NPC grabSceneNode / dropSceneNode (OG-161)

* **`NPC::grabSceneNode` 0x2fd949.**
  1. `LevelObject::grabSceneNode(6, &words)`. The original dereferences
     NULL words, so a grab that the base returned without pooling (scene
     present, no pool) throws. A NULL shadow throws for the same reason.
  2. Word 0 is the pool node's `RetailNpcPooledAnimation` binding, and word 1
     must be its root. The binding is rebound
     (`RetailActorAnimationBinding::rebind`) to this NPC's own clock and
     movement flags (`movementState().animation/.movementFlags`). This is
     the original's per-NPC AnimationInfo +164/+168, which the grab fills
     from the words. No scene operation is repeated.
  3. The binding and shadow (word 3) are recorded with `attachAnimation`,
     the skin mesh +172 is word 2, and then `shadow->setVisible(true)`.
  4. The hands +324/+328 are words 4/5.
  `grabbedAnimation()` exposes the record.
* **`NPC::dropSceneNode` 0x2fdbc5.** `LevelObject::dropSceneNode`, then
  stores of 0 to +164, +168, +172, +176, +328 and +324. Natively,
  `RetailCharacter::detachAnimation` (OG-164) zeroes the Character's
  AnimationInfo (+164, whose root is +168) and shadowNode (+176)
  unconditionally, then the skin mesh and hands are cleared. After a drop,
  `hasAnimationBinding()`, `animationBinding()` and `shadowNode()` read
  NULL, as the original's words do. Native adaptation: the binding returns to
  its record's dormant clock and flags, so a released pool node never drives
  this NPC. `~RetailNpc` does the same (the records outlive NPCs).
* **`~NPC` does not clear the Character words (OG-164).** NPC D2 0x2fdb78
  runs `NPC::clean` and `~Character`. Inside it, `~LevelObject` calls
  `LevelObject::dropSceneNode` directly (0x317330), never
  `NPC::dropSceneNode`, so +164/+176 are not zeroed. `~RetailNpc` therefore
  does not call `detachAnimation`. The pool-255 `~Character` shadow removal
  still sees +176 unless an earlier `NPC::dropSceneNode` zeroed it, as in the
  original.
* **Binding change.** `RetailActorAnimationBinding` now holds its clock and
  flags by pointer and has `rebind` / `boundClock` / `boundFlags`. Its
  select/advance behaviour is unchanged.
* **Evidence.**
  * `port/build/reviews/OG-161/h/og161_grab.py` runs the original
    `NPC::grabSceneNode`, `NPC::dropSceneNode`, `LevelObject::grab/drop`
    and the whole original SceneNodeManager. Three NPCs of one metatype
    share a 2-node pool, and `NPC::setupSceneNode` is the OG-157 word-layout
    endpoint.
  * `retail_npc_test` (`retail_npc_grab_original.inc`) replays the 13 steps
    with the real native setup: 14 states, 559 compared words (pool
    minimum/used/nodes, scene, AnimationInfo, root, skin, shadow and its
    visibility, hands, root visibility). Since OG-164, AnimationInfo, root and
    shadow are read from the Character itself (`animationBinding()`,
    `shadowNode()`), not from the NPC's grab record. Without the clear, step 3
    (the first drop) differs from the original. OG-164 reran a copy of the
    oracle (`port/build/reviews/OG-164/h`), and it regenerates both grab
    fixtures byte for byte.
  * Native-only checks: every grab rebinds to the grabbing NPC (6 grabs);
    every drop returns the binding; a grab with a scene present rejects.

## OG-194: the production NPC / Character host (HOST_INVENTORY.md K17)

`port/world_host_npc.h` / `.cpp`: `RetailWorldNpcHost` is the production `RetailNpcHost` and
`RetailCharacterHost` (it derives from `RetailAiBoundNpcHost`, whose AI / combat bodies run over the
K21 owners, the per-NPC `RetailAiNpcBinding` of `RetailWorldAi::npcView` and the per-NPC
`RetailNpcCombatBinding` the host owns; OG-245, HOST_INVENTORY.md K17). The
session's owners are read per call through `RetailWorldNpcSession` (`RetailWorldSessionNpcView`
over a `RetailWorldSession`); the other clusters are constructor parts (`RetailWorldNpcParts`: K21,
K19, K20 `RetailNpcSeatPart`, K29 `RetailNpcScriptPart`, K12 `RetailNpcSoundPart`, K13
`RetailWorldAchievements`). The file header maps every method to its body.

Ported here (no previous native owner):
  * `Character::updateAnimation` 0x2f3489 (`retailCharacterUpdateAnimation`): a NULL +168 root
    returns true (0x2f349a), then the binding's
    `advance` with the pose evaluator of its `RetailActorAnimationHost`, then WakeUp / linear velocity,
    +156 and the root's local (0, 0, 0). The scene node +16 is read only on the velocity path
    (0x2f35de). The byte +150 directional branch reads +56 / +60 (no native
    owner) and is rejected by `advance`.
  * `Character::initPhysic` 0x2f4465: `new PhysicAttributes(1, 0)` over the NPC's own owner identity
    (`RetailNpc::physicsIdentity`, OG-245) (`RetailWorldPlayerPhysics`, the
    same class the Player's K04 part uses), the K20 `SetPhysicInfo` for a Character in a vehicle, then
    `RetailActorPhysics::initializeLive` (category 2 for GetPlayer() + 4 == this, else 4).
  * `GameObjectManager::despawn` 0x316579 (`retailGameObjectDespawn`), the body of
    `GS3DStuff::forceDespawn(LevelObject*)` 0x2db721.
  * `GS3DStuff::SetMaterialType` 0x2dc0a5: `setRetailActorMaterialType` (OG-234): the type is the
    material's own SMaterial +4 word and the mesh nodes' +0x155 re-caches their draw pass, so the
    fade's 25 and `NPC::clean`'s 0 reach the renderer (MATERIAL_RENDERERS.md "Material type setter").
  * `Character::showBloodPuddle` 0x2f2cd9: blood off hides the shadow; blood on grabs and flags the
    puddle, adds it under the Character's root (`sceneNode->addChild(bloodPuddle)` 0x2f2d1c, the
    OG-244 nested scene edge, SCENE_GRAPH.md) and shows it, then `getAnimators().first` throws: the
    pooled scene's CGameFactory construction has no root animator (K01).
  * The LevelObject vt+0x58 `GetSpeed` slots (`retailLevelObjectGetSpeed`).

`RetailNpc` gained `storeFlags4` (displayOnMinimap's +4 store) and `ownAnimationScene` (the pool-255
Load tail's scene operations, read by updateAnimation for the pose evaluator).
`RetailNpcPathHost` is `RetailNpc::PathHost` (retail_npc.cpp) over this host's `randomPosition`.

Tests (`tests/world_host_npc.cpp`, `tests/world_host_npc_original.inc` from
`port/build/og194/og194_oracle.py`, original ARM execution under unicorn): displayOnMinimap 0x33e975
(32 cases), notifyTargeted 0x2fedad's EvNPC (12), the GetSpeed slots (8), initPhysic 0x2f4465 (4:
body definition, circle, filter, user data), showBloodPuddle 0x2f2cd9 (4) and despawn 0x316579 (16;
the 12 named / non-5-3 cases are replayed natively). With `--assets`, the world session runs with this
host as its NPC / Character host: the step-5 load binds every pooled AnimationInfo through the
production `animationScene` (31) and stops where the rig run stops (K21 AIManager, K22 spawn).

Composition into `RetailWorldSession` (OG-239 owners; `world_session.*` is not edited by OG-194):
  * `RetailWorldSessionOwners::characterHost` and `npcHost` stay; the application passes ONE
    `RetailWorldNpcHost` for both, built before the session over
    `RetailWorldSessionNpcView([&] { return session; }, &hud.minimap(), random)` (the CHudManager
    MiniMap is `RetailHud::minimap()` since OG-239) and `RetailWorldNpcParts` (K21 AIManager over the
    session's EventManager, `RetailAiEventManagerBinding(session.host().events())`; K19; K20; K29; K12;
    K13). The K13 part is the session's `achievements()` once the session composes the host itself:
    the session-internal form adds `RetailWorldNpcParts npcParts` (K21 / K19 / K20 / K29 / K12) to the
    owners, builds `npcView` / `npcHost` before `canonicalCreators` (`[this] { return this; }`,
    `&o.hud.minimap()`, `o.random`, K13 = `achievements()`), and replaces `o.characterHost` /
    `o.npcHost` with it in `RetailNpcCreatorOwners` and the Player's `RetailCharacterWorld`; both must
    outlive the loader (NPC D2 reaches the host).
  * `tests/world_host_npc.cpp` uses the first form; its K13 part is a facade-owned
    `RetailWorldAchievements` over the retail catalogue (the host exists before the session).

## OG-663: a dead driver's fade, and the particle nodes drawn beside it

**Recorded deviation: NPC +420 (`cleanTimer`) starts at -5000.** An unnamed NPC that is dead and down counts +420 up by
the frame time and fades with `alpha = clamp(int(+420 / 3000 * -255 + 255))`; at alpha 0 `GS3DStuff::forceDespawn`
removes it (`NPC::Update` 0x3007f4). From -5000 the corpse lies for 5 s and then fades for 3 s.

* The only function that gives +420 an initial value is `NPC::clean` 0x2fd869 (-5000). `NPC(int)` 0x2fe3c9, the
  Character and LevelObject constructors and `NPC::Load` 0x2fdcfd do not store it.
* `SpawnPoint::CreateAllSpawnInstances` 0x3065e5 calls `clean` on every NPC it makes (0x3066c0), and so does every
  return to the pool, so the street's NPCs always hold -5000 when they appear.
* `GameObjectManager::spawnNPCInVehicle` 0x316331 (the driver a car gets when the Player opens its door) and
  `SideMission::addNPC` 0x346f05 (through `spawnNPC` 0x316385) take a new object from `LoadGameObject` 0x315675 and never
  call `clean`. The object is a 456 byte `operator new` block (0x315728), which is the system's malloc: nothing clears
  it. The original therefore reads whatever the block held.

What that makes the original do depends on the word: 0 (memory the process has not used yet) starts the fade at once, so
the corpse is gone after 3 s; 3000 or more (a pointer or a float left in the block) removes it in its first frame; a
large negative number keeps it until something else despawns it; and a block that another NPC freed still holds -5000,
because `~NPC` runs `clean`. No value is the original's, so the port has to choose one. `RetailNpc` uses -5000: it is the
only value the game ever starts the count from, it is what every other NPC on the street has, and it is what a reused NPC
block holds. Before OG-663 the port stopped there with "NPC cleanTimer (+420) read before
clean wrote it.".

The other words that `RetailNpc` and `RetailCharacter` refuse to read before they are written (+240, +392, +404, +408,
+412, +416, +424, +428) are all stored by `NPC::Load`, and +268 by `LevelObject::Load` (0x3171e4), so an NPC that was
never cleaned has them.

**Particle nodes.** `collada::CParticleSystemSceneNode::render` 0x2ab179 is now one native function behind
`retailActorSceneNodeRender`, for the switch-off draw list and for the session's video driver: the active camera's view
matrix (the identity without a camera), `setTransform(WORLD, identity)`, `setMaterial(getMaterial(0))` and, only with
particles, one `drawVertexPrimitiveList` of `getRenderData`'s quads (0x2ab2a0). `RetailActorMeshDriver` has two new calls
for it, `activeCameraView` and `drawParticles`. A driver that does not implement them stops with an error that names the
node. The retail session reaches this with a burning or exploding car and with blood; its driver
(`RetailWorldSessionBoundary::ActorMeshDriver`) records the draw (`RetailVideoDriverMeshDraw::Source::actorParticles`) and
the switch-on frame draws the record in call order through `retailActorDrawListParticles`.

Tests: `retail_npc` (the constructor's value, and an uncleaned dead NPC: first faded frame after 5 s, despawn at 8 s),
`world_host_npc_assets` (the driver that `Vehicle::initializeDriver` spawns) and `retail_actor_scene_particles_assets`
(the driver calls, their order, the vertices with and without a camera, no draw without particles, and the conversion
against the switch-off list, for every retail particle scene).

## OG-760: where the original leaves its own memory (deviations)

At these places the original reads or writes memory that is not its own, or uses a value that it never wrote. Before OG-760
the port stopped the game there. Now it goes on with a defined result. Each deviation writes one line that begins with
"Deviation (reported once)" to the log the first time (retail_deviation_log.h). tests/retail_deviations.cpp covers them.

| Place | Original | Port |
| --- | --- | --- |
| Random walk of a car: nothing behind the edge that the last call chose (GetNextRandomPos 0x31cf74) | goes on with triangle 0xffff of buffer 0xffff, takes the word 256 KB past s_neighbors for a pointer and reads through it: a crash, or a walk over other data | the walk starts again from the triangle under the car, as its first call does, with the same one lrand48 roll |
| The same function: the hop over an edge without a neighbor (0x31d5ba) | reads s_neighbors[0xffff] | the car stays on its side and keeps the edge |
| GetRandomDestination 0x31aa5c for a caller that needs the triangle (no free car door, side missions): nothing scores below 1e9, which is 316 m for the range 0, 0 | returns the point (0, 0, 0) and leaves the triangle unwritten (0x31abd4) | the best triangle, however far |
| PhysicAttributes 0x31b29c: all 50 places of s_PoolID are taken | leaves the pool index unwritten (0x31b34c..0x31b362); the group index of its shapes is random, and the destructor clears a byte at a random place | the pool grows; each object has a group index of its own |
| AddCollisionShapes 0x31e284: a thirteenth cliff body | creates it, finds no free place of the 12 and loses it: it stays in the world for good | it collides as the others do and goes with them |
| The same function: a cliff outside the b2World (2000 m) | the shape gets no proxy, so nothing touches it | a body without a shape |
| CCustomSceneManager::OnRegisterSceneNode 0x2d7a59: a scene node in the list was destroyed after the list was made (OG-765) | calls vt+0x10 of the freed node (0x2d7a84..0x2d7a8a) | the node is left out of the picture |
| SaveGame::SampleAndSave 0x344820 and Preferences::SampleAndSave 0x3438e4: the file cannot be written (OG-765) | returns false (0x34486e, 0x34390a), and no caller in play reads it | the same; the old file stays as it was, and the log says why |
| GS3DStuff::checkForDespawn 0x2dd0c1: the car in which the Player sits burns and is far from the picture (OG-765) | asks whether the car is dead (0x2dd1b0) before it asks whether it is the Player's (0x2dd29c), so it gives the car back; Vehicle::OnDespawn 0x310e75 takes the car from the Player and leaves flag 0x400 and the vehicle camera, which then reads the scene that the car no longer has | the car stays until the Player has left it, as one that is not dead does |

Who can come there:

- The walk: a car whose AI starts while it stands off the road (pushed, parked or left there) on a cliff, a sidewalk or a
  building base. No walk that starts on a road or an intersection comes there, and no pedestrian does.
- The far destination: 392 triangles of the city, cliffs and building bases, are 316 m and more from every sidewalk. No road is.
- The pool: the street spawns at most 6 at a time, but mission objects come on top of it, so no limit of the game excludes
  50. The largest count in the script checks was 18.
- The cliffs: no triangle of the city needs more than 12 or has one outside the world (retail_asset_limits_assets).
- The destroyed scene node: a weapon button that is released in the frame in which the pause menu opens, near a police
  officer. GS3DStuff::updateVisibility 0x2dd7e1 makes the list (+0x3ac, bare pointers, 0x2dc20c takes no reference), and it
  runs only while the game's own state is on top. The world is still drawn while the menu fades in (350 ms, 0x2e2724), and
  the HUD, which is updated before the states, tells the officer that they are aimed at. NPC::equipWeapon 0x2fe269 then
  destroys the officer's old weapon with its scene (0x315f04). session_stress_assets makes this happen.
- The file that cannot be written: a full disk, a file without the right to write, or another program that holds it. The
  game saves when a mission starts and ends, when the player comes back or changes places, on the way to the main menu and
  when an option changes.
- The burning car: a car whose health is gone burns for 5 s before it explodes, and the Player can stay in it. The distance
  is measured from a point in front of the camera, so the camera of a cutscene, or a script that moves the car (MoveTo 24
  and a skipped CarDriveTo 52, both 0x33f0f9), puts it far from the picture. session_stress_assets makes this happen.

Two results are the original's own and no deviation. A pedestrian without a permitted edge, 316 m and more from every
sidewalk, sets out for the point (0, 0, 0); the port used to stop. `Ammo::drawNumber` 0x325edc paints the first five digits of
a reserve of six and more (0x325f18); the port used to stop there too.
