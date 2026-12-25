# AI controllers (OG-113)

Status: **implemented and original-verified for the listed functions**, in
`retail_ai.h/.cpp` with `tests/retail_ai.cpp` and the generated fixtures
`tests/retail_ai_original.inc` and `tests/retail_ai_npc_ops_original.inc`
(numbers only). Reference: the pinned Android `libsanangeles.so` (SHA256
`b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`); every
function below is `matched` in `config/functions.tsv`.

## The AI state machine

The AI "state machine" is the transition-table walk of the controllers, not
`ai/StateMachine.cpp`. That unit (already compiled into the native build from the
Win32-patched game source) is the application `GameState` stack
(`StateBase` push/pop/switch for GS3DStuff, menus, loading, fades); no AI
controller calls it, and reusing it here would be fabricated behaviour. The AI
transitions are:

* `NPCController::onEvent` 0x34228d: for EvNPC (16) whose npc (+12) is the
  controlled NPC, the first row `{from == state, condition == event state}` of
  the controller's `LocalTransitionList` calls the virtual `switchState(to,
  condition)` (vt+0xc) and stops.
* `VehicleController::onEvent` 0x342585: the same walk for EvNPCVehicle (19)
  on the controlled vehicle, calling `switchState(to)`.
* The ten tables are `AITransitionTables.h` (`civ_passive` 75 words,
  `npc_scripted` 12, `civ_agressive` 57, `gang_member` 3, `cop` 78, `swat` 3,
  `civ_vehicle` 36, `cop_vehicle` 45, `guard` 42, `scripted_vehicle` 21).
  Retail emits an internal-linkage copy per translation unit; each controller
  uses its own unit's copy (AIManager passes its copies of `civ_passive`,
  `npc_scripted`, `civ_vehicle`, `cop_vehicle`, `scripted_vehicle`; Cop, Guard
  and CivAgressive use theirs). The contents are identical; the native port has
  one `retail_ai::` constant per table, and the replay checks which table each
  controller holds.

## Ported functions

| Original | Native |
| --- | --- |
| `AIManager()` 0x340129 (attach 17, 18, 20, 21), `~AIManager` D2 0x340639 | `RetailAiManager` ctor / dtor |
| `addAI(NPC*, StateID)` 0x340455 | `addAI(RetailAiNpc&, state)` |
| `addAI(Vehicle*, StateID)` 0x340305 | `addAI(RetailAiVehicle&, state)` |
| `removeAI(NPC*)` 0x3407e5, `removeAI(Vehicle*)` 0x340671, `clean` 0x3406a9 | `removeAI`, `clean` |
| `onEvent` 0x340741 | `RetailAiManager::onEvent` |
| `NPCController` 0x34231d / 0x34228d / 0x342289 | `RetailNpcController` |
| `CivPassiveController` ctor 0x340c75, D2 0x340c35, `switchState` 0x340b6d, `onEvent` 0x340cd5 | `RetailCivPassiveController` |
| `CivAgressiveController` 0x340985, 0x340945, 0x3408a9, `onEvent` 0x34084d | `RetailCivAgressiveController` |
| `CopController` 0x341305, D2 0x340f49, `switchState` 0x341139, `onEvent` 0x341381, `s_hasAttemptedArrest` | `RetailCopController`, `RetailAiContext::hasAttemptedArrest` |
| `GuardController` 0x342221, D2 0x341d25, `onEvent` 0x341f31, `switchState` 0x3420cd | `RetailGuardController` |
| `VehicleController` 0x342819, D2 0x342a15, `onEvent` 0x342585, `getNextPoint` 0x34264d, `getNextWaypoint` 0x342515, `switchState` 0x3426b5 | `RetailVehicleController` |
| `CopVehicleController` 0x34185d, D2 0x341809, `switchState` 0x34171d, `onEvent` 0x341a3d | `RetailCopVehicleController` |
| `NPC::clearOnAlert` 0x2febc9 | `retailNpcClearOnAlert` |
| `NPC::attackTarget(LevelObject*)` 0x2fe339 | `retailNpcAttackTarget` |
| `NPC::triggerCombatSFX` 0x2fe615, `s_combatSXFTimer` | `retailNpcTriggerCombatSFX`, `RetailAiGlobals` |
| `NPC::_detect` 0x2ff181 | `retailNpcDetect` |

### Ownership and update rules

* AIManager has no update: controllers act only from events and from the
  calls the manager makes. `firstList` (+4) owns NPC controllers, `secondList`
  (+12) vehicle controllers; nodes are appended.
* `addAI(NPC*)` by NPC+428: 0 CivPassive(`civ_passive`), 1/2 CivAgressive,
  3 Cop (then `onEvent(EvWantedLevelChanged)` before the append), 5 Guard,
  6 CivPassive(`npc_scripted`); state 0 becomes 1 (Guard: 3). Any other value
  prints the invalid-type diagnostic and adds nothing.
* `addAI(Vehicle*)` by Vehicle+240: 3 CopVehicle (state 0 -> 1, then
  `onEvent(EvWantedLevelChanged)`), 0 Vehicle(`civ_vehicle`, 0 -> 1),
  6 Vehicle(`scripted_vehicle`, state unchanged, even 0); others add nothing.
* `removeAI`, EvNPCDeath 17 / EvNPCDespawn 18 (firstList) and
  EvVehicleDestroyed 20 / EvVehicleDeactivated 21 (secondList) delete the first
  controller whose target (+8) matches (its destructor detaches), then free the
  node. `clean` deletes every controller of both lists, then detaches the
  manager from 17, 18, 20, 21. The port applies a queue of pending detaches
  that is more than half full before each deletion (OG-678 below).
* `~AIManager` only frees the nodes (`_List_base::clear`): controllers are not
  destroyed and stay attached, and the manager does not detach. The native
  destructor releases the controllers without destroying them.
* `VehicleController::switchState(11)` with a driver ends with
  `AIManager::removeAI(vehicle)`, which destroys the running controller; it
  returns without storing the state. The VehicleController constructor runs the
  base `switchState` directly (0x34283c), so a CopVehicleController's initial
  state never reaches the cop arms.

## Required interfaces (no defaults)

* `RetailAiEvents` (EventManager attach/detach/raise; production binding
  `RetailAiEventManagerBinding` over the canonical `RetailEventManager`).
  OG-372: every original AI site reads `Application::GetInstance()->GetEventManager()`
  (+0x38) at the call (AIManager::clean 0x3406a9 at 0x34070c / 0x340710), so the
  K21 owner's binding resolves the session's EventManager per call. An AIManager
  built in one session (GS3DStuff::tearDown 0x2df424 builds it if nothing did)
  reaches the current session's EventManager later, never a released one.
  `RetailAiEvent` carries the AI event layouts (id, value at +8, subject).
* `RetailAiNpc` / `RetailAiVehicle`: every NPC/Vehicle call or field the
  controllers make, each naming its original address.
* `RetailAiWorld`: GetPlayer and its fields (+240, +312, +368, +372, getVehicle,
  GetPosition), WantedLevelManager (+8, `_processWantedLevel`), lrand48,
  `GameObjectManager` (spawnNPCInVehicle, Remove, Add), the addAI diagnostic.
  Since OG-121 the WantedLevelManager is ported (WANTED.md). Production binds
  `wantedLevel()` to `RetailWantedState::manager().level` and
  `processWantedLevel()` to `manager().processWantedLevel(host())`. The cops
  receive the EvWantedLevelChanged (23) and EvWantedEscaped (24) events that the
  manager raises through `RetailWantedHost::raise`.
* `RetailAiNpcBinding` binds the canonical `RetailNpc` (OG-112): path dispatch,
  wait, goToLocation, runToLocation, SetTarget, goToVehicle, enable, SetRotation,
  GetPosition, flags356/movementFlags, the weapon type, and the ported
  `clearOnAlert`/`attackTarget`; since OG-143 also `equipWeapon` 0x2fe269,
  `acquireTarget` 0x2fd839, `freeze` 0x2fe999, `flee` 0x2fea79 and `_arrest`
  0x2fd6c1 (over `combat(RetailNpc&)`) and `goToIdle` 0x2f1cfd
  (`RetailCharacter::goToIdle`). `RetailAiNpcBindingHost` keeps the unported
  callees required: `canSeeLevelObject` 0x317381,
  `GetNextRandomPos` 0x31cf75, scene visibility, `Character::show` 0x2f4659
  (production: `RetailCharacter::show`, OG-349),
  `getOutOfVehicle` 0x2f4ead, the Vehicle identity as `RetailNpcVehicle`, and
  EvNPC raising. `disable` reaches `RetailNpc::disable`, which still rejects
  (NPC::disable 0x2fec29 is unported).
* `RetailAiBoundNpcHost` is a `RetailNpcHost` whose `detect`, `attackTarget`,
  `triggerCombatSFX` and `removeAI` are bound to this port (`detect` through a
  `RetailAiDetectHost`: cinematic, the target's scene node, category, movement
  flags, vehicle and position, and the Player). Since OG-143 its
  `attackCurrentTarget` (`NPC::attackTarget()` 0x2ff5d1), `isTargetInRange`,
  `switchAnimation`, `goToCombatIdle` and `die` are bound too (COMBAT.md); the
  other non-AI members stay required.
  `_detect`'s vehicle redirect stores Character+260 directly
  (`RetailCharacter::setTarget`, not the NPC SetTarget override).

## Execution evidence

`port/build/reviews/OG-113/tools/og113_oracle.py` runs the original AI text
0x340094..0x342a5c and `IEvent::getEventID` 0x2d3c35 unmodified under unicorn
(copied OG-114/OG-115 harness). All eight AI units' static constructors build
their transition lists first, then the real `AIManager()` runs. NPC, Vehicle,
Player, Path, Weapon, WantedLevelManager, EventManager, GOM, operator new/delete
and the event destructors are recording endpoints over plain memory at the
original offsets; any other PC fails the run. `og113_gen.py` builds the case
catalogue and emits the fixture: per step, the ordered callee trace and the
state (both lists with each controller's type, state, transition table, Cop
+16/+20, Vehicle path/waypoint, CopVehicle +28; `s_hasAttemptedArrest`; the
wanted level; every NPC's flags356, movementFlags and target; every vehicle's
flags344, aiTarget and +776). Controllers are identified in order of first
appearance on both sides.

| Family | Cases |
| --- | ---: |
| addAI over NPC categories 0..7, -1 and initial states | 70 |
| EvNPC transition sweep (CivPassive, scripted, CivAgressive, Cop x 3 player/wanted/arrest variants; every condition leaving the state plus 0, 1, 5, 14, 21, 27) | 326 |
| Cop condition-21 arrest/target variants | 36 |
| Guard three-event chains from state 3 | 351 |
| EvPlayer 22 sweep (every NPC controller, riding, wanted, Cop distance, Guard visibility) | 280 |
| Wanted level 23/24 (Cop and CopVehicle, lrand bit) | 80 |
| Cop state 5/21 pursuit | 12 |
| EvNPCVehicle transition sweep (civ, scripted, cop vehicles; conditions leaving the state plus 0, 1, 5, 14, 23, 27) | 223 |
| Path following (looping, 0/1/3 waypoints, 5 events) | 6 |
| Driver exit (state 11: enabled, category, scene, 0x1000, constructor) | 33 |
| CopVehicle siren stop / deactivation / EvPlayer 22 | 2 / 36 / 120 |
| VehicleController EvPlayer 22 | 12 |
| addAI over vehicle kinds and states | 35 |
| Manager ownership (remove, 17/18/20/21, clean) | 10 |
| **Total** (240,665 fixture words) | **1,632** |

`og113_npcops.py` runs `NPC::clearOnAlert`, `NPC::attackTarget(LevelObject*)`,
`NPC::triggerCombatSFX` and `NPC::_detect` from NPC.cpp text (equipWeapon,
acquireTarget, SetTarget, raise, the timer, SoundManager playEx, the GOM list,
isInCinematic, canSeeLevelObject, `_arrest`, GetPlayer and acosf are endpoints;
soft-float division follows IEEE 754, including 0/0): 1,360 cases. 16 clear,
64 attack (flag words, current/argument/acquired targets), 342 triggerCombatSFX
(sound types 0..8, timer edges including signed times, random draws) and 938
_detect (cinematic, target kind none/no scene/NPC/riding NPC/Player/vehicle,
flags 0, 0x100, 0x200, 0x300, 0x308, 0x240, 0x800000, positions near / in the
cone / behind / out of radius / arrest range / a zero front vector, visibility,
category 3, the Player's sign bit). The `playEx`
arguments `(id, 0, false, 1.0f, 0, true, 1.0f, 0)` and SoundManager+0x8c set
during the call are compared against `RetailAiCombatSfxHost::playSound`'s
contract.

Projection rules: `new`/`delete`, list-node allocation and `Path::getWaypoint`
(a plain read; `RetailNpcPath` is not virtual) are not traced; the lists and the
resulting drive points are compared instead. Event objects are read at the
original offsets; EvPlayer is 12 bytes, so GuardController's unconditional EvNPC
reads of an EvPlayer see no npc (the harness event has a zero +12 word).

## Vehicle binding (OG-142)

`RetailAiVehicleBinding` (retail_ai.h) is the `RetailAiVehicle` the vehicle
controllers drive, over a canonical `RetailVehicle`:

| `RetailAiVehicle` | `RetailVehicle` (original) |
| --- | --- |
| `object`, `position` | the vehicle as LevelObject, `getPosition` (vt+0x30) |
| `kind240`, `flags344` | `kind240()`, the live `aiFlags()` word (+240 / +344) |
| `aiTarget` / `setAiTarget` | +140 (`aiTarget`/`setAiTarget`) |
| `unknown188`, `unknown780Value`, `setAiSpeed` | +188 (max speed), +780, +776 |
| `pathToFollow`, `setCurrentWaypoint`, `isLoopingOnPathToFollow` | 0x307f29, 0x307f31, 0x307f85 |
| `wait`, `freeze`, `flee`, `driveToLocation`, `clearOnAlert`, `stopSiren` | 0x307ed5, 0x307f05, 0x3093c5, 0x3093f1, 0x3108d5, 0x308171 |

`RetailAiVehicleBindingHost` keeps `driver` (+696 as the NPC),
`Vehicle::setDriver` 0x308e49 and `GetNextRandomPos` 0x31cf75 required. The
vehicle raises `EvNPCVehicle(type, this)` through
`RetailVehicleHost::raiseVehicleEvent`; a host bound to the AI forwards it as
`RetailAiEvent(19, type, vehicle)` to the same `RetailAiEvents`, so the
controllers' synchronous transitions change the vehicle in the middle of
`_processAIFlags`, exactly as `EventManager::raise` does.

Evidence: `retail_vehicle_test` (VEHICLE.md, OG-142) runs `AIManager::addAI`,
`VehicleController` and `CopVehicleController` of this port over the binding
against the original AIManager/controller/EventManager/Vehicle code executed
together under unicorn (civ path following and freeze, civ flee with sensor
braking, cop pursuit with siren, target loss, wait and resume).

## Native adaptations (checked)

* Original NULL dereferences throw: GetPlayer NULL where the original reads
  through it, `spawnNPCInVehicle` NULL, an NPC without a weapon, lrand48 pools
  in tests. A guard who looks for the car the Player no longer has does not
  throw (OG-704 below).
* `CopVehicleController::onEvent` continues after the base `onEvent`; a base
  transition to state 11 would destroy the controller first. No `cop_vehicle`
  row reaches 11, so the use-after-free is unreachable in retail; the port
  keeps the original order.

## Not ported (remaining boundaries)

* `NPC::attackTarget()` 0x2ff5d1, `_arrest`, `equipWeapon`, `acquireTarget`,
  `freeze` and `flee` are ported by OG-143 (COMBAT.md): `RetailAiBoundNpcHost`
  binds `attackCurrentTarget`, `isTargetInRange`, `switchAnimation`,
  `goToCombatIdle` and `die` (final) through `combat(RetailNpc&)`, and
  `RetailAiNpcBinding` runs the ports; `RetailAiNpcBindingHost` replaced its
  six combat requirements with `combat(RetailNpc&)`. `canSeeLevelObject`
  0x317381 remains a binding-host call.
* `acosf` / `sqrt` run on the host CRT on both sides; the _detect cases keep the
  cone angle away from the 1.5 rad threshold, so bionic ulp behaviour is not
  established here.
* `RetailAiVehicleBinding` (OG-142, below) binds `RetailAiVehicle` to the
  canonical `RetailVehicle`; `Vehicle::setDriver` 0x308e49, the driver as NPC
  (+696) and `GetNextRandomPos` 0x31cf75 remain binding-host calls.
* SWAT and gang-member tables exist but no controller constructs them in
  retail (`addAI` has no such arm).
* OG-209 (below): `RetailWorldAi` is the production AIManager owner; the Script
  VM's `aiAddNpc`/`aiAddVehicle`/`aiRemoveNpc`/`aiRemoveVehicle` host calls
  (SCRIPT_VM.md) map one-to-one onto its `manager()` `addAI`/`removeAI` over
  its `npc` / `vehicle` views.

## Production owner and hosts (OG-209, HOST_INVENTORY.md K21)

`world_host_ai.h` composes the AI into the world:

* `RetailWorldAi` owns the AIManager. `AIManager::getInstance` 0x2dbae9 is a
  guarded function static (`_ZZN9AIManager11getInstanceEvE3aim`): the first call
  runs `AIManager()` 0x340129 (attach 17, 18, 20, 21 on
  `Application::GetInstance()->GetEventManager()`) and registers its D1 at exit;
  later calls return it. `manager()` reproduces that (lazy construction, one
  instance, the attaches in order). `GS3DStuff::unload` 0x2de944 and
  `GS3DStuff::tearDown` 0x2df426 call `getInstance()->clean()` 0x3406a9 before
  `GameObjectManager::Clear`; `clean()` is that call (the instance stays
  detached afterwards, as in the original). Native lifetime: the EventManager
  is the world session's (`RetailSessionHost::events`), so the owner is built
  before the session and destroyed after it.
* It is OG-201's `RetailSpawnAiBindings` (the K22 spawn host and OG-197's
  `Vehicle::clean` use it) and owns one `RetailAiNpcBinding` /
  `RetailAiVehicleBinding` per live object (keyed by identity, checked with the
  object's `weak_from_this`; a view of a dead object is retired, never reused,
  and dropped by `clean()`).
* `RetailWorldAiWorld`, `RetailWorldAiVehicleHost`, `RetailWorldAiNpcHost`,
  `RetailWorldAiCombatSfx` and `RetailWorldAiDetect` implement the 38 K21
  methods (HOST_INVENTORY.md lists the owner of each).

Ported here (`world_host_ai.cpp`):

* `GameObjectManager::spawnNPC(int, int, int)` 0x316215: metatype -1 draws
  variant (`lrand48() % 2`, only when -1), chance (`lrand48() % 100`, only when
  -1) and a roll (`lrand48() % 100`) and maps them to metatypes 54..168 or -1
  (the unsigned `roll - base` compares of the original), then
  `SpawnGameObject` 0x315a15 (`RetailGameObjectManager::spawnGameObject`).
* `GameObjectManager::spawnNPCInVehicle` 0x316331: `spawnNPC(metatype,
  behavior, -1)`, vt+0x18 `OnSpawn`, `Character::initInVehicle` 0x2f48b1 (the
  Vehicle's K20 seat view), `AddGameObjectOfType(s_type[npc +36])`.
* `Vehicle::setDriver` 0x308e49: `+696 = driver`; for a non-NULL driver that is
  not the Player (`Character::isPlayer` 0x2f1999), `+968 = GetMetatype()` and
  `+972 = Character +240`. The +696 store is `RetailVehicle::setDriver` (with the
  driver's physics identity); +968 / +972 are `RetailVehicle::setDriverRecord`
  (Tuning `driverMetatype` / `driverBehavior`, the words Vehicle::Load writes).

Dependencies (`RetailWorldAiDependencies`, each the named original call): K17
NPC combat context, `Character::show` 0x2f4659 (`RetailCharacter::show`, OG-349), `Character::getOutOfVehicle`
0x2f4ead; K20 the Vehicle as an NPC's seat (`RetailNpcVehicle`) and OG-201's
`RetailSpawnSeatVehicles`; K04 `RetailPlayerObjectHost::vehicleObject` (PlayerTest
+312 / +368 hold vehicle names natively); K45 the RetailHeightController behind a
Vehicle's PhysicAttributes; `LevelObject::canSeeLevelObject` 0x317381 (shared
with K10's `RetailVehicleHost::canSeeLevelObject`; its
`PhysicAttributes::IntersectSegmentWithHeightMap` 0x31da29 / 0x31b9a9 has no
native owner); K12 the combat SFX `playEx`. `WantedLevelManager::
_processWantedLevel` 0x342e05 needs the session's WantedLevelManager (bound to K32 since OG-240), so it is
an owner accessor (`RetailWorldAiOwners::processWantedLevel`).

Evidence: `port/build/og209/og209_oracle.py` runs the original getInstance,
addAI (both overloads, every kind / category, states 0 and 4), removeAI, spawnNPC
(403 cases), spawnNPCInVehicle, Vehicle::setDriver, Character::isPlayer,
ScriptManager::isInCinematic and ISceneNode::isVisible under unicorn and writes
`tests/world_host_ai_original.inc` (468 rows); `world_host_ai_test` runs the
production owner and hosts against it. With OG-197 the retail world load
(`retail_world_session_assets`) passes step 5's spawn-pool cleans over this
owner (the K17 rig answers NPC::clean's removeAI over it), and runs
spawnNPCInVehicle(48, -1) end to end over the retail metatype catalogue (SpawnGameObject through the
session's creators, OnSpawn before initInVehicle's seat calls, AddGameObjectOfType(s_type[48] = 5)
after them, against the oracle's order) and stops at step 9's
K13 `RetailWeaponHost::recordWeapon` (WeaponManager::init).

## CityPlayback fight opponents (OG-415)

The CityRender fight opponents and the payphone attacker run the NPC melee AI of this document's
`RetailAiNpcCore` / `RetailNpcCombat` functions instead of the old `pursueMeleeTarget`
approximation: NPC::Update 0x2ffe0d's combat subset (the get-up at 0x2ffeb8, the animation
advance and switchAnim at 0x2fff0c, triggerCombatSFX and NPC::attackTarget() at 0x300206),
`retailNpcAttackTarget` (NPC::attackTarget(obj) 0x2fe339) and `retailNpcAttackCurrentTarget`
(0x2ff5d1). The adapter is `MeleeNpc` in city_view.cpp; it is not the world session's
`RetailAiNpcBinding`. COMBAT.md (OG-415) lists the original logic and the deviations (OG-423 replaced
opcode 46's clear semantics and the nearest-hostile target choice; the guards' AIManager is below).

OG-422: the opponents are armed as in the original. NPC +392 is the record's weapon (field 10) or
the value an NPCWeapon (82) set this session (`CityPlayback::npcWeaponTypes`, applied by
`CityPlayback::setNpcWeapon` where the script runs it). NPC::attackTarget(obj) equips that weapon
at once, NPC::attackTarget() switches to Fists inside 150 cm and back to the gun beyond, and shoots
in the 800..1200 cm band through Character::shoot, LevelObject::CastRay and Character::shooted.
COMBAT.md (OG-422) lists who is armed in each scripted fight and the remaining gaps (nothing drawn
for the gun, flash, traces or hit warning; no car body in the ray world). (OG-423 supersedes the note
that these opponents are not AIManager controllers; see below.)

### OG-423: the fight NPCs' AIManager and opcode 46

* Enable 0x33b490 calls AIManager::addAI(NPC*, 0) 0x340455 for an NPC whose +428 is neither -1 nor 6
  (addAI(NPC) call sites in Script::executeCommand: 0x33b0e2, 0x33b148, 0x33bdae, 0x33c87e, 0x33cc20,
  0x33cdd4). The fight records give +428 6 (Loco_00..07, Juan_00, LC_00, the Yakuza and Mafia men: no
  controller) or 5 (LocoGuard_00..03: a GuardController in state 3). `CityPlayback::spawnFightOpponent`
  now does the same through `CityFightAi` (city_view.cpp): its own RetailEventManager, the production
  `RetailAiEventManagerBinding`, a `RetailAiWorld` and the ported `RetailAiManager`, so the guards run
  the ported `RetailGuardController` (retail_ai.cpp), not a copy. Each controller drives its NPC
  through `CityFightAi::Npc`, a `RetailAiNpc` resolved by name in the playback that raised the event
  (CityPlayback copies share the manager); the operations no fight NPC reaches throw (wait, flee,
  freeze, goToVehicle and the rest). A respawn drops the NPC's earlier controller (removeAI 0x3407e5);
  `~CityFightAi` runs AIManager::clean 0x3406a9.
* GuardController::switchState 0x3420cc, state 3: clearOnAlert (0x3420ee), goToIdle (0x3420f4),
  SetTarget(the player's vehicle when PlayerTest +0xf0 has 0x400 and getVehicle answers one, else the
  player) through vt+0xdc, +356 |= 0x80. State 8: NPC::attackTarget(target) (0x3421d4). State 10:
  +356 &= ~0x40, then runToLocation(player) unless the weapon type is 8. The ctor clears 0x40000,
  attaches 16 and 22 and enters state 3.
* The EvNPC raises of the fight bodies (`MeleeNpc::raiseNpcEvent`) reach the controllers:
  NPC::notifyAttacked 0x2fed45 (SetTarget(source), then EvNPC 9; called by NPC::applyDamage 0x2fed91
  from Character::punched / shooted), NPC::_detect 0x2ff181 (`retailNpcDetect`: EvNPC 18 for the target
  in sight within the search radius, 4,000,000 cm^2, and inside the facing cone, acos <= 1.5 rad, or
  within a quarter of the radius; 19 when it is lost), clearOnAlert's 19, Character::punched's 8 and
  setHitByCar's 21. NPC::Update runs _detect while +356 has 0x80 (NPC.md step 6), before the animation
  step and the attack branch (`updateMeleeNpc`).
* The transitions that matter (`retail_ai::guard`): 3, 10, 2 and 1 go to 8 on EvNPC 9 or 18; 8 goes to
  10 on 19 and to 2 on 26; 10 goes to 2 on 1; 2 goes to 1 on 5; 1 goes to 3 on 1. OG-439: EvNPC 26, 1 and 5
  are raised by `updateMeleeNpc` as NPC::Update raises them, so states 2 and 1 are reached (below).
* OG-439, the guard's give-up. `build/reviews/OG-439/scripts/evnpc_raisers.py` lists every EvNPC
  construction in libsanangeles.so (the GOT slot 0x4b06f8 of the EvNPC vtable 0x4aa120): 26 only at
  0x3003e4 (NPC::Update step 3), 5 only at 0x30027c (the wait branch), 1 at 0x300848..0x300874 (the
  movement branch's arrival) and in Character::exitVehicle 0x2f612a (category428 <= 2 only, never a
  guard). In `updateMeleeNpc` (NPC.md Update steps):
  * step 3 (0x2ffe94): NPC::isOutsideSearchRadius 0x2fd565 (+428 5, the NPC farther than sqrt(+388) =
    2000 cm from its +360 origin) with a typed weapon whose Character::isTargetInRange 0x2f3d41
    (float(range * 2), float(cone)) fails raises 26 (state 8 to 2);
  * the movement branch (0x300504, +356 & 3): turnToward(the destination), +149 = 1, and within the
    setDestination limit squared (+0x78, 100 cm): +356 &= ~3, NPC::Stop 0x2fd821 (Character::Stop
    0x2f1d3d: mode byte 1, getSpecificAnimation(212), 41 civil_man_walk_to_idle in context 1) unless
    0x400000, +356 |= 0x4000, EvNPC 1 (10 to 2, 1 to 3), Character::startTurn(8) (a fight NPC's +272
    direction is zero: no turn);
  * the wait branch (0x30022a, +356 & 8): +352 += elapsed; +352 / 1000 > +348 raises 5 (2 to 1), then
    +356 &= ~8.
  * `CityFightAi::Npc::wait` is NPC::wait 0x2fd735 (alive: setAnimation(165 specific, loop), +352 = 0,
    +348 = duration, +356 = (+356 & ~0x17) | 8). 0x40 survives it, so a guard sent to state 2 by EvNPC
    26 keeps attacking in place (the attack branch has precedence) until NPC::_detect's 19 clears 0x240.
  * The give-up in play: a player who gets more than 2000 cm from an attacking guard is lost (19, state
    10: run to where the player was); at that spot EvNPC 1 (state 2, wait 5 s, 6000 ms by the integer
    division), then 5 (state 1: run back to +360, +356 |= 0x80000), then 1 at the post (state 3:
    clearOnAlert, goToIdle, target the player, 0x80). NPC::_detect keeps running (0x80 is never
    cleared), so the player in sight again re-acquires the guard (18, state 8) from 2, 1 or 3.
  * GuardController::onEvent 0x341f31 calls NPCController::onEvent first (bl at 0x341f38), so its EvNPC 1
    test `state == 1` (SetRotation(+372), clear 0x80000) runs after the 1 to 3 transition and never
    passes; `rotation372` stays unported.
  * Deviation: NPC::Update step 4's CheckDestination (LevelObject::canGoToPoint, a Box2D ray) has no
    Box2D world in CityPlayback; the adjusted destination is the destination, as step 4 sets it in a
    cinematic. The root motion still stops at walls (crossesWall).
  * `CityPlayback::clearFightOpponents` replaces every `locoOpponents.clear()` (vulkan.cpp): the
    opponents and the playback's AIManager go together (NPC::clean 0x2fd869 calls removeAI), so no
    stale controller is kept.
* GuardController's 0x80 blocks only NPC::attackTarget()'s distance gun switch after a switch to Fists.
  NPC::attackTarget(obj) (state 8, opcode 46, ActorAttack) always calls equipWeapon(false, false),
  which draws the record gun. So an armed guard draws its Beretta when state 8 starts and shoots while
  the player approaches through the 800..1200 cm band, but a guard that switched to Fists within
  150 cm keeps Fists (and runs) until the next attackTarget(obj).
* `CityFightAi::World`: the player's car has no LevelObject in CityPlayback, so getVehicle answers the
  player (as MeleeNpc::objectVehicle does) and the riding target is the player either way. PlayerTest
  +240 is the player's Character +236 word: the seat bit 0x400 and (OG-532) the player's Character clock word, whose
  bit 31 the 164 get-up sets, so _detect's arrest test passes in the get-up (WANTED.md "OG-532"). ScriptManager::isInCinematic answers false: updateLocoFight runs
  only outside the cinematics.
* Opcode 46 0x33ac02 is `CityPlayback::factionsAttack` (COMBAT.md OG-423).
* OG-438: script 27's allies LC_00 and Juan_00 (+428 6) are CityPlayback fight bodies with no controller (Enable
  adds none for 6); opcode 46 and NPC::Update's attack branch drive them (COMBAT.md "Script 27's allies").
* OG-447: the player's lock is PlayerTest's: the punch press (PlayerTest::attack 0x305a1d -> acquireTarget 0x3035d1)
  takes PlayerTest::getAttackableTarget 0x303315's choice (the shared `retailPlayerGetAttackableTarget`: s_type 5,
  NPC::isTargetable, on screen through the camera frustum, NPC::isHostileTo unless Fists, Fists within twice the
  range, the best front / distance score); the lock button (toggleLock 0x301359) only releases it. An ally (+4 0x240,
  no bit 2) is never locked, and Character::punch's filter (`retailCharacterPunchTarget`, 0x2f71cc) keeps the
  player's punch off him: the player's punch on an NPC raises NPC::notifyAttacked (its EvNPC 9 to a GuardController)
  only through that filter (COMBAT.md "The player's lock and punch (OG-447)").
* OG-444: `CityPlayback::detachedCopy` gives a test step's copy (the script 36 harness's `isolatedFight` and
  `secondFight`) its own AIManager, so the copy's updates cannot reach this playback's controllers. A RetailAiManager
  is not copyable, so a playback whose AIManager holds a controller is refused (logic_error) rather than shared.

## CityRender's vehicle controllers (OG-441)

CityRender's race rival (script 33, `Race::addOpponent`: RaceDriving) and the Cooper (script 26,
`VehicleChasePlayer`: state 8) are driven by `RetailVehicleController` over `RetailAiVehicleBinding`, owned by
`CityVehicleWorld::Impl::Ai` (city_vehicle_physics.cpp): the vehicle half of AIManager for one CityRender vehicle
world, with its own `RetailEventManager`. CityFightAi (OG-415 / OG-423) keeps the NPC half; the original has one
AIManager for both (deviation). The bound callees, deviations and evidence are in VEHICLE.md "OG-441".

## SpawnPoint cops and gang members (OG-524)

`CityPlayback::addPedestrianAi` now gives the SpawnPoint pedestrians with NPC +428 1 / 2 / 3 their
`RetailCivAgressiveController` (1 and 2) and `RetailCopController` (3) (AIManager::addAI
0x340455) on the session's one AIManager, beside OG-501's CivPassiveControllers. The controllers reach their NPC
through `CityPedestrianAi` (SetTarget, attackTarget, runToLocation, clearOnAlert, canSeeLevelObject; goToVehicle
runs `npcGoToVehicle`, WANTED.md "OG-595"), and `CityPlayback::updatePedestrian` runs NPC::Update's _detect, attack branch, run arrival and wait end
for them. EvWantedLevelChanged / EvWantedEscaped reach the cops through `CityWantedHost::raise`. Original addresses,
the port, evidence and the open items (CopVehicleController, the arrest and busted flow): WANTED.md "OG-524".

## OG-533: the guards and the remaining CivAgressiveController paths

Re-checked against the arm1136jf-s text of libsanangeles.so (`build/reviews/OG-533/arm`). `RetailCivAgressiveController`
and `RetailGuardController` (retail_ai.cpp) already follow every branch. OG-533 adds no second implementation and
changes no controller code. It adds direct checks of each path to `retail_ai_test` (`runOg533`, tests/retail_ai.cpp)
next to the OG-113 oracle replay.

* Tables. The static initializers build the Transition objects from .rodata. CivAgressiveController's list
  (0x3409e4: base 0x4b0048 + 0xfff801bc = 0x430204, 57 words) and GuardController's list (0x43057c, 42 words) are
  word-for-word `civAggressiveWords` and `guardWords`. Every controller TU holds its own copy of every list: the
  GuardController ctor's Transition (slot 0x4ba938) points at GuardController.cpp's copy (0x341da8: 0x4b0048 +
  0xfff81ccc = 0x431d14, 42 words), and 0x43057c is CivAgressiveController.cpp's copy. Both copies hold the same
  words.
* CivAgressiveController::onEvent 0x34084d. It calls NPCController::onEvent 0x34228d first (the EvNPC table walk
  keyed on +8 and +12). Then, only for id 22 (EvPlayer), it switches on the event's +8:
  * 9 (0x34088a): SetTarget through vt+0xdc, with GetPlayer()->getVehicle() (PlayerTest vt+0x1c). There is no NULL
    test on GetPlayer.
  * 10 (0x340872): SetTarget(GetPlayer() + 4), or NULL when there is no player.
  * Neither case tests the state. CivPassiveController, by contrast, retargets only in state 8.
* CivAgressiveController::switchState 0x3408a9 (it ignores the condition):
  * 1: goToNextPoint(false).
  * 2: wait(2).
  * 6: attackTarget(GetPlayer() + 4, or NULL).
  * 8: attackTarget(Character +260).
  * Then +4 = next for every state.
* The ctor 0x340985 calls goToNextPoint(false) only for state 1, before it attaches 16 and 22. D2 0x340945 detaches
  16 and 22.
* The cycle the table gives (rows 1,8,6; 6,1,8; 8,13,1; 1,6,2 / 1,7,2; 2,5,1): state 1 walks; EvNPC 8 (Character::
  punched) attacks the player in state 6. EvNPC 1 moves to 8, which attacks the +260 target. EvNPC 13 goes back to 1.
  EvNPC 6 / 7 (wait 2 s) leads to state 2, then EvNPC 5 returns to 1.
  * 8 re-attacks its target on 11, 12 and 21.
  * EvPlayer 9 / 10 retarget the car or the player in any state, so the next re-attack in 8 follows the player in
    and out of the car.
* GuardController (0x342221 ctor, 0x3420cd switchState, 0x341f31 onEvent, D2 0x341d25). The ctor clears +356 0x40000
  (literal 0xfffbffff), attaches 16 and 22, then calls switchState(3, 19). The switchState jump table is at 0x431814:
  * 1 (0x3421aa): runToLocation(+360), then +356 |= 0x80000.
  * 2 (0x3421da): wait(5).
  * 3 (0x3420ec): clearOnAlert, goToIdle, SetTarget(the riding target), +356 |= 0x80.
  * 8 (0x3421cc): attackTarget(+260).
  * 10 (0x342146): +356 &= ~0x40, then runToLocation(the riding target's position) unless the weapon type is 8.
* GuardController onEvent, EvPlayer 9 / 10: canSeeLevelObject(GetPlayer()->getVehicle(), (0, 0, 0)).
  * The target is SetTarget(car) for 9 and SetTarget(player) for 10.
  * Seen: +356 |= 0x80.
  * Not seen: +356 |= 0x180, then switchState(3, 19).
* GuardController onEvent, EvNPC tests on the event's +12 (applied to every event, after the table walk):
  * 5 in state 1 clears 0x10000.
  * 21 retargets to the riding target.
  * 1 in state 1 would call SetRotation(+372) and clear 0x80000. It cannot fire, because the 1 -> 3 row has already
    run.
* `runOg533` checks these paths in 173 named checks over the OG-113 fixture's recording world:
  * every switchState case;
  * the ctor and D2 call order;
  * the 8 -> 6 -> 2 -> 1 cycle and every other CivAgressive row;
  * EvPlayer 9 / 10 / other values in states 1, 2, 6 and 8, with no car and with no player;
  * the guard give-up cycle 3 -> 8 -> 10 -> 2 -> 1 -> 3 and every other guard row;
  * weapon type 8;
  * riding;
  * EvNPC 5 / 21 / 1;
  * EvPlayer seen and not seen.
* 13 mutations of retail_ai.cpp (`build/reviews/OG-533/scripts/mutate.py`) each fail a named OG-533 check
  (`build/reviews/OG-533/logs/mutations.log`).
* CityRender. The guards are the fight NPCs' GuardControllers (OG-423 above). No SpawnPoint metatype has +428 5,
  so `addPedestrianAi` refuses it (OG-524 retail pin). The gang members' CivAgressiveControllers are bound through
  `CityPedestrianAi` (goToNextPoint, wait, SetTarget, attackTarget). No CityRender smoke yet drives a gang member
  through EvPlayer 9 / 10 or the 8 -> 6 -> 2 -> 1 cycle. The smoke wiring in city_view.cpp / vulkan.cpp is the OG-533
  follow-up (`build/reviews/OG-533/notes.md`).

## OG-693: the Player's stale driver word (deviation)

Vehicle +696 is the driving Character. Only the Vehicle constructor and `Vehicle::setDriver` 0x308e49 write it. The
Player is stored there by PlayerTest::updateCarInteraction case 5 (0x3042c8), and every ordinary exit clears it through
`Vehicle::stopDriving` 0x309189: leaving (CDrivingControlHandler, state 8), being thrown out (0x2f4d6e, state 14),
teleportTo 0x304968, Vehicle::disable 0x3110fc, Vehicle::explode 0x313260, death water 0x3144a6, ~Vehicle 0x311454 and
the Script commands. Two paths take the car from the Player without it:

* `PlayerTest::Respawn` 0x3049e5, after a death or an arrest in the car: 0x304a7c is setVehicle(NULL), which stores
  +192 and nothing else;
* `Vehicle::OnDespawn` 0x310e75: 0x310f88, the same setVehicle(NULL).

The car keeps the Player in +696, goes to the SpawnPoint pool with it (OnDespawn, Vehicle::init 0x30fedd and
SpawnPoint::spawn 0x3067d5 do not touch the word) and comes back as an AI car. What the original does then, when a
police car stops at the end of its drive (EvNPCVehicle 19, value 23, CopVehicleController::onEvent 0x341bc4..0x341c40):

* +4 bit 0x80 of the Player on foot is clear, so vt+0x78 `Character::disable` 0x2f19b9 runs on him: his scene is
  hidden, his body and PhysicAttributes are deleted (Character::clean 0x2f3039) and he moves to GameObjectManager
  list 2, the disabled objects;
* setDriver(NULL) follows, and nothing on this path enables him again.

The original does not stop with an error, but the Player disappears from the running game. The native port stopped at
the same read (`RetailWorldAiVehicleHost::driverNpc`: the word is not an NPC).

The port does not reproduce this. `retailVehicleReleasePlayer` (world_host_ai.h) runs Vehicle::stopDriving on a car
whose +696 is the Player, in the two places that leave the word behind: the session's PlayerTest::Respawn
(`RetailWorldSession::PlayerRespawn`, which GSFailure::update and SaveGame::LoadAndApply call) before the original body,
and `retailGameObjectDespawn` before OnDespawn. An NPC driver is left alone. The `driverNpc` stop stays: with the word
cleared, a Player there is a new error and not this one.

While the Player really drives, no controller meets him: Vehicle::startDriving 0x311149 raises EvVehicleDeactivated
(21), on which the AIManager removes the car's controller, and clears +344 bit 0x800, without which processAIFlags
raises nothing. The state-11 read of VehicleController::switchState (0x3426ee) needs the scripted table's state 8, which
only Script opcode 37 and Character::switchMoveAnimation 0x2f6a50 set; both seat an NPC as +696 and set 0x800, so a
Player who takes that car afterwards removes the controller through event 21 before he becomes +696.

The word has a second native copy, the contact record's driver: ContactListener::Add reads +696 itself (0x320922,
0x320940) to credit the Player with a victim of the car he drives (0x320bb8). `RetailVehicle::stopDriving` cleared
only the first, so a car the Player had left still counted as driven by him; its setDriver(NULL) now clears both.
`world_host_npc_assets` checks both releases and an ordinary exit through the session. The table of every +696 reader is in the ticket's notes.

## OG-726: a police car whose pursuit is called off as it sees the Player (deviation)

`Vehicle::_processAIFlags` 0x312081 raises EvNPCVehicle 18 (0x31293c) when a pursuing car sees its target for the first time.
Every receiver runs inside that call, and `WantedLevelManager::onEvent` 0x343141 is the first of them. With PlayerTest +428 (the
player context) 1 it sets the wanted level to 0 after every event (0x3431c0). If the level was above 0, `_processWantedLevel`
0x342e05 raises EvWantedEscaped (24), and `CopVehicleController::onEvent` 0x341a72 answers with `Vehicle::clearOnAlert`
0x3108d5: siren off, +140 = NULL. Back in `_processAIFlags` the car starts its siren again and reads the target's vtable
without a test (0x31296c, 0x312aca or 0x312aec, by the bits 0x200000 and 0x100000 of +344). Executed under unicorn
(`build/reviews/OG-720/review/arm/og726_oracle.py`): the original reads address 0 for context 1 with a wanted level above 0,
and returns for context 0 or level 0.

Context 1 is the prison (scripts 46 and 48 to 51). Entering it resets the level, no command of these scripts sets a level above 0, and every event sets it back
to 0, so the case is rare. What remains is a shot within 30 m of a police car: event 22/2 reaches the level manager first and the police car's
controller raises the level to 1 after it. Twelve automated runs of these scripts with fights and shots (60000 frames) never kept a level
above 0. The crash was met in a run whose test probe had set the level to 1.

Deviation: when the target is gone after event 18, `RetailVehicle::processAIFlags` skips the rest of the sighting: no siren, no
destination, no event 24 or 25. The car drives on to the point `switchState(1)` has just given it. Nothing else changes.

The other raises are safe. After 19, 23, 24 and 25 the next read of +140 has its own test, and between the test at 0x3124d8 and the
last read at 0x3125d8 nothing is raised. `NPC::_detect` 0x2ff181 raises EvNPC 18 in the same way, and `CopController` drops its
target then, too, but the code after the event only compares the target.

Test: tests/retail_vehicle.cpp (`og726`).

## OG-704: a guard and the car the Player no longer has

`GuardController::onEvent` 0x341f31 answers EvPlayer 9 (startDriving 0x3045c1) and 10 (stopDriving 0x304701) with
`npc->canSeeLevelObject(GetPlayer()->getVehicle(), &point)` (0x341f68..0x341f70), without a NULL test.
`canSeeLevelObject` 0x317381 reads the object's position at 0x3173c0. `PlayerTest::getVehicle` 0x301231 answers NULL
while a cinematic runs that is not skipped and +0x178 is 0, which stopDriving has stored just before it raises the event.
A Player who leaves his car in such a cinematic, with a guard enabled, crashes the original.

A guard can bring this about himself. He attacks the Player, walks to the car and pulls him out (`NPC::Update`
0x30071a, `Character::enterVehicle` 0x2f50c9; when the door animation ends, `Character::switchMoveAnimation` calls
`throwOutDriver` 0x2f4cf9, and that calls stopDriving at 0x2f4d6e). The start of a cinematic does not stop an NPC who is already at the door. In script 3 the cinematic of
command 146 starts about a second after the last photographer is dead, while MafiaGuardA_00 and MafiaGuardB_00 are
still enabled. A Player who gets into a car near them at that moment is pulled out in the first frames of the cinematic.
Five automated runs that put the Player into a car during command 143 or 144 met the NULL, one of them with a cinematic
that is skipped as soon as possible.

Deviation: `RetailGuardController::onEvent` looks for the Player when he has no car. He still stands at the car, so the
guard's answer is that of an exit in play. The strict check of `RetailWorldAiNpcHost::canSeeLevelObject` stays for every
other caller.

What else was checked:

* Five scripts show a cinematic with guards enabled while the Player can sit in a car: 3 (commands 146 to 150), 28 (25
  to 41), 29 (30 to 36), 56 (126 to 131 and 137 to 154) and 62 (111 to 129). Only script 3 showed the NULL in runs that
  just seat the Player, but by the code the same pull-out is possible in the others.
* Script 62 takes the Player out of his car at command 151, and script 72 at 153. Their guards were released (opcode 23)
  before that, and the start of the cinematic despawns every released object (`GS3DStuff::forceDespawn` 0x2dc394 takes
  flag 0x400). The police and other spawned NPCs are despawned there too.
* An explosion of the car, a death, an arrest and a failed mission raise no event 10 in a cinematic. The rewind of a
  failed mission can disable the wrecked car around the Player, which does raise it, but `ScriptManager::update` ends
  the cinematic first (setState(0) at 0x33f5f0, the rewind at 0x33f6a2).
* EvPlayer 9 always has a car: +0x178 is 0 only from stopDriving to the next `PlayerTest::Update` that finds no car
  action, and nobody can get into a car in between.

The other controllers store or compare the car (CivPassive, CivAgressive, Vehicle, CopVehicle), or pass it to
`NPC::goToVehicle` 0x2fe169 (Cop), which returns on NULL (0x2fe1d4). A NULL is harmless there, and it does occur:
EvPlayer 10 with no car is common in the cinematics that begin in a car.

## OG-678: more than 200 pending detaches (deviation)

`EventManager::detach` 0x35488d appends to `pendingDetaches[200]` (+0x280b4) without a bound test. Its count is the word
behind the array (+0x286f4). The 201st entry stores its event id over the count, and its receiver behind it. Executed:
after 200 entries the count is 200, after the 201st it is 17, and of 210 detaches the next `refresh` carries out 26. The
other deleted controllers stay attached, and the next event calls them.

`AIManager::clean` 0x3406a9 deletes every controller without a refresh between them. A controller queues 2 detaches, a
police officer 4, a police car 6. The game itself does not get that far: an object needs one of the 50 PhysicAttributes
(0x31b34c compares with 0x32) to live, and with every SpawnPoint's object in the world there are 41 controllers, whose
end queues 87 detaches. The port's `detach` throws at the limit, which in a destructor would end the process.

The port does not depend on that. `RetailAiManager::makeRoomForDetaches` runs before every deletion of a controller and
applies the queue (`EventManager::refresh` 0x3548d9) once it is more than half full. Outside a dispatch nothing iterates
the groups, so the result is that of a single refresh after the last deletion. While an event is dispatched, `refresh`
does nothing, as in the original. If the queue has no room for a controller then, the manager throws before the
destructor runs, and the caller sees the error.

## OG-698: clip names in another letter case (original quirk)

`CTimelineController::getClipIndex` 0x2b2a21 compares names with strcmp and answers -1 for a name it does not find.
Eleven clip names of the scripts differ from the names in the animation file only in letter case:

| In the scripts | In the file |
| --- | --- |
| cut_cellphoneTalk_answer | cut_cellphonetalk_answer |
| cut_cellphoneTalk_hangup | cut_cellphonetalk_hangup |
| cut_cellphoneTalk_idle | cut_cellphonetalk_idle |
| cut_cellphoneTalk_idle2 | cut_cellphonetalk_idle2 |
| cut_gesture_comeHere | cut_gesture_comehere |
| cut_gesture_comeHere2 | cut_gesture_comehere2 |
| cut_gesture_crackingHands | cut_gesture_crackinghands |
| cut_gesture_pointBack | cut_gesture_pointback |
| cut_gesture_pointFront | cut_gesture_pointfront |
| cut_gesture_pointLeft | cut_gesture_pointleft |
| cut_gesture_pointRight | cut_gesture_pointright |

These clips do not play in the original either, and the port keeps the names. The Character gets animation -1, which
`Character::isDown` 0x2f1581 takes for lying on the ground. Two things follow, both executed on the original:

* `NPC::Update` gets him up after 3 seconds (+448 > 2999 at 0x3002ce..0x300760: clip 164, then the idle clip 165).
* An order to run before that is lost. `NPC::runToLocation` 0x2fd789 stores the destination and sets +356 bit 2, but
  `Character::runToLocation` 0x2f3fa5 returns at once for a Character who is down. Nothing gives the order again after
  he has got up, so a script that waits for the end of the run (opcode 5) waits for good.

One script stops because of this: script 52. Command 32 gives LC_00 `cut_gesture_pointBack`, a dialogue the player can tap away
follows, and command 38 waits for the run. A tap within about 3 seconds after command 32 leaves him standing, and in the
original only the Skip button, which ends the cinematic, gets the player out.

Deviation of the port (OG-743): an order to run that a script gives to an NPC who is down is not lost. He starts to run as
soon as he is on his feet. This is the rule of OG-716 below (`RetailNpc::isOnErrand`, `runOrderWaits`): the man has a name, as
everybody a script can order about, and it does not matter whether a cinematic runs. An order to stop, to wait, to walk, to
run, to attack or to get into a car replaces it, and so does an animation that a script gives him. Nothing of it is left when
he despawns.

Script 41 has the same order without the dead end. Command 96 gives Abuelita_00 `cut_gesture_pointFront`, and command 101
orders her to run while she is down. No command waits for that run, and command 116 puts her at her next marker. In the
original she stays where she is until then; in the port she runs as the script says.

Deviation of CityRender: `readCinematicAnimation` (city_assets.cpp) translates four of the names (cut_cellphoneTalk_idle,
cut_gesture_pointFront, cut_gesture_comeHere and cut_gesture_pointRight) to the spelling in the file, so these four clips
play in the city game's cinematics. The retail session does not use that code and keeps the original behaviour.

## OG-716: a script waits for a man who does not come (deviation)

Two scripts wait in play for a person to reach a marker (opcode 5, the bit +356 0x4000) and stand for good in the original
when that person does not get there. The way out is the pause menu.

* Script 57, commands 106 and 107: YakuzaA_00 is dead. `NPC::die` 0x2ff01c does not set the bit, and an order to a dead man is
  lost, so it does not matter whether he dies on the way or in the seconds before the order. Nothing fails the mission.
* Script 41, commands 161, 181 and 185, and script 57 again: a car knocks the person down on the way or just before the order.
  `NPC::Update` gets him up, but `Character::runToLocation` 0x2f3fa5 is not called again, and he stands there. Abuelita_00
  takes no damage from anybody (object flag 4 is not set), so in script 41 this is the only way.

Deviations of the port, both in `RetailNpc::update`:

* A dead man has the bit. Opcode 5 is its only reader in the original (0x33bbd4) and in the port, so nothing else changes.
  Script 57 goes on as it does when he dies a moment after he arrived: he is counted off the targets of command 115, and the
  mission gives what it gives otherwise.
* A script's actor who was knocked down gets his order again once he is up (`RetailNpc::isOnErrand`): he has a name, an
  order to walk or run, and no fight, path or car to get into (the original sends him on along a path or to a car by itself). That the car became his target (`notifyAttacked` 0x2fed45) does not
  count as a fight. Everybody else stands as in the original. The rule does not ask who gave the order: a named guard whose
  own AI sends him back to his post (GuardController state 1) goes on as well.

Where a dead person has to fail the mission he is protected by opcode 69, which does not depend on the wait: YakuzaB_00 in
script 56 (command 121) dies, and the mission fails in the same frame. All other waits of this kind are in cinematics, where the Skip
button passes them as well, and nothing the player gets depends on them.

## OG-742: an NPC in the way of the Player's scripted walk (deviation)

Script 57 enables the guards of the house, waits 500 ms, starts the cinematic and lets the Player walk to a marker (ActorWalkTo
at 57@69). WaitForStop (5) at 57@71 waits until he stands there, without a limit. A guard who has seen him by then runs up to him
and stops in his way, and the Player never arrives. The original has the same dead end, by the code of each step:

* `NPC::Update` 0x2ffe80 ends an attack in a cinematic only for an NPC without a name. The guards of the script have names.
* `NPC::attackTarget` 0x2ff5d1 with the word 0x800000, which `NPC::_detect` 0x2ff181 sets in a cinematic, still runs to within
  weapon range and draws, but does not shoot or punch (executed: `build/reviews/OG-738/arm/og742_guard.py`). He stands there.
* `PlayerTest::Update` 0x304ec9 calls `Character::CheckDestination`, which looks for a way round, only outside a cinematic.
* The Player's body has the mass 0.01 (0x303990..0x3039a0), a guard's about 0.79. He pushes a guard by about 0.05 cm per frame. When
  the contact is off centre he slides past, when it is central he stays.

In the port 3 of 21 automated runs of script 57 ended there. The way out is the Skip button, which ends the cinematic.

The port lets the Player through (`RetailPlayerObject::passBlockingNpcs`). While he is on a scripted walk (flags240 0x8000) in a
cinematic, on foot, it measures how long he stays within 10 cm of one point. After 2 seconds, and only if an NPC's body is at
his, `RetailPhysicsOwnerState::passesNpcs` is set and his shape is filtered again: `RetailContactFilter::ShouldCollide` then
refuses every contact of his body with an object of the category 5 (NPC). Cars, walls, cliffs and objects stay solid. The word goes
at the end of the `PlayerTest::Update` in which the walk is over: he has arrived, the script or the Skip button has stopped him, the
cinematic has ended, he sits in a car, or a new walk has another destination. A new Player starts without it. The guards do what
they did before.

Until an NPC has held him for 2 seconds nothing is different from the original. One long frame counts as 250 ms at most. If he
stands inside an NPC when the walk ends, the next physics steps push the two apart. Walks of NPCs are left as they are.

Tests: tests/retail_physics.cpp (`checkPassesNpcs`) and tests/retail_player_update.cpp (`blockedWalkChecks`).
