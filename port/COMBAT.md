# NPC/Character combat and weapon effects (OG-143)

Status: **implemented and original-verified for the listed functions**. The code is in
`retail_character.h/.cpp` (Character combat), `retail_npc.h/.cpp` (NPC combat and the
production `RetailNpcCombatBinding`) and the new `retail_weapon_effects.h/.cpp` (Rocket,
Explosion, BulletTraceManager). The tests are in `tests/retail_combat.cpp`, with the generated
fixtures `tests/retail_combat_original.inc` and `tests/retail_weapon_effects_original.inc`.
The fixtures hold numbers only.

Reference: the pinned Android `libsanangeles.so` (SHA256
`b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`). Every function below is
`matched` in `config/functions.tsv`. The decompiled source was read as a guide, and the
disassembly settled the details it leaves open (see "Findings from the disassembly").

## Ported functions

| Original | Native |
| --- | --- |
| `Character::shoot(float, bool)` 0x2f55d1 (2,608 B) | `retailCharacterShoot` |
| `Character::attack` 0x2f7415, `punch` 0x2f710d, `kick` 0x2f6fb9, `nextPunch` 0x2f1635, `nextKick` 0x2f1649 | `retailCharacterAttack` / `Punch` / `Kick` |
| `Character::goToCombatIdle` 0x2f2581, `ready` 0x2f26ad | `retailCharacterGoToCombatIdle` / `Ready` |
| `Character::switchAnimation` 0x2f6af1, `switchMoveAnimation` 0x2f661d, `switchCombatAnimation` 0x2f517d | `retailCharacterSwitchAnimation` / `SwitchMoveAnimation` / `SwitchCombatAnimation` |
| `Character::showBloodSplash` 0x2f30d5 | `retailCharacterShowBloodSplash` |
| `Character::isFacingTarget` 0x2f3b09, `turnTowardTarget(LevelObject*, float)` 0x2f3bd5, `turnTowardTarget(float)` 0x2f3d19, `isTargetInRange` 0x2f3d41, `runToTarget` 0x2f39e1 | `retailCharacterIsFacingTarget`, `TurnTowardTarget` (both), `IsTargetInRange`, `RunToTarget` |
| `NPC::attackTarget()` 0x2ff5d1 (2,108 B combat loop) | `retailNpcAttackCurrentTarget` |
| `NPC::equipWeapon` 0x2fe269 with `attachWeaponToHand` 0x2fd4bd, `acquireTarget` 0x2fd839, `_arrest` 0x2fd6c1 | `retailNpcEquipWeapon`, `retailNpcAttachWeaponToHand`, `retailNpcAcquireTarget`, `retailNpcArrest` |
| `NPC::freeze` 0x2fe999, `flee(point)` 0x2fea79, `flee()` 0x2feb49, `NPC::die` 0x2ff01d | `retailNpcFreeze`, `retailNpcFlee`, `retailNpcFleeDefault`, `retailNpcDie` |
| `Rocket::launch` 0x330015, `Update` 0x32fde9, `explode` 0x32fbd5, `Rocket(int)` 0x32fd91 and `~Rocket` 0x32fd15 (state), `Load` 0x32fb19 (value copy) | `RetailRocket`, `RetailRocketValues::fromRecord` |
| `Explosion::applyExplosionDamage` 0x32f769, `drawExplosion` (body) | `retailApplyExplosionDamage`, `retailDrawExplosion` (OG-424: also over the CityRender victims, `retailCityApplyExplosionDamage`; OG-426: with `PlayerTest::applyDamage` 0x30142d's seated branch, the car's `applyDamage` and `AchievementManager::recordDamage` through `RetailCityExplosionReceivers`; OG-427: the SpawnPoint pedestrians with bodies and every Vehicle of the CityRender world through the world query, `CityPlayback::appendExplosionWorldVictims` / `explosionWorldQuery`: `NPC::applyDamage` 0x2fed91 with notifyAttacked's EvNPC 9 through the AIManager, `Vehicle::applyDamage` 0x30a2e1 once per shape) |
| `BulletTraceManager::PlayBulletTrace` 0x2f083d, `OnAnimate` 0x2f064d, `render` 0x2f09c5, `OnRegisterSceneNode` 0x2f035d (its test), and the constructor 0x2f0f89 (state) | `RetailBulletTraceManager` |

Each Character and NPC function is a free function over two interfaces: the Character as its
combat code reaches it (`RetailCharacterCombat` / `RetailNpcCombat`: fields at the original
offsets and the self calls), and the world it calls (`RetailCharacterCombatHost` /
`RetailNpcCombatHost`). Calls between the ported functions are direct, as in the original.
For example, attackTarget reaches acquireTarget, equipWeapon, goToCombatIdle,
turnTowardTarget, isFacingTarget, attack, runToTarget, punch and kick.

The exception is `shoot`, which is virtual (vt+0xa4). attack and switchCombatAnimation reach it
through `combatShoot`. The NPC and Character vtables both hold Character::shoot 0x2f55d1 there,
and PlayerTest overrides it.

## Production bindings (the OG-113 controllers now drive genuine combat)

* `RetailNpcCombatBinding` implements `RetailNpcCombat` over the canonical `RetailNpc`. It
  reads the flags, animation, punch/kick/accuracy words, +340..+436 and the hands. It calls
  setAnimation, getSpecificAnimation, goToIdle, runToLocation, setTarget, goToVehicle, die,
  setDestination and turnToward on the NPC. Unwritten Load words throw when read.
  `RetailNpcCombatBindingHost` stays required for the Weapon combat view, the
  vehicle-of-identity lookup, the Character+188 seat vehicle and the six unported Character
  vehicle transitions.
* `RetailAiBoundNpcHost` (retail_ai, NPC part) now binds five `RetailNpcHost` methods as
  `final`: `attackCurrentTarget` (0x2ff5d1), `isTargetInRange`, `switchAnimation`,
  `goToCombatIdle` and `die` (NPC::die). It does this through a new required
  `combat(RetailNpc&)` context. Together with OG-112's `RetailNpc::update`, this means
  `NPC::Update` runs the real combat loop.
* `RetailAiNpcBinding`'s `equipWeapon`, `acquireTarget`, `freeze`, `flee` and `arrest` run the
  ports, and `goToIdle` is `RetailCharacter::goToIdle` (OG-111). `RetailAiNpcBindingHost` loses
  those six required methods and gains `combat(RetailNpc&)`. `canSeeLevelObject` 0x317381 stays
  a host requirement (see "Not ported").
* `RetailCombatWeaponBinding` implements `RetailCombatWeapon` over the existing `RetailWeapon`,
  whose scalars are the Weapon getters 0x330355..0x33036d. A `RetailWeaponCombatHost` provides
  isReady, shoot, shootProjectile, reloadRocket, the scene nodes, flags4 and the metatype.
* `RetailRocket` owns a **real Box2D body** in the native `b2World`. launch builds the original
  `b2BodyDef` and `b2CircleDef`, then calls `SetMassFromShapes` and sets the linear velocity.
  Its sleep flag is cleared with `WakeUp`, which inlines as flags &= ~8 and sleepTime = 0, and
  explode calls `PutToSleep` (the body +0x40..+0x54 and +0x8c stores).
  `retailExplosionQueryOwners` is the production query: a real `b2World::Query` with at most
  100 shapes, where each body's `RetailPhysicsBodyData` owner is mapped to its LevelObject.

## Execution evidence

`port/build/reviews/OG-143/` contains `og143_oracle.py`, `og143_world.py`, `og143_run.py` and
`og143_gen.py` (Character/NPC), plus `og143_effects.py` and `og143_effects_emit.py` (weapon
effects). They extend a copy of the OG-113/OG-114 harness. The harness runs the original text
of every function above unmodified under unicorn, together with the original Weapon getters,
`isCurrentAnimation`, `isDown`, `isDying`, `getAnimators` and the Irrlicht math helpers. Those
helpers are vector normalize, quaternion set, multiply, normalize, `rotationFromTo`,
`fromAngleAxis`, the CMatrix4 copy, lerp and scalar*vector.

Every other callee is a recording endpoint, and any other PC fails the run. Reads and writes
in the NULL page (below 0x1000) also fail the run. The harness models the vtables and the
original object offsets: Character +4/+16/+36/+124/+156/+176/+188/+224..+260, NPC +308..+436,
Weapon +0x34..+0x6c, Vehicle +28/+0x8c/+188/+344/+696/+776/+1006, Rocket +52..+108,
BulletTraceManager +280/+328/+744/+1752, Box2D shape +12, body +4/+64/+140/+144, and PlayerTest
+200/+240/+372/+384/+417/+424.

Each case checks:

* the ordered calls at every interface boundary, with float bits;
* the resulting state: return value, movementFlags, flags356, current/next animation, punch,
  kick, last punch, accuracy, +340..+436, target, weapon, the remembered target, lrand48 draws
  consumed, the scene rotation, Player +424, `m_bloodSplash`, and the seat vehicle's
  flags4/aiTarget/flags344/+776.

| Family | Original cases |
| --- | ---: |
| NPC::attackTarget() (acquire, faction-2 retreat, dead/hit targets, own animation/flag guards, vehicle and riding targets, remembered target, distance bands for fists/guns/type 8, counters, timers, facing, idle animations) | 1,500 |
| shoot (ready guard, pending-aim 0x200000 branch, ready animations, firing guns over every hit category, blocking, factions, blood splash, HUD hit warnings, projectiles, pressed) | 820 |
| switchCombatAnimation (every case id, flag variants, Player and NPC) | 520 |
| switchMoveAnimation (incl. the seat completion over immobilized, named, driver, 0x40 flee, Player in vehicle, lrand bit) / switchAnimation | 416 / 352 |
| punch / kick / attack | 320 / 297 / 11 |
| isTargetInRange / runToTarget / isFacingTarget / turnTowardTarget(LevelObject*, f) / turnTowardTarget(f) | 161 / 104 / 64 / 32 / 33 |
| equipWeapon / freeze / flee(point) / flee() / NPC::die | 97 / 96 / 96 / 96 / 96 |
| goToCombatIdle / ready / showBloodSplash / attachWeaponToHand / acquireTarget / _arrest | 19 / 31 / 8 / 4 / 4 / 2 |
| **Combat sequences**: six attackTarget() frames on one NPC (real time advancing), then die(true). Over fists, gun and type 8, initial target / acquisition, three distances, combat-idle flag and two frame times. Covers acquire, equip, turn, punch or shoot, damage (punched/shooted), death events, the weapon drop and cash | 72 |
| Explosion::applyExplosionDamage (radius/damage, falloff, clamp, shape order with missing data/owner and repeated owners, the 0x10000 + dead hide, Lock clear, Player) | 50 |
| Rocket flights: launch(direction, including zero), then 0..4 frames of body position + Update(elapsed), ground impact, launch-duration expiry, direct explode with and without drawExplosion | 85 |
| BulletTraceManager: 1, 3 or 9 PlayBulletTrace (the 8 cap), lrand48 draws, 0..12 OnAnimate frames (impact display, the swap-with-last removal), render (vertex positions) | 72 |
| **Total** | **5,458** |

Two original cases are excluded and checked natively instead. In the first, the unarmed attack
delay draws `lrand48() % (+408 - +404)` with +404 == +408, which is an integer division by
zero. In the second, explode(true) runs with no explosion scene, and drawExplosion dereferences
a NULL `s_explosion`.

Twelve rocket flights launch with a body radius of 0 or less. Box2D then gets a degenerate proxy
AABB. Release Box2D accepts it, as the retail library does. The Debug build of the native
Box2D 2.0.1 asserts in `b2BroadPhase::CreateProxy`, so those twelve flights replay in Release
only.

Mutation checks failed the replay: changing attackTarget's `weaponType != 0` re-equip test to
`!= 1` and PlayBulletTrace's 250 to 251 gave 560 failures.

### Projection rules

* `setAnimation` is a recording endpoint on both sides. It stores the requested id as the
  current animation. The real selection (guards, binding) is `RetailCharacter::setAnimation`
  (OG-111).
* The timeline restart (`setLoop(false)`, `jumpTo(startTime)`, `setScale(1)` for the blood
  splash, and the callback plus its data) is checked inside the harness and recorded as one
  `TIMELINE` event.
* launch's absolute-matrix copy, root `addChild` and `setRelativeTransformation` are checked
  inside the harness and recorded as `ADDROOT`, `REPARENT`.
* HUD hit warnings are memory writes of 255 to `component168` timers. The harness records them
  in order through a write hook.
* Box2D calls are endpoints in the harness, which records the `b2BodyDef` and `b2CircleDef`
  fields. The native test reads the same values back from the **real** body and shape:
  position, angle, friction, restitution, sensor, filter and radius. It also checks the
  recorded linear and angular damping, allowSleep, isSleeping, fixedRotation, isBullet,
  density 1 and the `SetMassFromShapes` call.
* The real body's linear velocity, angular velocity and sleep flag are compared. `m_sleepTime`
  is private in Box2D 2.0.1. The original stores 0 in both WakeUp and PutToSleep, and the
  fixture confirms 0.
* The time for `Character::isPlayer`, CastRay, `getSpecificAnimation`, `isOutsideSearchRadius`
  and the other unported callees is the configured endpoint result on both sides.
* Floating point: soft-float, sqrt, sin/cos and acosf are host math, as in OG-111/OG-113. The
  harness returns libgcc's default NaN 0x7fc00000 for invalid operations. x86 SSE produces
  0xffc00000, so the native fake records NaN canonically. This matters only for the rocket's
  `(y - start.y) / dir.y` with dir.y = 0. acosf boundary ulps (isTargetInRange) are not
  established.

## Findings from the disassembly (not visible in the decompiled source)

* `vector3d` by-value parameters (`showBloodSplash`, `Item::drop`, `launch`, `drawExplosion`,
  `applyExplosionDamage`) are passed by invisible reference.
* `ISceneNode::getAnimators` returns node+0xfc. `getAbsolutePosition` returns by value through
  a hidden pointer.
* `irr::core::lerp` 0x243dfd computes `a + t * (b - a)`, not `a*(1-t) + b*t`. A first native
  version that used the latter was 1 ulp off and was corrected.
* `GetPlayer()->getVehicle()` in shoot uses the PlayerTest primary vtable (+0x1c). The seat
  completion uses both the Character-base `getVehicle` (vt+0xbc) and the primary one.
* `Vehicle::getDriver` is the +696 word. `ISceneNode::setVisible` is vt+0x50, `removeAll`
  +0x74, `addChild` +0x6c, `setPosition` +0xb4, `updateAbsolutePosition` +0xd0,
  `setRotation` +0xac, and the scene manager root is vt+0x94.
* `getDriver()->isPlayer()` after `mobilize` does not dereference a NULL driver.
  `Character::isPlayer` compares `this` only.

## Native adaptations (checked)

* An original NULL dereference throws `RetailCombatError` or `RetailWeaponEffectError`. This
  covers getWeapon, the NPC weapon, the kick victim, the seat vehicle, the blood-splash grab, a
  missing Player, an unlaunched rocket and `s_explosion`.
* `s_fistsCombatSequence[index]` outside 0..6 throws. The original reads past the array, into
  `m_bloodSplash`.
* The unarmed attack delay `% (max - min)` with max == min throws (an original division by
  zero).
* Unwritten NPC Load words (+392, +404, +408, +416, +424) and Character+240 throw when the
  production binding reads them.
* `RemoveAndDestroy(NULL)` is skipped in the binding. The original
  `GameObjectManager::RemoveAndDestroy` 0x315f05 returns at once for NULL.
* The rocket's PhysicsBodyData is the host's `RetailPhysicsBodyData`. `~RetailRocket` clears
  the user data and destroys the real body. The original deletes the record first.
* OG-665: the body of `~Rocket` 0x32fd15 is `RetailRocket::beginDestruction`. A launched rocket
  calls `Character::onRocketLaunched` there (0x32fd76) without a NULL test of its owner, so the
  host can throw. An owner of the rocket that can report an error calls `beginDestruction`
  first, once. Otherwise the destructor runs it and a failure ends the process with its reason
  (`retailTeardownAbort`).
* OG-181: shoot's `Factions::isFactionFriendly` (0x2f5ce0, over the hit NPC's +424) reads the
  ONE application `RetailFactions` through `RetailCharacterCombatHost::factions()`. Earlier the
  host answered the relation itself. The OG-143 replay host holds the oracle's `W_friendly` bits
  in that table: friendly where a bit is set, neutral elsewhere, and no bit above faction 5.
* OG-181: `NPC::isHostileTo` 0x2fe0e9 is `retailNpcIsHostileTo` (retail_npc.h) over
  `RetailFactions::isFactionEnemy` (0x2fe14e). `retail_combat` replays 20,736 cases of the
  original Thumb code (`port/build/reviews/OG-181/og181_oracle.py` decodes the ELF bytes, with the
  real GetPlayer and isFactionEnemy). Those cases cover the flags, the +260 target, the Player
  identity, a NULL GetPlayer, the s_type category, both +424 words and two s_factions tables. A
  NULL target past the identity checks throws (an original NULL objectType read). Its callers
  (GameObjectManager::getDistanceFromAttackableTarget 0x315fa8 / 0x316056, which also reads
  isFactionFriendly 0x316098 and isFactionEnemy 0x3160c4 directly) are unported.
  PlayerTest::getAttackableTarget 0x3033a2 and Vehicle::shoot 0x310a18 / 0x310d28 are ported by
  OG-276 (world_host_player_attack.cpp, `retailNpcIsTargetable`). `attackableTarget` stays a
  `RetailNpcCombatHost` method.

## Not ported (remaining boundaries)

* `LevelObject::canSeeLevelObject` 0x317381 (1,164 B). It needs the Box2D world query plus
  `IntersectSegmentWithHeightMap` over the actor's height controller, and it lives in
  LevelObject (OG-106 scope). It stays a `RetailAiNpcBindingHost` and `RetailAiDetectHost`
  requirement.
* The Weapon side: `isReady`, `shoot` (which calls `PlayBulletTrace` and the muzzle flash),
  `shootProjectile` (which creates and launches the Rocket), `reloadRocket` and
  `playShootSound`, through `RetailWeaponCombatHost`. Also `Rocket::Load`'s LevelObject/scene
  attachment. (The `BulletTraceManager` impact scenes and material are ported: the session boundary,
  OG-286, and CityRender, OG-431, share `RetailBulletTraceSceneHost`.)
* `Explosion::loadExplosion` (the `p_explosion_00.bdae` scene) is a required producer.
  `LevelObject::CastRay` 0x3179d5, `Item::drop`, `GameObjectManager::getAttackableTarget`,
  `WeaponManager::createWeapon` and `getWeaponInList` are interfaces.
* The Character vehicle transitions that switchMoveAnimation reaches are required: hijacked,
  positionInVehicle, exitVehicle, getInVehicle, closeVehicleDoorFromInside and throwOutDriver.
  So are `AIManager::addAI(Vehicle*)` and the Vehicle fields of the seat completion (OG-142).
  The NPC binding has all six. On the Player only positionInVehicle runs (PLAYER.md, "OG-760").
* Words of NPC that Character reads: +424 (faction), +428 (category) and +356 (flags). The original reads them only
  behind a test for category 5 (NPC): setReloadWeaponAnimation 0x2f1fc0, goToCombatIdle 0x2f25be, ready 0x2f277e,
  shoot 0x2f5cc8, exitVehicle 0x2f60ec, switchMoveAnimation 0x2f66b6 and punched 0x2f6d22. The Player has category 8,
  so his answers to these reads are refusals (OG-760).
* `NPC::isHostileTo`, `notifyTargeted`, `PlayerTest::shoot` and the Player combat paths.
* No production world constructs the combat bindings yet. The world must own one
  `RetailNpcCombatBinding` per NPC and one `RetailCombatWeaponBinding` per weapon object.

## CityPlayback melee AI (OG-415)

The opening, payphone and CityRender fight opponents (scripts 25-28 and onward) now punch through
the original NPC melee code instead of the old `pursueMeleeTarget` / `pursuePayphoneTarget`
approximation (walk to range, punch back to back, contact at half the clip). There is one
implementation in city_view.cpp: `MeleeNpc` adapts a `CityMeleeState` to `RetailNpcCombat`,
`RetailNpcCombatHost` and `RetailAiNpcCore`, and calls the ported functions below.

Original logic (ARM, llvm-objdump `--mcpu=arm1136jf-s`):

* NPC::Update 0x2ffe0d. At 0x2ffeb8 a downed NPC (animation -1 or 162) with health adds the frame
  time to +448 and selects 164 (move_hurt_to_idle) once +448 passes 2999 ms. At 0x2fff0c it
  advances the animation; at the clip's last frame switchAnim runs Character::switchAnimation and
  then the NPC tail (83, 84 and 85 with flags356 & 0x40 go to combat idle, else with flags & 4 to
  the specific 165; 96 goes to the specific 165). It returns while down (0x2fff40). At 0x300206,
  when flags356 has 0x40 without 0x400, 0x800 or 0x2000 and the movement flags lack 0x30000, it
  calls triggerCombatSFX (unless +452 is set or the NPC is down) and NPC::attackTarget().
* NPC::attackTarget() 0x2ff5d1 is `retailNpcAttackCurrentTarget` (retail_npc.cpp). Out of range
  the NPC runs (specific 188) toward the target. In range it turns `turnStep` degrees a frame
  (10, then 5 after the first attack) until isFacingTarget (dot > 0.99), and from combat idle (89)
  attacks once `now > attackTime + attackDelay`. The delay is `lrand48 % (max - min) + min` with
  min = record[8] (500) and max = record[7] (1500); attackTime and the delay update even when the
  punch misses.
* NPC::attackTarget(obj) 0x2fe339 sets the target and flags356 0x40, and calls
  equipWeapon(false, false), which creates the record's weapon (+392 = record[10], 0x2fe302).
* Character::punch 0x2f710d takes the next clip of s_fistsCombatSequence {144, 94, 92, 93, 95,
  90, 91} (the first Character::bindAnimation 0x2f23fd stores it) and hits in the same call:
  isTargetInRange (call at 0x2f72f8; the weapon's range and cone), the victim test, then
  Character::punched 0x2f73c2. There is no contact frame. At the punch clip's end
  switchCombatAnimation selects 89.
* Character::punched 0x2f6c45 is `retailCharacterPunched` (retail_character.cpp), now over a
  `RetailCharacterPunchedVictim` so the CityPlayback player and NPCs share it with
  RetailCharacter::punched: 93 and 94 give flinch 84, 92 gives 85, the kicks 90 / 91 give 162,
  and 95 (the uppercut) gives the knockdown 86, which ends at -1 (down). A player at -1 with health selects 164 at once.
* The specific animation for context 1 (record[1], every fight NPC) maps 165 to 36
  civil_man_idle, 188 to 39 civil_man_run, 202 to 40 civil_man_walk and 212 to 41.
* triggerCombatSFX (retail_ai.cpp) gates on a 5000 ms timer and plays the record's combat sound
  through `CityPlayback::meleeSounds`.
* Damage: NPC::applyDamage applies only with +4 bit 2 (or a TagForKill); Juan_00's +4 is 0x240,
  so the player's punches do not hurt him. The player takes damagePlayer (armor first).

Fight NPC records (shared_gameplay.gmap type 5, `build/reviews/OG-415/scripts/npc_records.py`):
Loco_00..07 and LocoGuard_00..03 carry +4 0x244, delay 500..1500, health 100 and weapon 1
(Beretta). Fists (metatype 50) have range 150, cone 25 and damage 12
(`scripts/weapon_metatypes.py`).

Deviations (documented, not original):

* Weapons: superseded by OG-422 below (the opponents now equip their record weapon and shoot).
* (Superseded by OG-423 below.) Opcode 46 (0x33ac02) and ActorAttack 0x33b186 call
  NPC::attackTarget for every faction 1 / 2 NPC; the port kept `clearActorAttacks` (stop) and the
  once-hit `attacking` trigger. In script 27 Juan_00 is enabled during the fight and would join in
  the original (OG-438 below: LC_00 and Juan_00 now join).
* (Superseded by OG-423: the ported getAttackableTarget; EvNPC reaches the guards' AIManager.)
  getAttackableTarget was the port's nearest-hostile choice (Side) with the health > 25 test, and
  EvNPC events had no consumer. npcGoToVehicle held until OG-595 (WANTED.md). The blood splash was not
  drawn and Character +156 was taken as 0 until OG-668 (below). The lock billboard is not drawn.
* NPC::applyDamage 0x2fed91 subtracts the damage from +220 without a floor (a 100-health Loco ends at -8
  after nine Fists hits). The port clamps the opponent's health at 0, as the old punch code did, because
  the CityPlayback defeat and payphone checks test `health == 0` (OG-415 review).
* Root motion uses the run / walk clips' Bip01 root speed along the NPC's front; punch root motion
  is ignored. (OG-696: replaced by Character::updateAnimation's sampled root for every clip, below.)
* The player's own punch (PlayerTest::attack) kept the half-clip contact until OG-423, which lands
  it in the frame of the press. The player's clock tracks only the punched reactions, and input is
  held only during 86 and 164.
* The real time is the playback's accumulated frame time; the SFX timer starts at 0, so there is
  no combat sound in the first 5 s.
* Unreached `RetailNpcCombat` / `RetailAiNpcCore` virtuals throw "unported in the CityPlayback
  melee AI: <function>".

Tests: `city_collision_test` `verifyMeleeAi` covers the run to range, facing, the punch hit in
the frame it is thrown, the attack delay, the fists cycle, the knockdown and get-up, the player's
punch with and without +4 bit 2, and an NPC get-up 2999 ms after going down. The mutations in
`build/reviews/OG-415/scripts/mutate.py` that drop the attack delay, swap its bounds, skip the
facing test or replace the uppercut knockdown fail it. Character::punch's range and cone query
cannot fail behind NPC::attackTarget()'s own 3D range test and its 0.99 facing test, so those two
mutations pass it and fail `retail_combat_test`'s original cases instead (notes.md).

## CityPlayback armed NPCs (OG-422)

The CityPlayback fight opponents and the payphone attacker now equip their NPC record weapon and shoot
through the ported armed path. `MeleeNpc` (city_view.cpp) gained the Weapon (`MeleeGun`), the shot
(`retailCharacterShoot`), the ray (`retailLevelObjectCastRay`) and the hit (`retailCharacterShooted`);
nothing in the AI decides on its own any more whether an NPC is armed.

Original logic (ARM, llvm-objdump `--mcpu=arm1136jf-s`):

* NPC::attackTarget(obj) 0x2fe339 calls NPC::equipWeapon(false, false) 0x2fe269, which destroys the
  current Weapon and calls WeaponManager::createWeapon(+392) at 0x2fe302 (createWeapon(0), Fists,
  when flags356 has 0x40000 and the NPC is alive). So an NPC whose +392 is a gun has the gun as soon
  as the attack is issued, at any distance. createWeapon maps weapon type to metatype
  {50, 8, 41, 0, 128, 155, 42, 123, 130, 11}; Weapon::Load sets clip = clipSize, the last shot
  time is 0.
* NPC::attackTarget() 0x2ff5d1 (`retailNpcAttackCurrentTarget`): with Fists, a gun +392, more than
  unarmedRange (150) away and no flags356 0x80, it equips the gun and goes to combat idle. Past the
  gun's range (2000) it runs to the target. Within 150 cm it equips Fists (equipWeapon(true)) and
  goes to combat idle (89). In the band 0.4..0.6 range (800..1200 cm) every frame sets count 0,
  limit `lrand48 % 5` and accuracy 16. While count <= limit it needs combat idle (movement
  0x4000000, not running), turns turnStep a frame until isFacingTarget, and once
  `now > attackTime + attackDelay` calls Character::attack (a gun: Character::shoot) and sets the
  delay to `lrand48 % 1000 + 1500`. Past the limit it runs closer from beyond 800 (accuracy 0) or
  backs off to 1000 from inside 1200 (turnStep 10, accuracy 100), with a 1% count reset.
* Combat idle for the Beretta (type 1) is 50 (55 for a cop, +428 == 3). Character::shoot 0x2f55d1
  from 50 sets 0x10000000 and selects 53 (combat_gun_1handed_shoot, 200 ms) without firing. At 53's
  end Character::switchCombatAnimation runs shootThen(50): Character::shoot again, which fires.
  isReady (0x2f562e, Weapon::isReady 0x330a49 with ignoreClip for category 5) needs
  `now - lastShot >= 1000 / shootFrequency` (333 ms); the NPC ignores its clip and never reloads.
* The shot: three `(lrand48 % 100 - 50) / 50` noise values scaled by `200 - 2 * accuracy` (168 cm
  at accuracy 16) added to the target position; the ray starts at the shooter's position with the
  weapon's z (Weapon LevelObject::GetPosition: the gun scene under r_h_weapon-node) and runs
  `range` cm; LevelObject::CastRay 0x3179d5 at 0x2f5b0a with detailed = false. A hit that is not
  the player, not the player's car and has no +4 bit 2 blocks the shot; a same-faction NPC blocks
  it. A Character hit shows the blood splash and Weapon::shoot 0x331021 traces 7500 cm along the
  direction without an impact; Weapon::shoot draws the muzzle flash, takes a round, plays the
  bullet trace from the flash dummy (BulletTraceManager::PlayBulletTrace 0x2f083d: one lrand48),
  stamps the time and plays 270. An unblocked hit on the player (PlayerTest +372 == 0) or an NPC
  calls Character::shooted with the weapon damage (40), and a player hit raises the HUD hit warning
  from the camera's position and look-at.
* Character::shooted 0x2f6b31 (`retailCharacterShooted`, now shared by RetailCharacter::shooted
  and CityPlayback over `RetailCharacterShootedVictim`): returns while dying (86 / 175), at 164,
  dead or with movement 0x10000; vt+0x84 applyDamage(amount, source, false); a non-player takes 162
  when down, else 84 or 85 by `lrand48 & 1`; the player plays 129 (no player animation).
* PlayerTest::applyDamage 0x30142d: armour first (`armor -= amount; amount -= old armor`, floored at
  0), then health. `CityPlayback::damagePlayer` keeps armour and health at 0 or more, which deals
  the same damage.

Who is armed (scripts, NPC records, `build/reviews/OG-422/logs/script_*.txt`):

| Fight | NPCs | +392 at the fight | Armed |
| --- | --- | --- | --- |
| Script 17 payphone | Loco_00 | 61 NPCWeapon(Loco_00, 0) before 105 ActorAttack | no |
| Script 25 fight | Loco_00, Loco_01 | 228 / 229 NPCWeapon(.., 0) | no |
| Script 26 guard | LocoGuard_00 | record 1 (no NPCWeapon) | Beretta |
| Script 27 fight | Loco_00, Loco_01, Loco_02 | record 1; in a chain Loco_00 / Loco_01 keep 0 from script 25 | Beretta (chain: Loco_02 only) |
| Script 28 guards | LocoGuard_00..02 | record 1 | Beretta |
| Script 36 first fight | Juan_00, Loco_01, Loco_02 | NPCWeapon(.., 0) | no |
| Script 36 reinforcements | YakuzaA_00 | NPCWeapon(YakuzaA_00, 2) | DoubleBeretta (OG-327 scripted ranged path, unchanged) |

+392 is written only by NPC::Load (the record) and NPC::SetWeapon 0x2fda11 (opcode 82); NPC::enable
keeps it, and the NPC objects outlive their scripts, so a chain keeps the NPCWeapon values
(`CityPlayback::npcWeaponTypes`). flags356 0x40000 (forced Fists) is set only by CopController
state 8 at wanted level 1 or less; GuardController's ctor clears it and its state 3 sets 0x80 (no
gun switch on distance). Since OG-423 the CityPlayback guards are AIManager guards (below).

Port (city_view.cpp, vulkan.cpp, city_assets.cpp):

* `MeleeNpc::npcWeaponType` is +392: `CityPlayback::npcWeaponTypes` (NPCWeapon this session) or
  the record's field 10. `npcCreateWeapon` is `MeleeGun::create` over `CityMeleeState::weapon`
  (type, metatype, clip, +0x58 flags, +0x5c last shot). Each Weapon call runs the ported
  `RetailWeaponState` (isReady, shoot, playShootSound, drawMuzzleFlash) loaded from the retail
  metatype (`CityPayphoneRoute::weaponMetatypes`) and restored from those words.
* Opcode 82 is applied where its script runs: script 17's before the payphone ActorAttack
  (`CityPayphoneRoute::npcWeapons`), script 25's 228 / 229 at the fight handoff
  (`postLcFightWeapons`), every other cinematic's `npcWeapons` at its end
  (`CityPlayback::setNpcWeapon`: SetWeapon, then equipWeapon on a live opponent).
* Weapon position and muzzle: the hand weapon nodes and the gun's flash_dummy_gun-node
  (`weaponModels`) over the skeleton CityRender shows the NPC with (`meleeBodyPose`).
* CastRay: the Characters' original bodies (0.5 m circles, category 2 / 4, the node box from the
  skinned mesh's joint boxes, `computeRetailSkinBounds`) are made in PhysicAttributes::s_world for
  the ray and destroyed after it; the shooter's PhysicAttributes is a one-slot controller selected
  on its ground triangle for the height-map test.
* The hit: `meleeShooted` (Character::shooted) on the player (damagePlayer, 129) or an opponent
  (NPC::applyDamage with +4 bit 2, notifyAttacked; 84 / 85 / 162). The HUD hit warning side is
  recorded (`CityPlayback::hitWarning`) from the renderer's camera (`cameraPosition` /
  `cameraLookAt`).
* GS3DStuff's BulletTraceManager is `CityPlayback::bulletTraces` (OnAnimate each fight update).

Vitals (the live-frame Continue chains, `build/reviews/OG-422/review/matrix`; health plus armour,
the fight's 419 frames; no shop restock):

| Chain | Script 26 guard lost | Script 27 start / lost | Script 28 start / lost | NPC shots |
| --- | ---: | ---: | ---: | ---: |
| cp25:2 | 0 | 288 / 36 | 252 / 24 | 1 (script 26, missed) |
| cp26:3 | 0 | 300 / 36 | 264 / 24 | 1 (script 26, missed) |
| cp27:4 | - | 300 / 36 | 264 / 24 | 0 |
| cp28:5 | - | - | 300 / 24 | 0 |

The script 26 step fires one armed shot in live frames (OG-422 review): once the guard attacks and
has taken a punch, the player stands 1000 cm from it (the 800..1200 cm band) with no input until the
guard's Beretta fires (Character::shoot, Weapon::shoot: the shot count, the muzzle flash origin and
a bullet trace are checked), then goes back to punching. The other steps keep the player within
80 cm of the opponent it punches, and an opponent attacks only once hit (the once-hit trigger;
OG-423 makes them all join), so every armed opponent there is inside Fists range when it attacks and
switches to Fists (equipWeapon(true)) before its first attack delay passes: script 27 and 28's
numbers are OG-415's. The OG-413 shop restock stays removed, but OG-423 must re-judge it: in the
original, opcode 46 sets the guards attacking before the player reaches them, so they shoot during
the approach. A player who stands in the firing band takes a shot per attack delay per armed
opponent; at 1000 cm with accuracy 16, 3 of 12 shots hit in `verifyArmedNpc` (40 each), about 90
vitals over a 419-frame fight against three guards: survivable from 240.

Deviations and open items:

* OG-431: CityRender now draws the gun in the hand, the muzzle flash, the bullet traces and impacts
  and the HUD hit warning ("CityRender armed-combat draw (OG-431)" below). The traces draw lrand48
  as in the original.
* The player's car has no body in the ray world, so a shot at a seated player meets only the height
  map (in the original it hits the car: Vehicle::shooted). Dead Characters have no body.
  (OG-422 review) Nor do the Characters that are not fight bodies (Juan_00 out of a fight, the
  Cooper driver, pedestrians) or any other car: in the original their s_world bodies can stop a
  shot. The per-ray bodies are an adapter (CityPlayback's s_world is never stepped, so no contact
  forms; they are static and destroyed with the ray), with the original's shape and category; an
  NPC's group index is 0 instead of its PhysicAttributes group, which CastRay reads only for a
  player-side shooter.
* The shooter's PhysicAttributes refreshes no cliff edge bodies; the player's own edge bodies are in
  the world and can stop a shot, as other controllers' would in the original.
* The node box uses the clip CityRender shows the body with (the player: its rest pose, as its
  clock carries only the punched reactions).
* Other weapon types (2 / 6 duals, 3 / 4 two-handed, 5 Uzi, 7 / 8) load and fire through the same
  Weapon code. The one-handed gun clips (50..54, 140) and (OG-498, for the Player's guns) the dual
  (59..63, 142) and rifle low (73, 75..78, 80, 146) clips are bound; the projectile / sniper clips
  (64..71, 138, 145) are not: no current CityPlayback melee opponent uses another type, and a
  missing clip throws.
* Script 20 / 31 / 36's reinforcements keep the OG-327 scripted ranged approximation
  (`scriptedRangedWeapon`, city_assets.cpp calls metatype 41 the "shotgun"; it is the
  DoubleBeretta).

Tests: `city_collision_test` `verifyArmedNpc` covers the gun drawn at NPC::attackTarget(obj), the
switch to Fists inside 150 cm and back to a new gun, NPCWeapon(0), twelve shots each at the end of
the 53 clip one attack delay apart (1500..2500 ms), sound 270, the clip count and shot time, the
trace start at the flash dummy and its expiry, hits of 40 taking the armour first with sound 129 and
the hit warning, misses, and a fight NPC in the line of fire taking the shot (84 / 85). The unarmed
`verifyMeleeAi` cases now give the NPC weapon 0. The mutations in `build/reviews/OG-422/scripts/
mutate.py` (no record gun, a 5 cm body circle, armour bypassed, no OnAnimate, the armed delay at
500, no Fists switch, no shooted reaction, no fight bodies in the ray) all fail it.

OG-433 (the two mutations the OG-422 review left alive; ARM in `build/reviews/OG-433/arm/`):

* NPCWeapon on a Fists NPC. Opcode 82 (0x33a616) runs NPC::SetWeapon 0x2fda11, then
  NPC::equipWeapon(0, 0) at 0x33a642. SetWeapon stores +392 and replaces only a gun (by
  createWeapon(0)); a Fists NPC keeps its Fists. So only the equipWeapon call (createWeapon(+392) at
  0x2fe302) arms an NPC that NPCWeapon gives a gun. Dropping that call from
  `CityPlayback::setNpcWeapon` passes every landed test: no test sets a gun with NPCWeapon.
* NPC::applyDamage 0x2fed91 on a shot NPC without LevelObject +4 bit 2: `if (+4 & 4)` (0x2fed96,
  `lsls #29; bpl`) guards both the damage and NPC::notifyAttacked. Character::shoot never reaches
  it for such an NPC: at 0x2f5b3c it blocks any CastRay hit that is not the player, not the
  player's car and has no +4 bit 2, so Character::shooted is not called. On that path the
  mutation is equivalent, in the original and in the port (`objectFlags4` and
  `meleeNpcApplyDamage` read the same +4 | kill tag). PlayerTest::snipe 0x30577d does reach it: it
  calls Character::shooted on any category 5 (or 3) hit (0x3058a8..0x30594a) and makes no +4 test.
  The punch filter (Character::punch 0x2f71cc) blocks such NPCs too.
* Both live only in city_view.cpp, so only the tests that build city_view.cpp can kill them:
  `city_collision_test` and `city_items_test`. These tests kill both, and also a Character::shoot
  that drops its own 0x2f5b3c block:
  * `verifyArmedNpc`: NPCWeapon(Loco_00, 1) on the Fists NPC equips the Beretta (type 1,
    metatype 8, clip 12);
  * `verifyArmedNpc`: Character::shoot's shots stop at an NPC without bit 2 (blood splash, the
    player unhit) with no 84 / 85, no damage and no target;
  * `playerSniper`: a snipe at a Loco_00 without bit 2 plays 84 / 85, takes no health, sets no
    target and raises only EvPlayer(22, 2), not the kill's 22 / 1.
* OG-590: SetWeapon with no Weapon (ARM in `build/reviews/OG-590/arm/`). The Weapon slot is
  NPC +308 (0x134); +392 (0x188) is the weapon type. SetWeapon 0x2fda11 stores +392 first. When
  +308 is NULL (0x2fda28 `beq`) it runs the same tail as the gun branch without the
  RemoveAndDestroy: createWeapon(0), +308 = it, then AddGameObjectOfType(s_type[weapon +0x24]).
  It does not test createWeapon's result (0x2fda54 reads byte +0x24). equipWeapon 0x2fe269 is what
  leaves +308 NULL in a live NPC: it calls s_gom vt+0xc (GameObjectManager::RemoveAndDestroy
  0x315f05, the vtable at 0x4abc40) with no test, and that returns at once for NULL (0x315f0e).
  `RetailNpc::setWeapon` and `RetailNpcCombatBinding::npcRemoveAndDestroyWeapon` already did
  this. No runtime code changed. `world_host_npc_test` now pins each +308 state on the production
  host: NULL, Fists, after equipWeapon's RemoveAndDestroy, and a gun. CityRender's
  `CityPlayback::setNpcWeapon` cannot hold a NULL Weapon: its Weapon words always exist, and
  removing them gives Fists words. Retail's NULL path also ends with Fists, so the NULL case is
  equivalent there apart from the GameObjectManager type counts, which CityRender does not keep.

## CityRender armed-combat draw (OG-431)

OG-422 recorded the armed fight's visible state without drawing it. CityRender (the switch-off
frame, the default Play path) now draws it through `city_combat_draw.h`. Every statement comes from
the original, read in the ARM disassembly (`llvm-objdump --mcpu=arm1136jf-s`,
`build/reviews/OG-431/logs/dis/`):

| Original | What it does | CityRender |
|---|---|---|
| `NPC::equipWeapon` 0x2fe269, `attachWeaponToHand` 0x2fd4bd | Fists pass NULL to both hands (removeAll only). Otherwise the gun (Weapon +0x10) goes under r_h_weapon-node (NPC +0x148): `removeAll`, `addChild`, the hand and the gun `setVisible(true)`. A double weapon's second gun (+0x6c) goes under l_h_weapon-node (+0x144). | `poseCityActors` reports each armed body it draws (`CityArmedHand`: both hand nodes' absolute matrices on the skeleton it draws). The gun root takes `hand * its LevelObject::Load relative` (city_view actors are CityActor skins, not ISceneNodes). |
| `Weapon::Load` 0x330665 | `LevelObject::Load(record, CGameFactory)` (0x2db9a9), then `loadWeaponFlash`. A gun timeline gets `setLoop(false)` and `jumpTo(end)`. A double weapon builds its second gun with flags 2 and 16 on, and that gun's own flash. | `RetailColladaSceneFactory` gameFactory plus `retailLevelObjectRotation` / `retailLevelObjectSceneState` (LevelObject::Load steps 4 and 5, shared with `RetailLevelObject::load`), then `RetailWeaponState::load` itself on a scene host. |
| `Weapon::loadWeaponFlash` 0x3305c9 | `constructScene(muzzle, true, &DefaultFactory)`, SetMaterialFlag(2 false, 16 true), the gun visible, the flash under `flash_dummy_gun-node`, then dropped and hidden. The timeline is the first animator's. | `retailConstructDefaultFactoryScene` (now also the session's `RetailWorldWeaponHost::constructFlash` and the impacts), through `RetailWeaponState`. |
| `Weapon::drawMuzzleFlash` 0x330311, `WepaonAnimCallback` 0x3302fd | `setVisible(true)`. With a timeline: `setLoop(false)`, `jumpTo(start)`, callback = hide the node. | city_view records each flash `setVisible(true)` time (`CityMeleeState::Weapon::muzzleShownMs`). A new time runs `RetailWeaponState::drawMuzzleFlash`, and the flash scene hides itself through `retailWepaonAnimCallback` at its timeline's end (the Beretta flash: 0..66 ms). |
| `BulletTraceManager()` 0x2f0f89, `OnAnimate` 0x2f064d | The type-13 SMaterial (flags 0x85, no texture) and 8 hidden `./beretta_flash.bdae` impacts on the root. A completed trace with `showImpact` places, shows and restarts an impact. | `RetailBulletTraceSceneHost` (retail_weapon_effects.h) is the one body for the session boundary and CityRender. CityPlayback's `CityBulletTraces` forwards its impact calls to the bound `CityPlayback::bulletTraceView`. |
| `OnRegisterSceneNode` 0x2f035d, `render` 0x2f09c5 | Pass 6 only while traces are active. One triangle per trace (head, head + 3 * normalize(cross(camera - head, tail - head)), tail; colours 0xffaaaaaa, 0xffaaaaaa, 0xff007777) under `setTransform(WORLD, identity)`, drawn with `drawVertexPrimitiveList(EVT_STANDARD, EPT_TRIANGLES, 16-bit)`. | `cityRenderBulletTraces` runs both on CityPlayback's manager. `retailBulletTraceVertexDraw` (the session frame's former `submitBulletTrace` checks, now shared) feeds `cityAppendBulletTrace`: one additive, untextured surface in the transparent list with the manager's origin. |
| `HitWarning::hit` / `update` 0x3284e9 / `draw2d` 0x328641 | `timers[side] = 255`. Each update subtracts `(int)(elapsed * 0.51f)`. Each positive timer paints frame 116 + side at (0, 0), tinted with alpha = the timer's low byte (r = g = b = 255). | `CityPlayback::hitWarnings` queues Character::shoot's sides. `updateCityHud` runs `hit` and `update` on `CityRender::hud`. The HUD block draws `cityHitWarningLayers` after the SpyGauge as full-screen layers, with the alpha as the overlay's diffuse alpha. |

Draw order follows the root's registration order: the impacts (built in the manager ctor), then the
trace (the manager node, added at GS3DStuff::load step 12), then each Weapon's gun and second gun.
Each flash is a child of its gun's `flash_dummy_gun-node`, so it is drawn once, inside its gun's
scene (OG-431 review: it was also appended on its own, which drew it twice). All of it goes through
the actor pass that `retailActors` use (`cityAppendActorDrawList`).
The textures are reserved at load: each NPC weapon metatype's scenes, the impacts and a trace.

Deviations and open items:

* The gun hangs from the hand matrix that city_view computes, not from a hand ISceneNode. The
  weapon records' position, rotation and scale are 0 / 0 / 1 (the Beretta, checked), so the drawn
  muzzle is OG-422's trace origin.
* Defeated bodies draw no gun: NPC::die's weapon drop is not ported. The OG-327
  `scriptedRangedWeapon` reinforcements are not Weapon owners and draw none.
* The flash and impact timelines run on `CityPlayback::meleeRealTimeMs`, the fight's device clock.
* The player has no weapon in CityPlayback (the weapon shop sells health and the vest only), so no
  player gun is drawn.

Tests: `city_combat_draw_test` checks the trace surface against the recorded render (vertices,
colours, the 3-unit side, the additive untextured transparent surface, the rejected materials and
worlds) and the HitWarning layers (side to frame, the timer alpha, expiry). Its `--assets` case
loads the Beretta: the gun root equals the hand times its LevelObject::Load relative, the flash hangs
from flash_dummy_gun-node, it is shown on a new flash time and hidden by its timeline's callback,
a trace adds one transparent surface, the completed trace shows an impact, and a departed body
releases its Weapon. `city_collision_test` `verifyArmedNpc` checks the recorded flash time, the
queued hit-warning side, and that the reported hand node times the flash dummy is the trace start.

## Opcode 46, the guards' GuardController and the player's punch (OG-423)

Before OG-423 a CityPlayback fight opponent attacked only once the player had hit it (the once-hit
`attacking` trigger), and the port ran opcode 46 as a clear (`clearActorAttacks`). Both were wrong.

Original logic (ARM, llvm-objdump `--mcpu=arm1136jf-s`):

* Opcode 46, Script::executeCommand branch 0x33ac02: GameObjectManager::GetFirst(0) 0x314ff5, then for
  each object (next at +0xc) with LevelObject::s_type[+0x24] == 5 (an NPC) and NPC +0x1a8 (424, the
  faction) equal to 2 or 1: vt+0x98 setNextAnimation(-1, 1, 0, 0, 0), then NPC::attackTarget(NULL)
  (bl 0x2fe338 at 0x33ac68). There is no isEnabled or isDead test, but a disabled NPC is not in list 0:
  LevelObject::disable 0x316e81 clears the enabled bit, removes the object (GameObjectManager vt+0x8) and
  re-adds it to list 2 (`Add(object, 2)` at 0x316eda; LevelObject::enable 0x316f55 adds it back to list
  0 at 0x316faa). So the walk never reaches a
  disabled NPC, and the port's skip of a disabled opponent is the original's reach (OG-423 review). The
  VM port already called
  `npcAttackTarget(object, 0)` (retail_script_vm.cpp); only the CityRender hook cleared.
* NPC::attackTarget(obj) 0x2fe339: equipWeapon(false, false); SetTarget(obj) when obj is given, else
  acquireTarget (the target is getAttackableTarget's only when the NPC has none) then SetTarget; and when
  +356 lacks 0x40: +356 = (+356 & ~0x800000) | 0x40, +452 = 0. NPC::enable stores +356 = 0, so what
  opcode 46 leaves on a disabled NPC is gone when it is enabled.
* GameObjectManager::getAttackableTarget 0x3160d9 (ported as `retailGetAttackableTarget`,
  world_host_npc_combat_binding.cpp): the nearest list-0 NPC at an attackable distance
  (getDistanceFromAttackableTarget 0x315f39: +4 bit 2, alive, the faction rules: a faction 2 NPC takes
  faction 1, a faction 1 NPC takes faction 2 with health > 25), then, for a faction 2 NPC, the Player when
  it is nearer or nothing was found. Juan_00 and LC_00 carry +4 0x240 (no bit 2), so no Loco ever targets
  them; a faction 1 NPC never takes the Player.
* NPC::applyDamage 0x2fed91: with +4 bit 2, +0xdc -= amount, then NPC::notifyAttacked 0x2fed45:
  SetTarget(source) (vt+0xdc) when there is a source, then EventManager::raise(EvNPC 16, state 9, npc)
  synchronously. Nothing in NPC::Update starts an attack on EvNPC 9; only an AIManager controller does.
* The GuardController (AI.md OG-423) is the only controller a fight NPC gets (+428 5, LocoGuard_00..03):
  state 3 at Enable (SetTarget(Player), +356 0x80), state 8 on EvNPC 9 or 18 (NPC::attackTarget(target)),
  state 10 on 19. So a hit starts an attack only for a guard; the Locos (+428 6) never answer one.
* PlayerTest::attack 0x305a1d: getCurrentWeapon, getWeaponType (twice), acquireTarget (0x305a52); a gun
  goes through isGun / ready / isFacingTarget / shoot (a lock without a target is released first: OG-706,
  PLAYER.md). With Fists: a downed target (category 5 / 8) within
  isTargetInRange(2 * range, cone) gets a kick (0x305b4e); otherwise, on the first press, goToIdle
  (0x305b60), then Character::punch (0x305b0c). Character::punch calls the target's Character::punched in
  the same call (no contact frame), so the victim's flinch (84 / 85 from Character::punched) and the
  damage land in the frame of the press. NPC::notifyTargeted only raises the Targeted / Untargeted events.

Opcode 46 in the scripts (26 commands, `build/reviews/OG-423/logs/op46_uses.txt`, from
`scripts/op46_uses.py`; NPCs enabled by the script itself, faction from the record or AttackAsGood /
AttackAsBad):

| Script, command | NPCs it reaches (faction) | Ported fight |
| --- | --- | --- |
| 5:260, 5:289 | MafiaA_00, MafiaB_01, YakuzaA_00 (2); Juan_00, LC_00 (1); 289 adds YakuzaB_01, YakuzaA_01, MafiaC_00, MafiaB_00 | no |
| 19:51, 19:79, 19:97 | Loco_00, Loco_01; then Loco_00..04; then Loco_00..04 and LocoGuard_00..03 (2) | script 19 fights |
| 20:93, 20:144 | Juan_00, ElToro_00, LC_00 (1); Loco_00..03 (2) | script 20 fights |
| 27:75 | Loco_00..02 (2); LC_00, Juan_00 (1) | script 27 fight (OG-438: the allies are fight bodies too) |
| 28:47 | LocoGuard_00..02 (2, +428 5) | script 28 guards |
| 30:81, 30:115 | Loco_00, Loco_01; then Loco_00..02 (2) | script 30 fights |
| 36:142, 36:215 | Latisha_00, Juan_00 (1); Loco_01, Loco_02 (2); 215 adds YakuzaA_00 (2) | script 36 fights |
| 39:144, 163, 183, 206, 231 | Juan_00 (1) with Loco sets (2) | no |
| 42:257, 286, 320 | Dilla_00, Latisha_00, Juan_00 (1) with Loco sets (2) | no |
| 50:76, 119, 157 | JuanPrison_00 (1), PrisonerB_02 (2); the PrisonerBMember (+428 2) of faction 0 do not join | no |
| 51:279, 331 | the prisoners (1); Warden_00..02 (2); WardenGuard_00 and Warden_03 / 04 (faction 0) do not join | no |

Scripts 17, 25, 26 and 31 have no opcode 46 (17, 25 and 31 use ActorAttack; 26's guard has its
GuardController).

Port (city_view.cpp, vulkan.cpp, retail_mission.*):

* The fused hook is `RetailMissionHooks::factionsAttack` (was `clearActorAttacks`). vulkan.cpp binds it to
  `CityPlayback::factionsAttack`: for every fight opponent that is not disabled, whose faction
  (`CityFightOpponent::faction`, AttackAsGood / AttackAsBad's store, or the record's) is 2 or 1: the clock's
  next animation -1, then `retailNpcAttackTarget(npc, NULL)` through the existing `MeleeNpc`; `attacking`
  and `attackIssued` mark it. The opponents go in name order (GameObjectManager's list order is not
  modelled; it decides only between equal integer distances and the order of the isHostileTo reads).
* `MeleeNpc::attackableTarget` is `retailGetAttackableTarget` over the CityPlayback Characters as list 0
  (the opponents, the payphone attacker, the Player) and `CityPlayback::factions` (the renderer's
  Factions::s_factions); the Side choice is gone. `MeleeNpc::factions` (Character::shoot) uses the same
  table.
* `meleeNotifyAttacked` (Character::punched / shooted's applyDamage) stores the source and raises EvNPC 9;
  `MeleeNpc::raiseNpcEvent` raises EvNPC to `CityFightAi`, the fight NPCs' AIManager (AI.md OG-423). The
  once-hit trigger is removed (`punchLocoOpponent`). An ActorAttack the ranged model does not take
  (`rangedTarget` without `scriptedRangedWeapon`) now issues NPC::attackTarget(target) at the next update
  instead of waiting for a hit.
* `updateMeleeNpc` runs NPC::_detect (`meleeDetect`, `retailNpcDetect`) while +356 has 0x80, with
  LevelObject::canSeeLevelObject (`retailLevelObjectCanSeeLevelObject`) in the same per-ray body world as
  CastRay (`meleeRayWorld`).
* `punchActor` lands the player's punch contact (Character::punched on the locked target in range and
  short of a wall) in the frame of the press, not at half the clip; the clip still blocks a new punch.
  (OG-453 replaced it with Character::punch in full; see the OG-453 section.)
* The scripted unarmed teams (`scriptedMelee`) no longer issue their own attack; opcode 46 does. Script 36's
  post-fight reset also clears `attacking` and `rangedTarget`, so the ActorAttack path does not re-issue.

Harness changes (vulkan.cpp), each still real input:

* Script 26: the armed shot now comes during the approach. The player stands 1000 cm in front of the guard
  (a teleport, as before; in front so NPC::_detect's facing test passes) with no input; the guard's
  GuardController goes to state 8 and fires its Beretta before any hit. Then the player is placed beside
  the guard and locks (Q) and punches (F) as before. The OG-422 order (shot after a punch) cannot work:
  once the guard has switched to Fists within 150 cm its +356 0x80 blocks the gun switch on distance.
* Script 26 start, script 28 arrival: the guards are checked under their GuardController (state 3 with
  0x80, or 8 if they already saw the player), not "not attacking".
* Script 27: after 75 (opcode 46) every Loco is checked attacking (0x40, attackIssued), not idle.
* Script 36: the isolated check now expects opcode 46's aim: the Locos on the player (Juan_00's +4 0x240
  is not attackable), Juan on a Loco. The step prints the player's vitals at each fight's start and end.

## The guard's give-up (OG-439)

GuardController states 2 and 1 are now reached: `updateMeleeNpc` raises EvNPC 26 (NPC::Update step 3,
0x3003e4), 1 (the movement branch's arrival, 0x300874) and 5 (the wait branch, 0x300280) as NPC::Update
0x2ffe0d does, and `CityFightAi::Npc::wait` is NPC::wait 0x2fd735. AI.md (OG-439) has the evidence and
the sequence; in short, a player who gets more than 2000 cm from an attacking guard is lost (19, state
10), the guard runs to where the player was, waits 6000 ms there (state 2), runs back to its post (state
1) and idles under its GuardController (state 3) until it sees the player again (18, state 8).

* The movement branch also serves every other fight NPC whose run is no longer an attack (+356 & 3
  without 0x40): it now steers to the destination and stops there (NPC::Stop: 212, 41
  civil_man_walk_to_idle in context 1, added to `cityMeleeClipNames`), where before the run clip kept
  carrying the NPC along its last heading. EvNPC 1 reaches only AIManager controllers (none for +428 6).
* Deviation: CheckDestination (a Box2D ray) is not modelled; the adjusted destination is the destination.
* `CityPlayback::clearFightOpponents` clears the opponents and drops the playback's AIManager (the
  OG-423 review's recommendation).

## Script 27's allies (OG-438)

Opcode 46 (script 27 75) reaches LC_00 and Juan_00 as well as Loco_00..02: the C2M501 arrival enables them (39
Enable(Marker_C2M5LC00, LC_00), 41 Enable(Marker_C2M5J00, Juan_00)), walks them to Marker_C2M5LC01 / J01 (40 / 42
ActorWalkTo) and leaves them enabled, so they are in GameObjectManager list 0 when 75 runs. They are now CityPlayback
fight bodies (`CityPlayback::locoOpponents`) through the existing MeleeNpc / updateMeleeNpc pieces:

* Records (shared_gameplay.gmap, `build/reviews/OG-423/logs/npc_records.txt`): +428 6 (Enable adds no controller:
  0x33bd96), +4 0x240 (no bit 2), faction 1, health 100, weapon 0 (Fists). Script 27 has no NPCWeapon; script 18 73
  NPCWeapon(LC_00, 0) also leaves LC_00 on Fists. Juan_00 was already prepared; LC_00 now is too
  (`cooperFightAllies`, city_assets.cpp: the arrival's NPCs still visible at its end, faction 1 or 2, not kill targets).
* The fight bodies spawn where the walks end (vulkan.cpp, the cooperNextArrival handoff), before the fight program's
  75. `CityPlayback::factionsAttack` issues NPC::attackTarget(NULL) on them: getAttackableTarget 0x3160d9 gives each
  the nearest Loco. For a faction 1 attacker and a faction 2 target there is no health test (0x316068 -> 0x3160b6:
  attacker faction 1 -> distance); the `getHealth > 25` test (0x316074..0x31607e) applies to a faction 2 attacker (a
  faction 1 target, 0x31606c / 0x316070, or a target hostile to it, 0x3160a8). NPC::attackCurrentTarget's drop of a
  target at or below 25 health (0x2ff5d1, `retailNpcAttackCurrentTarget`) is also faction 2 only, so an ally keeps
  punching a weakened Loco.
* No Loco takes an ally through getAttackableTarget (+4 0x240 fails 0x315f6a). A Loco an ally hits turns on him
  (NPC::notifyAttacked 0x2fed45: SetTarget(source)) and keeps him as target: his health never falls to 25. Its
  punches never reach him: for a target that is not the player (category 8, 0x2f71c6), Character::punch 0x2f710d
  calls Character::punched only if its +4 has bit 2 (0x2f71cc) and its category is 5 (0x2f71d2) or 3 (0x2f71d8), so
  he neither flinches nor loses health.
* Kills by an ally count for 79 (WaitKilled on the tags): the kill test is the Loco's health.
* (Corrected by OG-447.) The player's lock never takes an ally: PlayerTest::getAttackableTarget 0x303315 skips
  NPC::isHostileTo with Fists (0x30333c), but NPC::isTargetable (0x30338e) needs LevelObject +4 bit 2 (0x30120a),
  which +4 0x240 lacks. See "The player's lock and punch (OG-447)".
* The closing ends their part: its 105 PlayScript(84) runs 93, whose Disable(Juan_00, LC_00, ElToro_00, Latisha_00)
  moves them to list 2 (the closing's last placements); the port marks both fight bodies disabled when the closing
  ends (updateLocoFight does not run during the cinematic). Script 28's opcode 46 therefore does not reach them, in
  the original as in the port.
* Deviation (unchanged pattern): the bodies spawn with the Enable marker's yaw, not the walk's final heading; the
  attack turns them at once.

## The player's lock and punch (OG-447)

The player's lock on the default Play path (`CityPlayback::punchLocoOpponent` for the fight bodies, vulkan.cpp's
payphone block for the payphone Loco) is now the original's PlayerTest flow. Verified in the ARM build
(`llvm-objdump --mcpu=arm1136jf-s`) against `src/game/ai/PlayerTest.cpp`:

* **The lock button** is PlayerTest::toggleLock 0x301359. When targetLocked (+0x162) is set it calls
  `_SetTarget(0, true)`. Otherwise it flips lockRequested (+0x161) and clears +0x163. A full sweep of the code finds
  +0x161 stored only by `_SetTarget`, toggleLock, acquireTarget and the ctor, and read nowhere. So the lock button
  releases a lock and never takes one. Before OG-447 the port's Q press locked the nearest opponent; that was not the
  original. (The retail HUD does not even create a button of type 1: CHudManager::CHudManager 0x324c85 builds types
  0, 2, 3, 4, 5, 6, 7, 8, 10 and 11 only, and 18 is the cinematic skip, so COnFootControlHandler::handleLockPressed
  0x32e59d is unreachable on the touch HUD.)
* **The original's explicit lock-on is the camera tap**, not a button: CameraManager::processTouchRelease 0x333095,
  on foot, takes tappedTarget 0x332f95 (getClickedTarget 0x332cf5: enabled, visible, on screen, +4 bit 2, alive) and
  calls `_SetTarget(hit, true)`, or `_SetTarget(0, true)` when the tap hits the held target or nothing; a double tap
  releases. OG-449 binds it on the default Play path: a left click on a target locks it, a click on it again (or on
  nothing) lets it go (CAMERA.md "Tap targeting (OG-449)").
* **The attack button** is PlayerTest::attack 0x305a1d. It always calls acquireTarget 0x3035d1 first. acquireTarget
  returns when Character +260 (a target) is set. Otherwise it calls `getAttackableTarget(this + 4,
  WeaponManager::getCurrentWeapon(), NULL)`, then `_SetTarget(t, true)` (notifyTargeted, camera mode 1,
  goToCombatIdle, Lock::setTarget) and lockRequested = 1. So the first punch press takes the lock, and a held lock is
  never switched by a punch. With a gun attack then shoots or readies (the gun aim uses isFacingTarget when locked).
  With Fists it kicks a downed target or punches.
* **PlayerTest::getAttackableTarget 0x303315** (static in effect: r0 source, r1 weapon, r2 fallback):
  * melee = `getWeaponType() == 0` (0x303330 / 0x30333c).
  * Candidates come from GameObjectManager::GetFirst(0) / +0xc. Each must be s_type 5 (0x303374), NPC::isTargetable
    (0x30338e), LevelObject::isVisibleOnScreen 0x31696d (0x303396), and, unless melee, NPC::isHostileTo(source)
    (0x3033a2..0x3033ae).
  * range = (float)getRange, doubled for melee (0x3033d0). With melee a candidate with range² < d² is skipped
    (0x303414, fcmplt). A gun has no distance filter.
  * score = dot(normalize(cand - self), GetFront) × (1 - d²/range²) × (NPC +428 == 1 ? 0.6 : 1.0) (0x3034e8, literals
    0x3f19999a / 0x3f800000). The first candidate is taken, and only a strictly greater score replaces it (0x303544,
    fcmpgt). No candidate gives the fallback (NULL).
  * NPC::isTargetable 0x3011e5: not isDead, not Character::isDying (86 / 175), LevelObject +4 bit 2 (0x30120a, `lsls
    #0x1d`). Script 27's allies (+4 0x240) fail it, so the player never locks an ally, with Fists or a gun. OG-438's
    note that Fists could lock an ally was wrong.
* **PlayerTest::Update 0x304ec9's lock block** releases the lock when the target is dead (after onObjectKilled), when
  its scene node is hidden (a disabled Character), or when |normalize(target - player).z| > cosf(0.2617994f).

The port shares the retail function: `retailPlayerGetAttackableTarget` (world_host_player_attack.cpp, OG-276), with
`retailNpcIsTargetable` and `retailWorldNpcIsHostileTo`. `CityPlayerLockWorld` (city_view.cpp) adapts it. It lists
the enabled fight bodies (name order), then the payphone attacker, then the player (category 8, front from its yaw).
Flags4 is the record word plus bit 2 for a tagged body (NPC::tagForKill). Health, dying, faction, +356, +260 and
+428 come from the fight bodies. isVisibleOnScreen is `retailBatchFrustumIntersects` of the camera's
`RetailVisibilityFrustum` (`CityPlayback::viewFrustum`, set each frame by vulkan.cpp from the city camera node,
fov, near, far and the swapchain aspect) against the body's skin-mesh box, as `retailLevelObjectIsVisibleOnScreen`
(OG-350) does. A playback with no frustum refuses the call (logic_error). The weapon is the playback's
`RetailWeaponState` for the player (`MeleeGun::withLoaded`): Fists on CityPlayback.

* `CityPlayback::punchLocoOpponent`: Update's release tests, then the lock button (release only), then the punch
  press's acquireTarget (`playerAttackableTarget`), then the punch on the locked body. OG-451: with no lock the punch
  still swings (Character::punch picks its clip, draws lrand48 and plays the swing before the target test) and lands
  on nothing (0x2f71b4: +260 NULL goes to 0x2f71dc). The nearest-opponent stand-in is gone.
* The payphone (vulkan.cpp): the lock button releases `payphoneTargetLocked`. A punch press with no lock sets it
  when `CityPlayback::acquirePayphoneLock` picks the payphone attacker. Before ActorAttack the attacker is still a
  cinematic placement; it is a candidate with its record words and the rest-pose skin box. So script 17's 108
  WaitForLock passes on the first punch press with the Loco on screen within 300 cm, as in the original (111
  HudHighlight(3) blinks the attack button, not the lock button).

**Character::punch's target filter on the player's punch.** `retailCharacterPunchTarget` (retail_character.cpp) is
the filter Character::punch 0x2f710d applies (0x2f71b2..0x2f71dc, 0x2f73d0):
* A category 8 target passes when PlayerTest +372 is 0. With +372 set it re-reads s_type and goes to the 5 / 3 tests,
  skipping bit 2.
* Any other target needs LevelObject +4 bit 2 (0x2f71cc).
* Category 5 then gives punched (isTargetInRange, victimHittable); category 3 gives applyDamage(5).

`retailCharacterPunch` calls it, for the NPC's punch and (OG-453) the player's. A
body without bit 2 (an ally, +4 0x240) takes no flinch, damage, sound or NPC::notifyAttacked from the player's
punch. Before OG-447 the player's punch flinched any body and only the damage tested bit 2.

Deviations and open items:
* Spawned ambient pedestrians are not candidates (they are not Characters on this path).
* OG-499: onObjectKilled (0x304c05) on a release by death is ported (`CityPlayback::updateLocoLock`): the shared
  `cityPlayerOnNpcKilled` (lrand48 draw and
  kill line for NPC +428 0 to 3; the city Locos are +428 6 and the LocoGuards +428 5, so none draws), then
  EvPlayer(22, 0 / 7 / 1) by +4 bit 7 and +428 through the session's AIManager. The release still uses health <= 0
  as Character::isDead's (+236 0x2000 / 0x4000) proxy.
* OG-507: the lock block runs once per frame on foot whatever the attack path (`CityPlayback::updatePlayerLock`,
  from vulkan.cpp's stepFrameFight before punchLocoOpponent / punchPayphoneOpponent and updatePlayerFight).
  On foot PlayerTest::Update runs checkForWeaponReload (0x30510a), the lock block (0x3051f0), updateAnim (0x30539a),
  then CControlManager::update (0x30541e -> 0x304fc2); the presses (toggleLock, attack -> acquireTarget) reach
  PlayerTest from the event pump before the states update and the list-0 walk. CityRender runs the presses after the
  walk (inside the attack path), so the block runs between the walk and the presses: the original's cyclic order
  (walk, lock block, presses) is kept, and every press follows a block that saw the deaths before it. The driving path (Character +0xec 0x800, 0x304f92) skips the block; the death bits do not
  (0x30501e / 0x30505e go on to 0x304f84). The target is PlayerTest::_GetTarget's: locoLockTarget, else the payphone
  attacker's lock (the caller's payphoneTargetLocked): its body once ActorAttack made one (dead: onObjectKilled with
  its +428 and +4, then let go; hidden or near-vertical: let go), else WaitForLock's placement (hidden or
  near-vertical: let go). WaitKilled's showHighlight(-1) (0x316d09: material flags and animators) no longer drops the
  lock. Scripts 25..28 fight through punchPayphoneOpponent, so their dead targets are now let go and the next press
  acquires another (build/reviews/OG-507 notes.md for the moved pins).
* OG-507 review: the lock block's hidden test is the scene node's isVisible (ISceneNode vtable +0x48 = 0x272881), and
  LevelObject::disable 0x316e81 hides the node (setVisible(false), vt+0x50, 0x316eb8). Disable also lets the lock go
  itself: when PlayerTest +0x108 is the disabled object it calls Character::SetTarget(NULL) (vt+0xdc = 0x2f147d, a bare
  store to +0x108, 0x316f16..0x316f26; no _SetTarget, no onObjectKilled), and Lock::setTarget(NULL) when Lock +4 is it
  (0x316f28..0x316f38). So a disabled target never stays locked in the original, and a lock cannot outlive its
  script's Disable. The port lets the next lock block release a disabled target (the same release without
  onObjectKilled, one block later). Open: in an occupied car or a GSBlockingTutorial frame the port keeps the disabled
  lock until the next on-foot block, where the original drops it at the Disable.
* OG-507: Character::die (0x2f2e9c..0x2f2eae) runs Lock::setTarget(NULL) only, when Lock +4 names the dying
  Character: Lock +4 and the billboard, not PlayerTest +0x108. MeleeNpc's die keeps locoLockTarget and records
  `lockTargetDied`, which hides the lock from Lock +4's CityRender reader (LevelObject::CastRay's lock test) until the
  lock block lets the target go. NPC attackers have their own release in NPC::attackTarget() (0x2ff602..0x2ff642: a
  dead +260 is stored NULL), already in the ported `retailNpcAttackCurrentTarget`.
* OG-451 removed the no-lock nearest-opponent punch. (OG-453: the swing draw and sound are now modelled, with or
  without a target.)
* PlayerTest::Update's continuous orientTowards on the locked target is not ported. The punch still faces its body.
* The city player has only Fists, so the gun branch (the hostility test, no distance filter) runs only in the shared
  function and its tests (`verifyPlayerLock`, city_collision.cpp; world_host_player_attack tests).

## The player's punch is Character::punch (OG-453)

The press path, checked against the ARM (logs in port/build/reviews/OG-453/logs):

* COnFootControlHandler::handleAttackPressed 0x32e76d with Fists: a press while +240 has 0x10000000 (a punch clip)
  and no automatic press pending sets unknown28[3] (a buffered press); then PlayerTest::attack(first) with
  first = !unknown45 || unknown13. handleAttackHeld does nothing with Fists. handleAttackReleased 0x32e69d stamps
  unknown28[2] and clears a pending automatic press.
* CControlManager::update 0x32d72d (PlayerTest::Update 0x304fc2): unknown45 = now <= release + 500 ms. While +240 has
  0x10000000 it returns; then a buffered press raises EvVirtualButton Pressed (one more attack, first false) and the
  next update Released.
* PlayerTest::attack 0x305a1d, melee tail 0x305ae6..0x305b64: a downed category 5 / 8 target within twice the
  weapon range and the cone is kicked; otherwise first goes to the idle (Character::goToIdle 0x2f1cfd: 165), then
  Character::punch 0x2f710d (no PlayerTest override).
* Character::punch: from 89 it takes s_fistsCombatSequence[+224] (+224 reset to 1 when it equals +228; +240 |=
  0x10000000); from the idle 165 it takes [0] 144 (+240 |= 0x1c000000, +224 = +228 = 1); any other animation returns
  with no draw. Then lrand48() % 3 (0x2f716c) picks the swing sound: 0 145 (playEx 0x2f71a8), 1 146 (0x2f72a0), 2 154
  (0x2f721e); no position, default priority. Only then the target test (0x2f71b4) and Character::punched with the
  attacker's clip, and nextPunch. The draw picks the sound, not the clip.
* A punch clip's end goes through Character::switchCombatAnimation to 89 (+240 &= ~0x10000000, |= 0x20000000).

What runs (city_view.cpp): `retailPlayerAttackMelee` (world_host_player_attack.cpp, the melee tail of
`retailPlayerAttack`) over a player adapter (`MeleePlayerAttack`) whose punch and kick are `retailCharacterPunch` /
`retailCharacterKick` on the player's `MeleeNpc` (playerCombat: clock, +224, +228, +240). `cityPlayerAttackInput`
models the release stamp, the 500 ms window, the buffered press and its Released raise. The player's clock now holds
144 / 90..95 / 89; `playerPunching()` replaces the `playerPunchMs` stand-in timer. Win32 reports the F / gamepad Y
release (`takePunchRelease`). The lock (getAttackableTarget, the payphone acquire) goes to 89 through
Character::goToCombatIdle as _SetTarget 0x3012c4 does.

Effects: every punch press that runs draws once more from the shared lrand48 stream and plays a swing; the harness
presses F as soon as a clip ends, so its presses fall inside the 500 ms window and run the combo (144, 92, 93, 95 with a
knockdown, 94) and kick downed targets. Script 26 to 28's fights take longer (see the review vitals).

Deviations and open items:
* The orientTowards stand-in facing (OG-447) is kept.
* The 5000 ms combat exit (goFromCombatToIdle): ported by OG-457 (below).
* The old wall test is dropped: Character::punch has none.
* The payphone's buffered press re-runs the acquire since OG-457.
* Walking, the 86 / 162 / 164 ends and the drawn reaction clips: OG-457 (below).
* The release stamp: the CControlManager ctor 0x32d235 zeroes unknown28[2] (+0x24), which against the device's real
  time never opens the window; the port's stamp is unset until the first release (review fix: a 0 stamp against the
  playback's clock, which starts at 0, opened the window for the first 500 ms).
* OG-457 ports COnFootControlHandler::handleStickMove 0x32e615's resetStickState and the CControlManager lock (below).
  The "ControlManager lock" this section and the code called the punched 86 / 164 was not one: no Character::punched
  path calls CControlManager::lock.

## The rest of the player's attack button and clock (OG-457)

Checked in the ARM build (`llvm-objdump --mcpu=arm1136jf-s`, listings in port/build/reviews/OG-457/logs) against the
matched sources (COnFootControlHandler.cpp, CControlManager.cpp, Character.cpp, PlayerTest.cpp):

* **The stick closes the window.** COnFootControlHandler::onEvent 0x32ed5d passes EvStickMove (7) to
  handleStickMove 0x32e615 only while unknown12 (handler +0xc) is set. With a magnitude above 0 (`__aeabi_fcmpgt`
  0x32e620) it calls PlayerTest::move, sets unknown13 (+0xd) and stores 0 in CControlManager +0x24, unknown28[2]
  (resetStickState, 0x32e63c). A 0 against the device's real time closes the 500 ms window. unknown12: the ctor sets
  it, handleAttackPressed clears it (0x32e7cc), CControlManager::update sets it when no punch clip runs and no press
  is buffered (0x32d856), CControlManager::unlock 0x32d445 sets it. On the default Play path the on-foot WASD /
  gamepad stick movement (`Win32TouchInput::movement`) is the virtual stick: a frame with a non-zero movement is a
  stick move (vulkan.cpp passes it as `stickMoved`; not while seated or under a blocking tutorial).
* **The CControlManager lock.** onEvent returns while CControlManager +0x14 is set (or in a cinematic): no stick
  move, press or release reaches a handler, and CControlManager::update's own Pressed / Released raises are dropped
  (the update still sets unknown44 before its Pressed raise). The lock's callers (every `bl CControlManager::lock`
  in the library): GS3DStuff::unload 0x2de92a, Character::openVehicleDoor 0x2f508c / 0x2f50be,
  PlayerTest::updateCarInteraction 0x3041a2, PlayerTest::stopDriving 0x3047c6, ContactListener::Add 0x320c64 (a car
  hits the player), CControlManager::exitSniping 0x32d470, COnFootControlHandler::onEvent 0x32eeca (sniping),
  Script::executeCommand's fades 0x33ae90 / 0x33aeea / 0x33c9ac / 0x33c9f2 and ScriptManager::setState 0x33f288. No
  Character::punched path locks: the punched 86 / 162 / 164 is no lock, and a press or release during it reaches the
  handlers (the press's goToIdle and Character::punch refuse; nothing swings). On this path `controlsLocked()` is the
  player's car door action; the fades and cinematics already keep the attack button from the playback.
* **The 5000 ms combat exit.** CControlManager +0x18 combatTimestamp is stamped by every attack press (0x32e7ae) and
  release (0x32e6ba), zeroed by the ctor (0x32d24e) and by the lock button when a target is held (handleLockPressed
  0x32e5b2). Each press ends in CControlManager::enterCombat 0x32d4cc: combatTimestamp = now when 5000 ms old (never,
  right after the press's stamp), PlayerTest +0x164 combatMode = 1. CControlManager::update 0x32d72d, before its Fists
  part: `!targetLocked (+0x162) && combatMode && now >= combatTimestamp + 5000` (literal 0x1388 at 0x32d8ac) ->
  exitCombat 0x32d1ec (combatMode = 0) and Character::goFromCombatToIdle 0x2f27c9 (0x32d79e): +240 &= 0xf3ffffff,
  then 89 selects 96 (combat_hand_to_idle, anim_ingame clip 96), any other animation getSpecificAnimation(165).
  96's end goes through Character::switchCombatAnimation to the idle 165 (PlayerTest::switchAnim's own case 96 is
  never reached: switchCombatAnimation returns true for it first).
* **The payphone's buffered press** is one more PlayerTest::attack, so its acquireTarget runs again with no lock
  (`acquireLock`, vulkan.cpp's acquirePayphoneLock as at a seen press).
* **Clip ends** (PlayerTest::updateAnim -> PlayerTest::switchAnim 0x303bb9): a deferred animation (+0xf8) goes first
  (setAnimation(next, 1.0f, true, true, false), next = -1, 0x303bce..0x303bec); else Character::switchCombatAnimation
  0x2f517d (retailCharacterSwitchCombatAnimation) for every clip on the player's clock: 86 (and 175) move +240 0x2000
  to 0x4000, then 86 / 87 / 88 / 162 / 175 clear the animation; 164 selects the idle with +240 &= ~0x80000000, the
  hit-by-car clear and CControlManager::unlock; 96 the idle. Then PlayerTest::Update (0x3053f6..0x305444, after
  updateAnim): isCurrentAnimation(-1) with health selects 164.
* **Drawn**: CityRender draws the player with any clip on its clock (`cityPlayerCombatClip`): the reactions 83..86,
  162, 164, the punch / kick clips, 89 and 96. The camera's root height follows the same clip.
* **Walking**: PlayerTest::move 0x3026b9 returns over an animation canAnimationBeInterrupted refuses (86, 164) and
  otherwise selects its run, so the walk replaces any other clip on the player's clock (it was 89 only).
* **The player's category 8** is one fact (`meleeCategory`) for the player's own Character, another Character's view
  of it and Character::punched's victim test.

Deviations and open items: see OG-461 below (all four OG-457 items are closed there).

## The CControlManager lock word and the stick (OG-461)

Checked in the ARM build (`llvm-objdump --mcpu=arm1136jf-s`, listings in port/build/reviews/OG-461/logs):

* **The lock word.** CControlManager::lock 0x32d1bd runs the active handler's releaseKeyboardKeys and stores +0x14 = 1;
  unlock 0x32d445 sets COnFootControlHandler unknown12 when the on-foot handler is the active one (`[r0] == [r0 + 4]`)
  and stores +0x14 = 0. `CityPlayback::controlLockWord` is the word (controlLock / controlUnlock); `controlsLocked()`
  is the word or the car door action, which stays a state (its end, PlayerTest::updateCarInteraction 0x304288 /
  finishedStopDriving 0x301e9a, calls controlUnlock from the attack button's update; OG-465: the door locks and
  unlocks the word itself, and `controlsLocked()` is the word alone). Every unlock clears the whole
  word: the player's 164 end (0x2f555a, `MeleeNpc::controlUnlock`), the door's end, the script locks' ends and
  GSFailure::dtor 0x2e1fc2 (PlayerTest::Respawn 0x304b96) at the retry. releaseKeyboardKeys has no CityPlayback
  counterpart: the movement is read from Win32TouchInput each frame and the lock drops it.
* **The 13 lock callers** (every `bl 0x32d1bc`; logs/lock_callers.txt, logs/unlock_callers.txt):

  | Caller | Site | On the default Play path |
  | --- | --- | --- |
  | GS3DStuff::unload | 0x2de92a | the level unload; GS3DStuff::load unlocks (0x2e04a6): a new CityPlayback starts unlocked |
  | Character::openVehicleDoor | 0x2f508c, 0x2f50be | the car door action (state, as OG-457) |
  | PlayerTest::updateCarInteraction | 0x3041a2 | the car door action |
  | PlayerTest::stopDriving | 0x3047c6 | the car door action (the exit) |
  | ContactListener::Add | 0x320c64 | a car hitting the player (characterVehicle, `&actor == playerOwner`): unreachable, the player has no Box2D body in CityRender's world (city_vehicle_physics' ContactListener host refuses `hitByCar` / `lockPlayerControls`, OG-464's file) |
  | CControlManager::exitSniping | 0x32d470 | only with the sniper handler active (weapon 8 / 9); exitSniping unlocks itself (0x32d4a4). OG-504: ported (`RetailSnipingControls`, VEHICLE.md "OG-504") |
  | COnFootControlHandler::onEvent | 0x32eeca | the attack press with weapon 8 / 9 (enterSniping). OG-504: ported (`cityPlayerEnterSniping`, VEHICLE.md "OG-504") |
  | Script::executeCommand FadeOut 42 | 0x33ae90 (each step), 0x33c9ac (start) | ported: `cityScriptFadeRunning` |
  | Script::executeCommand FadeIn 41 | 0x33aeea (each step), 0x33c9f2 (start) | ported: `cityScriptFadeRunning` |
  | ScriptManager::setState | 0x33f288 (a cinematic starts) | ported: `cityInCinematic` |

  The fades unlock at their end unless a cinematic runs (0x33c936 -> 0x33cb54, 0x33c95a -> 0x33cb9c); setState
  unlocks when the cinematic ends (0x33f42a). `CityPlayback::syncScriptControlLock` runs once per frame from the frame
  loop before the frame's input (onEvent runs from the event pump, before the states update). The script fades are
  the ones CityRender draws (payphoneRevealMs, script19FightFadeMs, nextMissionFadeMs, and returnToLcFadeMs /
  hummerArrivalFadeMs before their Wait). Script::executeCommand's other unlocks (0x33c00c after ActorGetIn's
  initDriving(false), 0x33c02c) and Character::exitVehicle's (0x2f615c, a driver NPC) have no CityPlayback caller; the
  scenes they run in end in setState's unlock.
* **The lock button** is dropped under the lock (onEvent): the Loco fights' and the payphone's.
* **The walk is the stick.** `playerStickAccepted()`: unknown12 (`attackControl.stickEnabled`) and no lock, and
  PlayerTest::move's own return over 86 / 164. It replaces the `playerPunching` stand-in: unknown12 is clear from an
  attack press (0x32e7cc) until CControlManager::update sees no punch clip and no buffered press (0x32d856).
* **The stick events** (`cityStickEvents`): a held movement is EvStickMove, its return to none EvStickReleased; none
  in a cinematic (onEvent returns), seated or under a blocking tutorial. EvStickReleased with unknown12 set and no
  lock is handleStickReleased(false) 0x32e5ed: PlayerTest::stopMoving, then with PlayerTest +0x164 combatMode
  PlayerTest::resumeAttacking 0x3015b9 (+0x148 = 1, +0xf0 &= 0xfffffdff: `retailPlayerResumeAttacking`, shared with
  RetailWorldControlsFoot), unknown13 = 0. The press's handleStickReleased(true) runs it too. No function of the
  library reads +0x148 (only the ctor 0x30375c and resumeAttacking store it).
* **The attack button with no payphone attacker** reaches handleAttackPressed: PlayerTest::attack's acquireTarget
  walks the fight Characters (none outside the fights: no lock) and Character::punch swings, draws lrand48 and plays
  its sound at nothing (0x2f71b4). Before ActorAttack, the lock WaitForLock waits on names no Character: none.
* **CControlManager::update runs while the player is on foot and alive.** On foot is the original's: update returns
  unless the on-foot handler is active (after its sniper part). PlayerTest::Update calls it whatever the health
  (0x304fc2), but on this path the dead player has no Character::die state (its 86 ends at -1, which the 5000 ms
  exit's goFromCombatToIdle would turn into the idle 165): the death in a fight fails the mission in the same frame
  (s_failure 5, GSFailure on top: no PlayerTest::Update), so only the death frame and a death outside the fight
  scripts differ. Kept, as before.

Deviations and open items (OG-465 closes the first two; see below):
* ~~The car door lock is a state, not a word~~ (OG-465: the word).
* ~~PlayerTest::move keeps the player running when the stick's events stop under a lock~~ (OG-465: checked, not
  reachable on the default Play path).
* The order of one frame's input and the locks is approximated: the script locks are synced before the input, the
  door's end in drive() and the 164 end at the fight update.

## The rest of the player's CControlManager input (OG-465)

Checked in the ARM build (`llvm-objdump --mcpu=arm1136jf-s`, listings in port/build/reviews/OG-465/logs/arm):

* **Real-input coverage of the frame loop's call sites.** `--opening-retry-smoke-test` goes on past the payphone
  handoff with the window's W and F keys. W is held and F pressed every 8th frame through script 17's FadeIn after
  the payphone cinematic (FadeIn 41 locks at each step, 0x33aeea / 0x33c9f2; its end unlocks, 0x33c95a -> 0x33cb9c).
  For its 15 locked frames the player neither moves nor punches. After the unlock the held W walks (205 cm in 30
  frames) and F punches. The walk then stays off for the 15 frames unknown12 is clear: 14 under the punch clip 144
  and one over the combat idle 89, until CControlManager::update 0x32d856 sets unknown12 again. That idle frame
  tells the stick gate from the old `playerPunching` stand-in. The two vulkan.cpp mutants the OG-461 review built
  now fail it:
  * V1 (no `syncScriptControlLock` call) fails at the FadeIn's first frame;
  * V3 (the walk gate back on `playerPunching`) fails at the idle frame.

  The new lines follow the retry smoke's own lines, so its earlier output is unchanged. The step runs under
  `vulkan_validation_opening-retry-smoke-test` too.
* **Found by it: script 17's lock program needed ScriptManager +78.** HudHighlight 111 0x339de8 blinks only with
  tutorials enabled. The payphone lock script's hooks did not bind `tutorialsEnabled`, so its first step (the frame
  after the FadeIn) threw "unbound host". It is now bound as at the fight and shop sites
  (`scriptManagerTutorials().tutorialsEnabled()`). No earlier smoke or matrix case ran that frame.
* **The door lock is the word.** `beginDoorAction` / `endDoorAction` (drive()'s door action) lock and unlock the word,
  as Character::openVehicleDoor 0x2f508c / 0x2f50be, PlayerTest::updateCarInteraction 0x3041a2 / 0x304288,
  PlayerTest::stopDriving 0x3047c6 and finishedStopDriving 0x301e9a do. `controlsLocked()` is the word alone, so:
  * any unlock during the door action ends the lock (the 164 end, a fade's end);
  * a door action that teleportTo abandons (+372 = 0) leaves the word to the next unlock, which is the scene's
    setState or fade end.

  `AttackControl::doorLocked` and its edge test are gone. finishedStopDriving unlocks only outside a cinematic. drive()
  never runs in one (the frame's walk block excludes cinematics and the scene-end frame), so the unconditional
  `endDoorAction` agrees. The native door feed's own calls (CityPlayerCarHost::lockControls / unlockControls,
  RetailPlayer::updateCarInteraction / stopDriving / finishedStopDriving) stay counted-only. They belong to the door
  feed (OG-462's resource), and wiring them would make two writers of the word. See the follow-up below.
* **The car and shop buttons follow the lock, not the punch.** COnFootControlHandler::onEvent drops every button but
  the skip under the lock or a cinematic. Otherwise:
  * a car button release is handleEnterCarPressed 0x32e5d9 -> PlayerTest::initDriving(true) 0x301911, which tests
    only isInCinematic;
  * a shop button release is handleEnterShopPressed 0x32e5bd -> Shop::trigger(true) of the closest shop.

  Neither reads unknown12 or the punch. Hence:
  * `carButtonAccepted()` (no lock) gates cityPlaybackCarEntry and drive()'s `interact`;
  * `canEnterShop` tests `controlsLocked()` in place of `playerPunching()` and the door action.

  drive() runs during a punch: GS3DStuff::update steps every Vehicle (a parked car coasts) and PlayerTest::Update runs
  its car interaction. Before, the punch skipped the whole drive(), so the door sounds and the coast stopped. An entry
  over an interruptible clip replaces it, as PlayerTest::moveTo's run does on the way to the door (setAnim at
  0x3024a2). This is `cityPlayerRunReplacesClip`, shared with walk(). The walk's end, PlayerTest::onTargetReached
  0x3017b0, clears combatMode (+0x164 at 0x3017b8; RetailPlayer::onTargetReached does too), so the entry clears
  `attackControl.combatMode` (OG-465 review). Before, the stale combatMode ran the 5000 ms combat exit's
  goFromCombatToIdle on the first on-foot frame after the exit; over the clock's -1 it changes no clip, and the matrix
  logs are unchanged by it.

  Every entry in the matrix's checkpoints 25 and 26 happens over the combat idle 89 with combatMode set, left from
  the fight before the drive. Before, that idle stayed on the player's clock through the drive into script 28's guard
  fight. Now the fight starts from PlayerTest's own animation:
  * cp25_2 loses 132 of 500 vitals instead of 172;
  * cp26_3 fights 696 frames instead of 698.

  A build without the entry's replacement gives b129's logs exactly. drive() running during punches and the door
  lock in the word change nothing there: in punch frames the parked car never moves and draws no lrand48.
* **Walking under a lock: checked, not reachable on the Play path, not ported.** The original keeps running:
  * releaseKeyboardKeys 0x32e55c zeroes only PlayerTest +0x17a..+0x17d;
  * PlayerTest::Update 0x3051c4..0x3051ec calls PlayerTest::move each frame for a set key, and nothing else when
    none is set;
  * the stick's EvStickMove / EvStickReleased and the key-up stopMoving are dropped under the lock.

  So PlayerTest keeps the move state of its last PlayerTest::move until a stopMoving 0x3019c9 or Stop 0x301a3d. Every
  lock the port's walk block sees starts with PlayerTest stopped:
  * script 17's FadeIn and script 19's FadeIn follow a cinematic, whose setState calls goToIdle, or a seated player;
  * the door lock starts at a car press, which seats the player;
  * every entrance FadeOut follows a WaitCheckpoint / WaitCheckpointCar whose checkpoint has +96 set (case 64
    0x33a8fe calls LevelObject::Stop on the player), or a StopObject(Player).

  359 of the 370 retail checkpoints have +96 set, CheckpointMission_LC (the mission marker) among them
  (logs/arm/checkpoint_stops.txt). The 11 without it are not on the route. The port's walk stopping with the stick's
  events can therefore not be told apart, and the persistent move state is not added.
* **The city AttackControl stays beside RetailControlManager.** It duplicates RetailControlManager's melee state
  (combatTimestamp, unknown28[2..3], unknown44 / 45) and its on-foot handler. Folding it in is not safe here:
  * RetailControlManager needs a RetailControlHost of about 60 virtuals (vehicle, camera, radio, menu, HUD, sniper)
    and a RetailEventManager the city frame does not raise into;
  * the city path's WASD is the virtual stick (OG-457), while RetailOnFootControlHandler models the keyboard keys
    (setMovementKey / stopMoving on key up);
  * AttackControl's unset timestamps (`std::optional`, the city's real time starts at 0) stand in for the original's
    0 against a device time that is never small;
  * the fights' lost vitals (212 of 500 in cp28_5) run through it.

  A merge has to bind a CityPlayback RetailControlHost and route the city input through the event manager, driving
  included. That is its own task.

Open items:
* Wire CityPlayerCarHost::lockControls / unlockControls to the word once the door feed (OG-462) settles, and drop
  `beginDoorAction` / `endDoorAction`'s own lock then. finishedStopDriving's in-cinematic skip comes with it.
* The car entry is immediate (no PlayerTest::moveTo approach), so the punch clip is replaced at the press, not when
  the approach starts. Whether Character::setAnimation keeps +240's 0x10000000 when the run interrupts a punch is
  not modelled (switchCombatAnimation clears it only at the clip's end); the run helper keeps walk()'s behaviour.

## _SetTarget(NULL, ...) of an old NPC target (OG-564)

PlayerTest::_SetTarget 0x301261 starts, whatever the new target, with the old one: `ldr r0, [this, #0x108]`
(0x301270); non-NULL and `LevelObject::s_type[old +0x24] == 5` (0x30127e..0x30128c) call
`NPC::notifyTargeted(old, false, this + 4)` (0x301302..0x301308) before the +0x108 store (0x301292). The untargeted
branch of NPC::notifyTargeted 0x2fedad reads WeaponManager::getCurrentWeapon (0x2fedc8) without dereferencing it,
raises EvNPC {16, 4, npc} on Application +0x38 (0x2fedd4..0x2fedec) and stores nothing (+312 stays). The NULL tail:
+354 = 0 (0x301312), +353 = 0 (0x301316), +355 untouched; CameraManager +0x10 == 1, or changeCamera with
`+0xf0 & 0xfe` clear, enters mode 0 (player + 4, 0.3, 0); Lock::getInstance()->setTarget(+0x108).

The three NULL callers, checked in the ARM text:
* PlayerTest::Stop 0x301a3d: `_SetTarget(NULL, false)` at 0x301a68 (r1 = 0 at 0x301a62, r2 = 0 at 0x301a66).
* PlayerTest::Respawn 0x3049e5: `_SetTarget(NULL, false)` at 0x304a3c (0x304a34 / 0x304a3a), after +0xf0 = 0
  (0x304a2e) and +424 = 0 (0x304a36).
* NPC::_arrest 0x2fd6c1: with GetPlayer() +417 clear, `_SetTarget(NULL, true)` at 0x2fd6de, then +424 = 1 (0x2fd6e8).

The shared body, setRetailPlayerTarget (retail_character_target.cpp), already raises the old category-5 target's
notifyNpcTargeted(false) first; RetailPlayerObject::stop / respawn and RetailWorldNpcCombat::playerClearTarget (the
world layer's NPC::_arrest callee) reach it, and RetailWorldPlayerTargets (world_host_targets.cpp) forwards it to
retailNpcNotifyTargeted on the native RetailNpc. retail_lock_test --assets now pins that path against an original
execution of Stop and _arrest (54 rows: old NULL / NPC / vehicle, camera mode 0 / 1, flags240 0 / 2): the EvNPC comes
before the +0x108 store and Lock::setTarget(NULL), a vehicle (category 3) or NULL old target raises nothing, +312 is
left as it was. Dropping the notify from setRetailPlayerTarget fails it.

## The old lock's notify in CityRender's _SetTarget(NULL) (OG-564, OG-605)

PlayerTest::_SetTarget 0x301261 reads the old target (+0x108, 0x301270). If it is not NULL and is an NPC
(`s_type[old+0x24] == 5`, 0x30127e..0x30128c), it calls `NPC::notifyTargeted(old, false, this + 4)` (0x301302) before
the +0x108 store (0x301292) and Lock::setTarget. The false branch of notifyTargeted 0x2fedad reads
WeaponManager::getCurrentWeapon (0x2fedc8; the result is unused), raises EvNPC {16, 4, npc} and stores nothing at
+312 (that store, 0x2fee08, is on the true branch only). The shared layer (`setRetailPlayerTarget`) already did this.
OG-605 ports it into CityRender's playback:

* `CityPlayback::clearPlayerTarget(opening, terrain, payphoneTargetLocked)` calls `notifyPlayerTargetReleased`, then
  resets the lock. The old target is `playerLockMelee`: the fight Character named by `locoLockTarget`, or, while the
  payphone lock is held, the payphone attacker from ActorAttack (29) on (`payphoneMelee`). Both are NPCs (category 5).
  The EvNPC goes out through the fight NPCs' AIManager (`MeleeNpc::raiseNpcEvent(4, token)`). A NULL WeaponManager
  throws (the original's NULL `this`). A payphone lock taken before ActorAttack names WaitForLock's placement, which
  has no Character on CityRender. That case is counted (`playerTargetReleaseWithoutCharacter`) and raises nothing.
* The callers pass the opening, the terrain and the payphone lock:
  * playerTestStop: PlayerTest::Stop 0x301a3d, `_SetTarget(NULL, false)` at 0x301a68, reached from
    failureScreenDestroyed.
  * cityPlayerClearTarget: Respawn, 0x304a3c.
  * The arrest adapter's playerClearTarget: NPC::_arrest, `_SetTarget(NULL, true)` at 0x2fd6de. It also needs
    `arrestPayphoneTargetLocked`, or it stays unbound.
  * FPSCamera::enter: `_SetTarget(NULL, false)` at 0x333f9a, after CHudManager::sniping and before hideMesh and the
    unlock.
* The 1-argument `playerTestStop` / `failureScreenDestroyed` are kept for the scene-less tests. They refuse a fight
  Character lock, whose notify needs the scene.
* Counters: `playerTargetReleaseNotifications` and `playerTargetReleaseWithoutCharacter`.

Diagnostic: OPENGANGSTAR_OG564_NO_RELEASE_NOTIFY=1 restores the reset without the notify, byte for byte.

# OG-613

A car that despawns while it is an NPC's target (Character +260).

Original (libsanangeles.so, `llvm-objdump --mcpu=arm1136jf-s`):
* Vehicle::OnDespawn 0x310e75 runs vt+0xa0 Vehicle::cleanTargets 0x30a491 (0x310ec2). cleanTargets walks
  GameObjectManager list 0. On each category-5 object (an NPC):
  * +0x104 == this: vt+0xdc NPC::SetTarget(NULL) (0x30a512).
  * +0xc4 == this: stores 0 (0x30a50c).
  * vt+0xbc getVehicle == this: vt+0xb8 setVehicle(NULL) (0x30a4e8).
  On each category-3 object (a Vehicle): +0x8c == this stores 0. Vehicle::disable 0x310fa9 runs the same call.
* For the Player, OnDespawn itself clears the target. If +0x108 == this, it calls (Player+4) vt+0xdc SetTarget(NULL)
  and then PlayerTest::_SetTarget(NULL, true) (0x310f68..0x310f7a). It also clears +0xc8, getVehicle, +0x170 and
  +0x138.
* No event clears a target. The despawn's two events reach AIManager::onEvent 0x340741: EvObjectDespawn 0x12 from
  GameObjectManager::despawn, and EvVehicleDeactivated 0x15 from OnDespawn. Both remove only the AI whose subject is
  the object. No other onEvent tests 0x12 or 0x15 as an event id.
* A despawned SpawnPoint car has a node pool, so OnDespawn's vt+0x04 Vehicle::dropSceneNode 0x309f0d calls
  LevelObject::dropSceneNode 0x316e1d, which sets +0x10 to NULL. LevelObject::GetPosition 0x31684d then reads
  +0x10 with no test. So the original never asks a despawned car target for its position, because cleanTargets has
  cleared every target that names the car. It does not read stale memory of the pooled Vehicle.

Port:
* Vehicle::cleanTargets has one shared body per object:
  * `retailVehicleCleanCharacterTargets` (category 5), over `RetailVehicleCleanTargetsCharacter`. Its rows are
    +0x104, SetTarget(NULL), +0xc4, getVehicle and setVehicle(NULL).
  * `retailVehicleCleanVehicleTarget` (category 3).
* RetailVehicle::cleanTargets (the world session's native Characters) runs these bodies. A renderer whose NPCs are
  not native RetailCharacters can answer the same rows over its own words.
* CityRender does not call them yet. Its SpawnPoint car despawn (vulkan.cpp despawnCitySpawnSlot) does not clear a
  CityMeleeState::vehicleTarget, so MeleeNpc::objectPosition's OG-487 throw stays reachable there. The follow-up is
  in port/build/reviews/OG-613/notes.md. Once CityRender clears the targets on despawn, that throw marks a state the
  original cannot reach: the GetPosition NULL dereference.
* Test: retail_vehicle_test og613 checks the row order. It checks that only words naming the despawned car are
  stored, and that category 3's +0x8c is cleared.

# OG-617

CityRender runs Vehicle::cleanTargets when a SpawnPoint car despawns (the OG-613 follow-up).

Original (libsanangeles.so, `llvm-objdump --mcpu=arm1136jf-s`):
* GameObjectManager::despawn 0x316579 runs vt+0x1c OnDespawn (0x3165f2) before SpawnPoint::releaseSpawnObject
  (0x316618), unless the object has a name (+0x1c != 0, 0x3165e6): then it runs vt+0x78 disable (0x3165ae) and returns.
  A SpawnPoint object never has a name. SpawnPoint::spawn() 0x3067d5 and spawn(int) 0x3069f9 delete it and store
  +0x1c = 0 after OnSpawn (0x30690a..0x306916, 0x306ae4..0x306af0). LevelObject::SetName 0x316941's only caller is
  GameObjectList::GetGameObjectByName 0x314db9, on a new CreateGameObjectFromMetatype object, never a pooled one. So a
  SpawnPoint car always takes OnDespawn.
* Vehicle::OnDespawn 0x310e75, after the repair (0x310ea4), Stop and clean:
  1. vt+0xa0 cleanTargets (0x310ec2), then +0x8c = 0 (0x310ec4..0x310ec6).
  2. The Player rows, on GetPlayer() (0x310ec8): +0xc8 (the player Character's +196) == this: 0 (0x310f54).
     +0x108 (its +260) == this: Character::SetTarget(NULL), then PlayerTest::_SetTarget(NULL, true) (0x310f68..0x310f7a).
     getVehicle == this: setVehicle(NULL) (0x310f80..0x310f88). +0x170 (+368) == this: 0 (0x310f58).
     +0x138 (+312) == this: 0 (0x310f64).
* Vehicle::disable 0x310fa9 also runs vt+0xa0 cleanTargets (0x311036), after its isEnabled test.

Port:
* `CityPlayback::cleanVehicleTargets(opening, terrain, car, objects)` is cleanTargets over CityRender's list 0.
  * Category 5, in list 0's Add order: the SpawnPoint pedestrians with NPC words (`objects`), the payphone attacker
    while it is in list 0, and the fight opponents not disabled (`fightNpcObjects`). Each runs the shared
    `retailVehicleCleanCharacterTargets` over a `CityCleanTargetsNpc`:
    * +0x104 is `CityMeleeState::vehicleTarget`.
    * SetTarget(NULL) is `cityNpcSetTarget(..., nullptr, nullopt)` with `vehicleTargetMaxHealth = 0`. That is the same
      as `MeleeNpc::npcSetTargetTo(nullptr, 0, nullopt)`. It plays no alert line, and it clears +356 0x2800.
    * +0xc4 is the Character's CityCharacterBody +196 (`CityLastHitVehicle`). A word naming a car that already left
      the world is never equal to a live car.
    * getVehicle is a crew pedestrian's Character +188 (OG-537). A fight NPC rides none. OG-621: setVehicle(NULL)
      (Character::setVehicle 0x2f14ad, NPC's vt+0xb8 too) stores +188 = NULL only (`cityCrewSetVehicleNull`).
  * Category 3: `retailVehicleCleanVehicleTarget` over every Vehicle of the terrain's vehicle world. Each row reads and
    stores only its own object's words, so running the two categories one after the other gives the same result as
    the original's mixed walk.
  * A disabled fight NPC or a payphone attacker outside list 0 keeps its words, as in the original.
* `CityPlayback::cleanPlayerVehicleRows(car)`: +0xc8 is the player body's +196, cleared. If +0x108 names the car, it
  throws: CityRender has no receiver for Character::SetTarget(NULL) / PlayerTest::_SetTarget(NULL, true), and no
  CityRender path stores a car in the player's +260.
  * The original reaches this row: a tap on a car locks it. CameraManager::tappedTarget's second getClickedTarget
    pass (0x33307a) takes s_type 3 objects, and processTouchRelease calls `_SetTarget(hit, true)`. CityRender's
    tappedTarget offers only the lock Characters, and its +0x108 is `locoLockTarget` / `payphoneTargetLocked`
    (Character names), so the row cannot fire there. Porting car taps must handle this row, not throw.
* vulkan.cpp `despawnCitySpawnSlot` calls `cleanCitySpawnCarTargets` for a car before `spawnScheduler->release` and
  `spawnPoses[slot].reset()`. That covers checkForDespawn, forceDespawn, GSFailure and the smoke harnesses.
  * The player's car (citySpawnSlotIsPlaybackCar): its Vehicle is the CityPlayback car's. The call runs after the
    DriveWell release (the repair) and before `playback.vehicle.reset()`.
    * getVehicle still naming it throws, after OG-477's occupied stop. PlayerTest::setVehicle(NULL) is not modelled
      on this path.
    * +368 / +312 naming the bound car's actor are cleared. They name opening actors, and only the bound CityPlayback
      car's actor is a SpawnPoint car, so for any other car they cannot name it.
  * Another car: `pose->body.physics`. AIManager::removeAI stays in ~CityVehiclePhysics, at the slot's release. It
    touches no target word, so it commutes with these rows.
* Unreachable on a SpawnPoint despawn now, each kept as the marker of the original's NULL dereference:
  * MeleeNpc::objectPosition's OG-487 throw.
  * The vehicleDriver / shooted meleeUnported.
  * The ~CityVehiclePhysics `goneVehicle` store for +196 (OG-489): cleanTargets clears the word first.
  carObject's holder-only branch and the holder fallbacks stay, because a car can still leave the world without a
  despawn (see below).
* The smoke holds that existed only for the OG-487 throw are gone:
  * The OG-602 ped-smoke `holdAhead` (the fight NPC held 1500 cm ahead during the run-up).
  * The expl `holdVictim` (a pedestrian re-placed each frame): expl stays rc 0 without it.
* `OPENGANGSTAR_OG617_LEGACY_TARGETS=1` (review diagnostic only) skips the new rows and keeps both holds. It restores
  the pre-OG-617 outputs byte for byte.
* Open:
  * Vehicle::disable's cleanTargets on CityRender's named cars is not wired. These are the released mission car
    (despawnCityReleasedCar) and the Cooper (despawnCityCooper). A fight NPC holding one of them as its +260 when it
    goes still reaches the OG-487 throw.
  * OG-621 closed the OG-537 item "a crew seated in a despawning car throws": its cleanTargets row now stores +188 =
    NULL only.
* Tests (city_collision_vehicles):
  * In verifyFightNpcCarHits, a fight NPC a car ran over: +260 SetTarget(NULL) (+356 0x2800 cleared, no alert line, no
    lrand48 draw), +196 NULL. The payphone attacker's words outside list 0 are kept, and +0x8c is cleared. The +0x108
    row throws.
  * In verifyPedestrianCrew, another car leaves the seated crew's +188. OG-621: with `carDespawns`, its own car's
    cleanTargets clears +188 during the exit clip, and exitVehicle runs its +188 NULL path.

## OG-626: CControlManager::update's part before the world step

PlayerTest::Update 0x304ec9 ends with CControlManager::update: updateAnim 0x30539a, then `b 0x304fbe` at 0x30541e, then
`bl 0x32d72c` at 0x304fc2. GS3DStuff::update 0x2e078d calls PlayerTest::Update at 0x2e08a4, before the physics loop and
b2World::Step 0x2e095a. So in the original the frame's presses and the stick events act before the world step. The
disassembly and reachability checks are in port/build/reviews/OG-626/arm (llvm-objdump --mcpu=arm1136jf-s on
libsanangeles.so, cfg.py from OG-623):
- PlayerTest::Update: 0x30539a reaches 0x304fc2, and 0x304fc2 cannot reach 0x30539a. checkForWeaponReload 0x30510a and the
  lock block (0x3051f0) reach 0x304fc2, and 0x304fc2 cannot reach them.
- GS3DStuff::update: the list-0 loop's NPC::Update (vt+0x6c at 0x2e0b44) reaches PlayerTest::Update 0x2e08a4, and
  0x2e08a4 cannot reach 0x2e0b44. 0x2e08a4 reaches b2World::Step 0x2e095a, and 0x2e095a cannot reach 0x2e08a4.
  checkPickableProximity 0x2e0a3c follows 0x2e095a, and 0x2e095a cannot be reached from it.

CityRender before OG-626 ran stepFrameFight after stepFrameVehicles returned, that is after drive()'s world step and
stepCharacterWorld. stepFrameFight held CControlManager::update's part: the punch, lock and weapon presses, the stick
events (cityStickEvents), the on-foot or sniper handler's update, PlayerTest::Update's lock block and reload around them,
and the reaction's bullet traces. It also held two things that belong after the world step: playing the melee sounds and
checkPickableProximity.

Now:
- stepFrameControl holds that CControlManager::update part. stepFrameVehicles calls it right after updatePlayerAnimation
  and before drive() and the world steps.
- stepFrameAfterWorld holds the melee sounds' play and checkPickableProximity. It stays after the world step.
- Each pass hands stepFrameVehicles its own control call: the early cinematic or held pass (no events, with
  controlUpdateSkipped in a cinematic), the pass before a cinematic's start, and the walking pass. The walking pass reads
  the stick's reach (`!occupied`, not blocked, not in a cinematic) when the control call runs.
- The lock block still runs before the presses, and both still follow the stick walk. OG-626 review: the original runs
  the lock block before updateAnim (on the on-foot path 0x305104: checkForWeaponReload 0x30510a, the lock block
  0x3051f0..0x305224 with _SetTarget 0x30523a, the move-to block 0x3052c8, the +372 dispatch, then updateAnim 0x30539a).
  So stepFrameVehicles runs updatePlayerLock right before updatePlayerAnimation, and stepFrameControl skips it unless the
  legacy control order. No reader of the lock in updatePlayerAnimation was found, and no smoke or matrix log moved
  with the change; it keeps the original's order (the lock block's PlayerTest::onObjectKilled draws lrand48 and queues
  a sound, so its place matters to any draw updateAnim makes). It still follows the door feed (CityRender's
  door feed holds CheckDestination 0x304f5a and the move-to block together), as it did before OG-626.
- The fight NPCs' NPC::Update did not move. It stays in the frame's list-0 walk (captureCitySpawnFrame), which runs before
  stepFrameVehicles, as GS3DStuff::update's list-0 loop precedes PlayerTest::Update.

Guard: CityPlayback::controlUpdateBeforeWorldStep (set by CityRender each frame) makes the control part call
requireControlUpdateBeforeWorldStep. That check requires that this frame's updatePlayerAnimation ran, and that the
terrain's vehicle world has taken no frame since. Each updatePlayerAnimation allows one check.

Toggle: OPENGANGSTAR_OG626_LEGACY_CONTROL_ORDER=1 runs the part after the world step again. cityOg626LegacyControlOrder()
is that variable or cityOg623LegacyDoorOrder(). The OG623 toggle in turn covers OG602_LEGACY_DOOR_FEED, OG527_LEGACY_EXIT,
OG508_LEGACY_480 and OG614_LEGACY_ROOT_MOTION. OG614's updateAnim runs after the world step, so no control part can follow
it before the step.

What moved: only fights. The control part's attacks and turns now read the player's and the target's poses from before
the world step. That is PlayerTest's LevelObject position as UpdateSceneNode 0x2e0ad2 left it after the previous frame's
physics loop, which is the original's state at 0x304fc2. A scratch trace of cp26_3 (logs/trace: the lrand48 state and
the player pose at the start of stepFrameVehicles, around the control part and after the world steps, in both orders)
shows this:
- The lrand48 states match pass by pass, so no draw moved.
- At pass 592, the attack release runs at pose (-58994.50, -42402.11), against (-58992.79, -42402.07) after the step in
  the legacy order.
- At pass 594, the buffered attack (anim 95 to 94, one draw) runs with the player 1.5 cm further back.
- The first pose difference is 0.01 cm in pass 595's world step.
From there the fight's hits, vitals and frame counts move. See HUD.md "OG-626" for the matrix lines.

Tests (tests/retail_player.cpp) `testCityControlUpdateBeforeWorldStep` checks:
- No check runs without the flag.
- The check is refused with no updatePlayerAnimation in the frame, a second time after one updatePlayerAnimation, after a
  stepCharacterWorld frame, and without updateAnim before the world step.
- The check passes after updatePlayerAnimation and before the step.

# OG-630: the sniping frames' weapon reload precedes the lock block

ARM (`build/reviews/OG-628/arm/PT_Update.txt`): PlayerTest::Update's on-foot path (0x304f94 `b 0x305104`) calls
Character::checkForWeaponReload at 0x30510a. Then come the turn and move code, the lock block 0x3051f0..0x305224
(_SetTarget 0x30523a), the move-to block, the +372 dispatch and updateAnim 0x30539a. updateAnim's block reaches
CControlManager::update 0x304fc2 through `b 0x304fbe` at 0x30541e. The hidden-mesh branch (0x304f98, FPSCamera::enter's
hideMesh) runs none of the three.

Port: CityRender's sniping frames (the SniperControlHandler active, OG-504) ran the reload in stepFrameControl, after
the lock block and updatePlayerAnimation. Since OG-626 the lock block runs in stepFrameVehicles right before
updatePlayerAnimation, so the reload now runs there too, right before the lock block
(CityPlayback::sniperReloadBeforeLock). stepFrameControl's sniper branch then skips it.
- Guard: with sniperReloadBeforeLock set, updatePlayerLock throws std::logic_error unless one checkPlayerWeaponReload
  ran since the last lock block, and a second reload before the block throws too. stepFrameControl throws if the flag is
  still set after its branches, which means the reload ran but no sniper branch took it.
- The on-foot attack paths are not changed: they keep their reload after the presses (punchLocoOpponent /
  punchPayphoneOpponent, OG-496). That reload also follows the lock block, as before.
- Toggle: OPENGANGSTAR_OG630_LEGACY_SNIPER_RELOAD=1 keeps the reload in stepFrameControl, after the lock block and
  updatePlayerAnimation. cityOg630LegacySniperReload() is that variable or cityOg626LegacyControlOrder(). In the legacy
  control order the lock block sits inside stepFrameControl, with the reload after it, as before OG-630.

What moved: nothing. Both bodies return at once while the player's mesh is hidden (playerMeshHidden). The reload acts
only on a sniping frame before FPSCamera::enter's hideMesh, with an empty clip in the current gun and ammunition held.
No smoke or matrix log moved (build/reviews/OG-628/notes.md).

Test: tests/retail_player.cpp testCitySniperReloadBeforeLock. It checks that nothing is checked without the flag. With
the flag, it checks that a lock block with no reload is refused, that one reload then the lock block passes, that a
second lock block is refused, and that a second reload is refused. Mutation: dropping updatePlayerLock's refusal fails
it.

## OG-631: the on-foot weapon reload precedes the lock block on every on-foot pass

ARM (`build/reviews/OG-631/arm`, llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so):
- PlayerTest::Update reaches its 0x304f92 test on every pass. The turnToward branch (0x305460..0x30548e) rejoins
  0x304f28, the animation-id branch (0x305420) rejoins 0x304f72, and the death branches (0x30501e, 0x30505e: +0xe0 <= 0)
  go on to 0x304f84.
- 0x304f92 tests Character +0xec & 0x800 (hideMesh while sniping, or driving). Clear: `b 0x305104`, whose first call is
  `bl Character::checkForWeaponReload` at 0x30510a, with no condition. The lock block 0x3051f0..0x305224 (_SetTarget
  0x30523a) follows, then updateAnim 0x30539a and CControlManager::update 0x304fc2.
- Character::checkForWeaponReload 0x2f207c: getCurrentWeapon (vt+0xd8 at 0x2f2088); none or getWeaponType 0 returns;
  getClip > 0 returns. Not s_type 8: Weapon::reload(true) and setReloadWeaponAnimation. s_type 8 (PlayerTest):
  WeaponManager::getAmmo(getAmmoType, -1) <= 0 returns, else Weapon::reload(false) and setReloadWeaponAnimation. Neither
  it nor setReloadWeaponAnimation 0x2f1f9c tests the health.

Port before: the sniping passes reloaded right before the lock block (OG-630). Every other on-foot pass reloaded at the
end of punchLocoOpponent / punchPayphoneOpponent, in stepFrameControl: after the lock block, updatePlayerAnimation, the
presses and the attack, and not at all when those returned early (health 0).

Port now:
- stepFrameVehicles runs checkPlayerWeaponReload right before updatePlayerLock on every unblocked pass whose control
  part runs before the world step (CityPlayback::weaponReloadBeforeLock, the generalised sniperReloadBeforeLock).
- The attack paths run their reload only without that flag; stepFrameControl clears the flag after either branch.
- CityPlayback::playerTestOnFootPath is the 0x304f92 test (payphone route, player, not seated in an occupied car, mesh
  shown). The reload body and the lock block both use it. A dead player on foot reloads, as in the original.
- Guards: updatePlayerLock refuses a lock block with no reload since the last one; a second reload before the block is
  refused; stepFrameControl refuses a flag neither branch took.
- One body: cityPlayerCheckWeaponReload stays the single body of Character::checkForWeaponReload.
- Toggle: OPENGANGSTAR_OG631_LEGACY_ONFOOT_RELOAD=1 keeps the attack paths' reload on passes not sniping.
  cityOg631LegacyOnFootReload() is that variable or cityOg630LegacySniperReload(), so every older legacy toggle implies it.

What moved: a reload due to the pass's last shot now runs at the next pass, before its lock block. In the ped smoke the
gun loops end one pass later: "fired the Beretta for 243 -> 244 frames", the clip seen at 0 ("lowest 1 -> lowest 0"),
and the DoubleBeretta 267 -> 268 frames. The pass count difference carries into the later cop phases (OG-631 notes.md).

Known order difference, not changed: CityRender's door feed (the move-to block and the +372 dispatch) runs before the
reload and the lock block. In the original both precede the move-to block 0x3052c8 and the +372 dispatch.

Test: tests/retail_player.cpp testCityOnFootReloadBeforeLock (the 0x304f92 gate, the attack paths' reload with and
without the flag, the marker on foot). Mutation: punchLocoOpponent reloading with the flag set fails it.

## OG-634: matrix cases that fire the player's guns (18+gun, 18+snipe)

Before: only the ped smoke fired a player gun or reloaded. Every matrix case logged 0 Player shots and 0 reloads, so the
stepFrameControl / stepFrameVehicles reload order (OG-626, OG-630, OG-631) had no matrix coverage.

Harness (vulkan.cpp, main.cpp):
- cityPlayerBerettaReloadPhase is OG-496's phase, factored out of cityPlayerGunSmoke with no change: the LocoGuard 4 m
  ahead, F held until Character::checkForWeaponReload reloads the Beretta, then 60 passes. cityPlayerGunSmoke calls it
  first. The ped smoke's output is unchanged.
- `--player-gun-smoke-test` needs a script 18 checkpoint. It runs at script 18's weapon shop approach, where the ped
  smoke runs its gun phases. Without the ped smoke's OG-493 kill the player holds only Fists there. So a labelled harness
  shortcut drops the BerettaWeapon Item (metatype 9, 12 rounds, as OG-498's second Beretta) at the player's feet. The
  game's own checkPickableProximity / Item::addWeapon(1) / CHudManager::switchWeapon(1) then make the Beretta current.
  The phase runs, the fight NPC is cleared, and script 18 goes on.
- `--player-sniper-smoke-test` needs the same checkpoint and runs at the same place. cityPlayerSniperSmoke (OG-504) runs
  with untilReload. After its first shot, the sniper IHud's attack button is touched again (3 frames down, 57 up) until
  the clip is refilled from the ammunition in the sight. Then come the exit and the weapon switch back, as in the ped
  smoke. The ped smoke calls it without untilReload, so its output is unchanged.
- PlayerTest::snipe reloads the empty clip in the call that fires its last round (0x3058b2 / 0x3059e2:
  Weapon::reload(false) 0x330bf9). So no pass ends on an empty clip: the lowest clip seen is 1. While the player is in
  the sight, checkPlayerWeaponReload's body returns at once: hideMesh is set, so playerTestOnFootPath is false.
- runs.ps1: the `+gun` / `+snipe` suffixes add the flags. Their logs are cp18_gun / cp18_snipe. Existing cases are
  unchanged.

What the cases log (both deterministic: two runs are byte-identical):
- 18+gun: "OG-634: the harness Beretta Item (dropped at the player's feet): 1 picked up on foot ... current weapon
  type 0 -> 1". The line names the drop as the harness's, not the game's. Then OG-496 reports 244 frames, 12 shots,
  clip 12 -> lowest 0 -> 12 after 1 reload, and 3 shot hits. The summary line is "12 Player shots, 3 shot hits, 1
  reloads".
- 18+snipe: OG-504's entry, aim, zoom and first shot. Then "OG-634: 8 more sniper IHud attack touches in 480 frames: 4
  PlayerTest::snipe; clip 4 -> lowest 1 -> 5 (refilled at frame 421), ammunition 10 -> 5; 0
  Character::checkForWeaponReload reloads; in the sight throughout yes".

What the cases catch:
- 18+gun moves under OPENGANGSTAR_OG631_LEGACY_ONFOOT_RELOAD=1, and under OG630_LEGACY_SNIPER_RELOAD=1 or
  OG626_LEGACY_CONTROL_ORDER=1, which imply it. The phase line becomes 243 frames, lowest 1 (the reload at the end of
  the 12th shot's pass instead of at the next pass's 0x30510a slot). The summary counts after it move with it: OG-480,
  OG-442, OG-502 and OG-477.
- 18+snipe is identical under all three toggles. In the sight the reload is PlayerTest::snipe's own, and the reload
  slot before the lock block is a no-op behind hideMesh. So the order OG-630 moved changes nothing that this run can
  observe. The case does run the sniping passes through that slot and its marker guards
  (weaponReloadBeforeLock / weaponReloadMarked and the stepFrameControl logic_error).

## OG-633: the weapon reload and the lock block precede the door feed's move-to block

ARM (`build/reviews/OG-633/arm`, llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so, PlayerTest::Update 0x304ec9):
- CheckDestination 0x304f5a (or, in a cinematic with +0xf0 0x1000 clear, 0x305050's copy into adjustedDestination)
  runs before the 0x304f92 test, so on both paths.
- Hidden mesh (+0xec & 0x800: sniping, driving): 0x304f98..0x304fbe (the vt+0x48 / vt+0x50 calls on +0x14 and +0xb4),
  then CControlManager::update 0x304fc2. No reload, lock block, move-to block, +372 dispatch or updateAnim.
- On foot (`b 0x305104`), in this order:
  - Character::checkForWeaponReload 0x30510a;
  - the +0xf0 0x8000 turn toward adjustedDestination (0x305116..0x305198, startTurn 0x30566c);
  - +336 = (getRealTime() - +332) / 1000 (0x30519c..0x3051c2);
  - the stick moves (+0x17a..+0x17d, PlayerTest::move), all rejoining 0x3051f0;
  - the lock block 0x3051f0..0x30523a (onObjectKilled 0x305700, _SetTarget 0x30523a, orientTowards 0x3056d0; its exits
    rejoin 0x30523e / 0x3052c8);
  - the move-to block 0x3052c8 (+368: EvNPCVehicle 0x30531e, moveTo 0x3056ea, onTargetReached 0x3056f6,
    onTargetCancelled 0x305350; every exit rejoins 0x305354);
  - the +372 dispatch 0x305354 (updateCarInteraction 0x3054b2, else finishedStopDriving 0x30549e with +376 clear;
    both `b 0x30536c`);
  - updateAnim 0x30539a, +332 = getRealTime (0x30541c), then `b 0x304fbe` to CControlManager::update 0x304fc2.

Port before: stepFrameVehicles ran the whole door feed (feedCityPlayerDoorAnimation: CheckDestination, +336, the move-to
block, the +372 dispatch) before checkPlayerWeaponReload and updatePlayerLock.

Port now:
- The feed is split. checkCityPlayerDestination (the feed's start and CheckDestination, beginCityPlayerDoorFeed) runs
  where the whole feed ran. Then come the reload and the lock block. Then feedCityPlayerDoorAnimation(destinationChecked)
  runs +336, the move-to block and the dispatch, before updatePlayerAnimation and the control part.
- +336 now sits with the move-to part, after the reload, as at 0x3051c2. Its other readers are the move-to block and the
  dispatch (PlayerTest::orientTowards). CheckDestination, the reload and the port's lock block do not read it.
  OG-633 review: in the port it also follows the lock block, while 0x3051c2 precedes it. The original's lock block does
  read it (orientTowards 0x3056d0 at the locked target), but the port's updatePlayerLock does not port that call
  (city_view.cpp, "PlayerTest::Update's orientTowards is not ported"). Porting it needs the store moved ahead of the
  lock block (into checkCityPlayerDestination's side of the split).
- The hidden-mesh path: the port still runs its feed there (an existing approximation, VEHICLE.md "OG-633"). Its
  reload and lock block return at once (playerTestOnFootPath), so the split changes nothing there.
- One body: beginCityPlayerDoorFeed is the only body of the feed's start; the whole feed (the legacy order and the feed
  after the world step) and the split run the same statements.
- Guards (each a std::logic_error):
  - a second CheckDestination part before the move-to part;
  - a move-to part with no CheckDestination part, or with a different cinematic state;
  - the whole feed between the two parts.
  - CityPlayback::doorFeedAfterLock (an unblocked pass with the split feed): updatePlayerLock marks the block; a second
    block before the move-to part is refused; requirePlayerLockBeforeDoorFeed refuses a move-to part with no block
    since the last one.
  - The OG-623 door step (stepPlayerDoorBeforeFeed before the feed), OG-626 (requireControlUpdateBeforeWorldStep) and
    OG-630 / OG-631 (weaponReloadBeforeLock / weaponReloadMarked) guards are unchanged and still hold: the split keeps
    the door step first and the reload before the lock block, and both before updatePlayerAnimation and the control
    part.
- Toggle: OPENGANGSTAR_OG633_LEGACY_DOOR_BEFORE_LOCK=1 keeps the whole feed before the reload and the lock block.
  cityOg633LegacyDoorBeforeLock() is that variable, cityOg631LegacyOnFootReload() or cityOg623LegacyDoorOrder(). So
  every older legacy toggle implies it.

What moved: nothing. The 34 smoke logs and the 20 matrix cases are byte-identical to the references (frame timing
lines ignored), and so are they all under the toggle. The order matters only in a pass whose move-to block or dispatch
changes what the reload or the lock block read:
- the seat (the seating pass now reloads and runs the lock block on foot first);
- the target (onTargetReached / onTargetCancelled's _SetTarget).
No smoke or matrix case has an empty clip or a lock target in such a pass (OG-631 review: no smoke reaches a reload
and a door clip in the same pass).

Test: tests/retail_player.cpp testCityLockBeforeDoorFeed covers the lock block / move-to marker, alone and with the
reload marker, and the legacy order without checks. Mutation: updatePlayerLock not marking the block fails it.

# OG-636: the reload and the lock block on PlayerTest::Update's hidden-mesh path

VEHICLE.md "OG-636" has the ARM and the car's side. The player's side:
- CityPlayback::playerTestOnFootPath (OG-631; it gates Character::checkForWeaponReload 0x30510a and the lock block
  0x3051f0) now asks CityPlayback::playerTestMeshHidden, the one body for the 0x304f92 test. That test is the sniping
  half (playerMeshHidden: FPSCamera::enter's hideMesh) or the driving half. The driving half is +0xf0 0x400 of the
  native PlayerTest (playerTestSeatFlag), which flips in the same call as startDriving's hideMesh and stopDriving's
  showMesh.
- Before, the driving half was the car's occupancy. That kept the reload and the lock block off during the entry's
  door clips (occupied from case 1) and the exit clip (occupied until its end). The original runs both there: the bit
  is set only at case 5 and is cleared at the exit press.
- The door feed's move-to block and +372 dispatch (OG-633's second part) take the same test (VEHICLE.md "OG-636").
- Toggle OPENGANGSTAR_OG636_LEGACY_HIDDEN_MESH_FEED=1 (implied by OPENGANGSTAR_OG633_LEGACY_DOOR_BEFORE_LOCK=1)
  restores the occupancy.
- What moved: nothing. No smoke or matrix case has an empty clip or a held lock target during a door clip. initDriving
  clears the target before the entry, and case 6 clears it before the exit clip.

# OG-639: hideMesh's bit on both copies of the player's Character word

VEHICLE.md "OG-639" has the ARM and the car's side. The player's side:
- Character::setAnimation 0x2f1d91 returns 0 while +0xec has 0x800 (0x2f1db4..0x2f1dbc, before every other path), and
  setNextAnimation 0x2f1f35 stores nothing (0x2f1f3a). The shared guard (guardRetailAnimationSelection: meleeSetAnimation,
  RetailCharacter::setAnimation, the actor binding) already tested its word; the bit simply was not stored for driving.
- CityPlayback::playerTestHideMesh is PlayerTest::hideMesh / showMesh's store. FPSCamera::enter / exit (fpsEnter /
  fpsExit, the sniping half) and startDriving / stopDriving (CityPlayerCarHost, the driving half) both use it, and it
  writes both copies: playerCombat.movementFlags (the Character clock) and, with the player car clips, the native
  PlayerTest's RetailPlayer::flags240. Before, the sniping store reached only the clock's copy and the driving one
  neither.
- So, seated after case 5 as already while sniping: the player's reactions, the death clips, the get-up, playerGoToIdle
  and the setNextAnimation stores are refused on the clock; CityPlayerCarHost's setAnimation / setAnim / Stop refuse
  on the native PlayerTest (and leave the clock alone); and updateAnim (updatePlayerAnimation, updateLocoFight,
  updatePlayerFight: playerMeshHidden) does not run, since its only call 0x30539a is on PlayerTest::Update's on-foot path.
- The weapon reload and the lock block keep asking playerTestMeshHidden (OG-636), which now reads the stored bit.
- Toggle OPENGANGSTAR_OG639_LEGACY_NO_MESH_BIT=1 (implied by OPENGANGSTAR_OG636_LEGACY_HIDDEN_MESH_FEED=1 and its
  implications, and by OPENGANGSTAR_OG532_NO_ARREST=1) keeps the driving half unstored and the native copy unwritten.
- What moved: nothing (VEHICLE.md "OG-639").

# OG-637: the lock block's orientTowards, at this pass's +336

ARM (`build/reviews/OG-637/arm`, llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so, PlayerTest::Update 0x304ec9 and
PlayerTest::orientTowards 0x302241):
- The lock block 0x3051f0: +0x162 (targetLocked) and +0x108 (the target) both set, else `beq 0x3052c8`.
  - vt+0x54 (isDead) true: onObjectKilled 0x305700, then `b 0x305224`: _SetTarget(0, !isInCinematic) 0x30523a.
  - Else the target's scene node (+0x10) non-NULL and visible (vt+0x48 at 0x30521a): `b 0x30568a`. NULL or hidden:
    0x305224, the same _SetTarget.
- 0x30568a..0x3056d8, the turn: `tst +0xf0, #0xfe` (0x305690). Set: `b 0x30523e`, no call. Clear: GetPosition of the
  player's Character (vt+0x30, 0x30569e) and of the target (vt+0x30, 0x3056a8), then three fsubs (0x3056ae / 0x3056b8 /
  0x3056c2): x, y, z of player - target. Then PlayerTest::orientTowards 0x3056d0, strb of its result to +0x163
  (0x3056d6), and `b 0x30523e`.
- 0x30523e, the near-vertical test (cosf(0.2617994f), 0x3052b6), runs on the target still held. So the turn comes first.
- orientTowards 0x302241: dot = GetRight . normalize(direction); angle = dot * (700.0f * +336) * -DEGTORAD
  (0x3022a6..0x3022d2); the node rotation times quaternion(0, 0, angle) (vt+0xa8 / vt+0xac); facing (+0x3c..+0x44) =
  GetFront (0x302300..0x302310); return |dot| < 0.01f. No +0xf0 bit is touched (no 0x8000 turn flag, no mode byte).
- +0x163 is only ever stored: the PlayerTest ctor, _SetTarget, toggleLock (0) and this strb. No code in the .so reads it
  (arm/literal_0x163_users.txt: every user of the 0x163 literal).
- +336 is stored at 0x3051c2, before the stick moves and the lock block, so the turn reads this pass's value.

Port before: CityPlayback::updatePlayerLock let a dead, hidden or near-vertical target go, with no turn
(city_view.cpp "PlayerTest::Update's orientTowards is not ported"). The split door feed stored +336 in its move-to part,
after the lock block (COMBAT.md "OG-633" review note).

Port now:
- updatePlayerLock / updateLocoLock take an optional CityPlayerLockTurn: +0xf0 and +336. For a held target that is
  neither dead nor hidden, cityPlayerLockTurn runs before the near-vertical test. It applies to the fight Character
  lock, the payphone attacker's body and WaitForLock's placement.
  - The `& 0xfe` test, on the word cityPlayerClearTargetScene already reads for _SetTarget's 0x301322 test
    (cityPlayerTestFlags240: the native PlayerTest's flags240 with the player car clips, ORed with
    playerCombat.movementFlags).
  - CityPlayback::orientPlayerTowards(player position - target position, +336): the one turn body. It is
    retailPlayerOrientTurn (OG-625), then the yaw and the facing store.
  - The result is counted (playerLockTurns / playerLockTurnsAligned). +0x163 has no reader, so no copy is kept.
- CityRender passes the turn only from its per-pass lock call, and only when OPENGANGSTAR_OG637_LEGACY_NO_LOCK_ORIENT is
  off. +336 is stored ahead of that call (VEHICLE.md "OG-637"). A lock block with no +336 store before it in the pass
  throws.
- The OG-447 stand-in (the attack press faces its target, cityPlayerAttack) is kept. Its comment no longer says the
  lock block's turn is unported.
- Gap closed by OG-622: CityRender's stick walk stored no +0xf0 mode byte. PlayerTest::move now runs on the clock and stores
  0x202 / 0x204 (0x3028c2, 0x302c4a, 0x302ce8, 0x302d50), which stops the turn until PlayerTest::stopMoving stores mode 1
  (0x3019e8..0x3019ee, which does not). Under OPENGANGSTAR_OG622_LEGACY_WALK=1 the gap is back: a locked player walking by
  the stick turns (2 of the retry smoke's 18 traced turns, the first of 10.8 degrees).
- Toggle OPENGANGSTAR_OG637_LEGACY_NO_LOCK_ORIENT=1 keeps the block without the turn, and +336 in the move-to part.
  cityOg637LegacyNoLockOrient() is that variable or cityOg639LegacyNoMeshBit(), so every older legacy toggle implies it.
  That includes the legacy control order, whose stepFrameControl lock calls pass no turn, and OG508_LEGACY_480 (through
  OG527 / OG602 / OG623).

What moved (logs in build/reviews/OG-637/logs). Under the toggle, all 34 smoke logs and all 20 matrix cases equal the
references. The L matrix equals b229L (OG508_LEGACY_480 implies the toggle).
- A scratch build traced every turn (instr/, not kept in the source). Turns happen only where a lock is held on foot,
  never with +0xf0 & 0xfe set, and while walking (walking 1) only in retry (2 turns, above). Every turn in the moved
  cases ran with walking 0.
  - Matrix:
    - cp25_2 1760 turns, 687 with a yaw change, the largest 11.2 degrees.
    - cp26_3 1871 / 790.
    - cp27_4 1539 / 557.
    - cp28_5 862 / 255.
    - cp18_gun 45, all aligned with no yaw change: the press's stand-in already faces the target.
    - Every other case: 0.
  - Smokes: death26 241 turns (111 with a change, up to 0.48 degrees), retry 18 (17), ped 69 (0). Every other smoke: 0.
- Grouped by target position, the turns fall in script 25's lock (-30 k, -28 k: cp25_2, retry), script 26's chase fight
  (-58 k, -42 k: 241 in cp25_2, cp26_3 and death26 alike), script 27's C2M501 fight (-38 k, -28 k) and script 28's guard
  fight (-28 k, -32 k / -30 k).
- So the moved lines are those cases' lines from script 26 on:
  - script 26's "Cooper pursuit" (+344, distance);
  - the script 27 and 28 "Verified ..." lines (fight frames, vitals lost, entry / title / closing frames);
  - and the run totals that count those frames: OG-480 object passes and list-0 walks, OG-484 released-car checks,
    OG-485 / OG-442 bodies, OG-482 FadeOut frames, OG-502 HUD passes, OG-477 fight frames.
  The player now turns toward the held fight NPC between presses. That changes the punches' and NPCs' geometry, the
  camera behind the player, and through the camera node the SpawnPoint centres (UpdateSpawnCenters 0x307101) and so
  the traffic and pedestrians.
- Script 25's turns (cp25_2, retry) moved no line: no logged value depends on the facing there.
- death26: one line moved. The chase phase's harness setup now despawns 1 SpawnPoint object instead of 0. The 241 turns
  in script 26's chase moved the camera, and with it the spawn centres. Every later line, the death, the failure and
  the rewind, is unchanged. This is deterministic: 0 under the toggle, 1 in each of three runs without it.
- New references: logs/matrix/og637m (cp25_2 / cp26_3 / cp27_4 / cp28_5 moved) and logs/smokes/new/death26.out.log.
  Pins unchanged: opening, retail, Player, U, legacy, retry 207 cm, cp31.

Tests: tests/retail_player.cpp testCityLockTurn covers:
- no turn without CityPlayerLockTurn;
- the turn equals orientPlayerTowards(GetPosition - target, +336) bit for bit, including the facing, and differs from
  the reversed direction;
- +336 sets the rate (0 does not turn);
- +0xf0 0x2 / 0x4 / 0x202 / 0x204 / 0x80 stop it, and 0x1 / 0x800 / 0x1000 do not;
- a hidden target gets no turn and is let go;
- a near-vertical one is turned to, then let go;
- repeated turns converge on facing the target;
- the payphone placement, shown and hidden;
- no turn on the hidden-mesh path.
Mutation: cityPlayerLockTurn with target - GetPosition fails it.

## OG-622: PlayerTest::move and the idle on the player's Character clock

CityRender's stick walk was a stand-in: a constant 3 m/s, no start or stop clip, no movement mode in +0xf0, and the idle
165 shown as -1 off the clock. The stick now runs PlayerTest::move 0x3026b9, and the idle is an ordinary clip on the clock.

- One body: retailPlayerMove (retail_player.cpp) over RetailPlayerMoveHost, statement by statement from 0x3026b9..0x302f6a.
  - It returns over a clip Character::canAnimationBeInterrupted refuses, and with +372 14 / 15.
  - The animation rate is magnitude * (high - low) + low: 0.3..2.5 for a walk (magnitude up to 0.5), 0.75..1.25 for a
    run, each times +0x9c. Water limits the magnitude to the walk's.
  - The start clips are 179 / 180 (from standing), 0 (walk to run) and 200 (run to walk), then the loops 188 / 202. With a
    locked target the clips take the +150 flag, and 173 / 156 / 148 / 150 / 154 go backwards.
  - The mode byte: 0x204 for a run and 0x202 for a walk, with playCurAnimFromStart. 0x200 stays until the start clip ends.
  - The turn, the facing (Character +0x38), +308 and the camera offset (Character +0x50) are the original's for each branch.
- retailPlayerStopMoving is PlayerTest::stopMoving 0x3019c9 for both of the port's players: 198 after a run, 212 after a
  walk, neither while standing, then mode 1. The attack press uses speed 2, EvStickReleased speed 1.
- Character::Stop 0x2f1d3d (PlayerTest::Stop, StopObject) stores mode 1 and selects 212 without root motion.
- PlayerTest::switchAnim's case for 190 / 193 / 198 / 204 / 207 / 212 selects the idle, then Character::ready in combat or
  with a locked target.
- cityPlayerSetAnim is PlayerTest::setAnim 0x3018d1. When Character::setAnimation accepts, it stores the root node's X / Y
  (0, 0 after updateAnimation) into the root cache +0x44 / +0x48 (0x3018fa..0x301908). Without it the body jumps back by the
  previous clip's whole travel at each handover (41 cm from 179 to 188). A plain setAnimation leaves the cache alone.
- PlayerTest::Respawn's tail setAnimation(-1), setAnimation(165) and +0xf8 = -1 (0x304bbc..0x304bd6) are
  CityPlayback::playerRespawnAnimation (OG-622 review). Without them the get-up 164 an arrest came in stayed on the clock
  and refused the 212 of GSFailure's PlayerTest::Stop (0x2e1fce).
- The mode byte blocks the lock block's turn (0x305690, `& 0xfe`) while the player walks. This closes the gap OG-637 lists
  as open. cityPlayerClearTargetScene and the camera test of CityPlayerCarHost::setTarget read both copies of +0xf0
  (cityPlayerTestFlags240).
- CityPlayback::playerMoveOnClock selects all of this; CityRender sets it. cityPlayerOffClockRootCache and the 3 m/s step
  remain only for a playback without it: the toggle, and unit fixtures no CityRender drives.
- OPENGANGSTAR_OG622_LEGACY_WALK=1 restores the stand-in. cityOg637LegacyNoLockOrient() implies it.

CityRender's own parts, not the original's:
- cityPlayerGuardStickRun: CityRender has no wall shapes for a Character, so a step that leaves the ground or crosses a
  wall keeps its X or Y part alone, or stops.
- A stick release is handled in the control part after updateAnim, one step later than the original's event pump.
- The camera direction handed to move has no Z. The turn uses its horizontal part only.
- The rocket launcher's clips (149, 155 and the type 7 variants) are selected but not loaded: the player never carries one.
  Selecting one throws.
- The player's +0xf0 is held in two words: RetailPlayer::flags240 (the door machine) and playerCombat.movementFlags (the
  Character clock). cityPlayerTestFlags240 reads both ORed. The first never holds a mode of 2 or 4, so the OR adds no false
  0xfe. They can still disagree: a stopMoving on the door machine's word leaves the clock's mode and picks no stop clip.
  One shared word needs the door machine to bind the clock's; that is open.

What moved, from a per-frame trace of the player against the toggle:
- cp18_gun, cp18_snipe, cp19_leave and ped: the first difference is the second frame of PlayerTest::moveTo's run 188, by
  0.006 to 0.008 cm. Its setAnim now zeroes the root cache; the stand-in measured from the idle's root. The run ends a
  frame or two apart, which moves the HUD pass, traffic step and pedestrian totals.
- cp25_2: the first difference is the second frame of the first punch in script 27's fight (0.02 cm). The punch measures its
  root from the idle's last sample, now at the clock's cursor and no longer at the pose's own clip time. The fight's later
  geometry and frame counts follow.
- cp26_3 and cp27_4 (traced in the review): the same cause. The first punch 144 starts from the root 0.167 cm that the
  clock's idle left; the stand-in's was 0.005 cm. The second frame of the punch is 0.17 cm off, and the enemies'
  distances, the hits and the frame counts of the fight follow. Before that, moveTo's run is 0.01 cm off as above.
- ped's 11 further HUD passes (traced in the review): the moveTo's run 188 back to the Hummer replaces the clip 59. With the
  root cache cleared its first frame goes 17 cm; from 59's last sample it went 28 cm. The run takes 6 frames, not 4,
  and ends 2.3 degrees further round than the yaw the turn at the car stops at; the stand-in's run ended inside that turn's
  tolerance. The turn takes the other 9 frames.
- arrest, arrest18, arrestR, arrestT, death18 and death26: the idle prints as 165 and no longer as -1, and +0xf0 after the
  respawn is 1 (Character::Stop's mode) and no longer 0.
  In the four arrest runs Respawn's idle now replaces the get-up 164 two frames in; without playerRespawnAnimation 164 ran
  its 80 frames. This moves the pedestrian counts, and in arrest18 the later arrest's frame number.
- retry: 30 frames of W now cover 180 cm, not 207. The body moves 29 times (one 16 ms frame has no 1/60 s physics step),
  each by the frame's root travel * (1000 / 60) / 16. That is 53.2 cm of 179 (rate 1.25 from its second frame) and 119.8 cm
  of 188: 173.0 * 1.0417 = 180.2 cm. The stand-in moved 7.15 cm 29 times.
- retry's stick then stays off for 174 frames, not 15. The payphone attacker hits the player during the punch clip. The
  flinch replaces the clip without its end, so +240 0x10000000 stays set, and CControlManager::update returns before its
  unknown12 store (0x32d7ca). The flinch ends in goToCombatIdle (0x2f5264, 89 looped), which keeps the bit; only
  switchCombatAnimation's default (0x2f5192) at 89's first loop end clears it. After 13 frames of punch come flinch 84 (24
  frames), 89 (50), a second flinch 85 (24) and one whole 89 (63): 161. This is the original's behaviour, not a missing
  unlock. The smoke checks each frame that the stick is off exactly while the bit is set, and that the punch, a flinch or
  the one pass of 89 after it is what holds it.
- No other smoke or matrix line moved.

Tests: tests/retail_player.cpp testPlayerMoveBody (clips, rates, mode byte, turn, +308, facing, refusals) and
testCityPlayerStickMove (the run, walk and stops on the clock, the handover's velocity, the blocked and allowed lock turn,
Character::Stop, a dead player's -1, Respawn's idle). Mutation: cityPlayerSetAnim without the cache store fails the second.

# OG-668: the blood splash in the city game (CityRender)

Four empty `MeleeNpc` bodies (`addToRoot`, `setMaterialFlag`, `setNodeVisible`, `updateNodeAbsolutePosition`) and a
constant `restartBloodSplashTimeline` kept CityRender from drawing `Character::m_bloodSplash`.

Original (`build/reviews/OG-668/arm`):
- `Character::showBloodSplash` 0x2f30d5 (b_isBloodOn): the first hit grabs `s_bloodsplash` (a pool of
  `./p_blood_00.bdae`, `Character::loadBloodObjects` 0x2f18b5), sets material flags 2 off, 16 on and 128 off and adds the scene
  to the root node. Every hit then does setVisible(true), setPosition, updateAbsolutePosition and, on the first animator's
  timeline, setLoop(false), jumpTo(start), setScale(1) and the callback. There is one scene for the whole game. A second hit
  moves and restarts it. The second vector argument is not read, so it has no direction, and no bone is involved.
- It has four callers: `Character::shoot` (0x2f5e3e, the ray's hit point), `Character::kick` (0x2f70c6, the victim's
  position), `Character::punch` (0x2f73a6, the victim's position raised by half the attacker's +156) and
  `PlayerTest::snipe` (0x305980, the ray's hit point). A car, a fire and an explosion raise none, and the game has no other
  melee weapon. The Player is a victim like any other.
- The function draws no random number. `Character::punch`'s sound draw (lrand48 % 3) comes before it, as already ported.
- `BloodSplashAnimCallback` 0x2f2c35 ends it: jumpTo(start), setScale(0). The node stays visible and has no particles.

Port:
- `city_blood_splash.h`: `CityBloodSplash`, the scene's calls. `CityItemWorld` (city_items.cpp) implements it over its scene
  pools and draws it with the actor pass. A playback without that owner has a `CityBloodSplashRecord`.
- `retail_blood_splash.h`: the timeline restart, one body for both hosts.
- `LevelObject::GetPosition` 0x31684d of a Character is its scene node, which stands +156 (the Bip01-node's Z, about 95 cm)
  above the ground. `MeleeNpc::combatPosition` and `objectPosition` gave the ground, so a shot was aimed at the feet and its
  splash lay on the ground. They now add `meleeRootHeight156`. `combatHeight156` was the constant 0. The rays of
  `canSeeLevelObject` and `CastRay` therefore start and end at hip height too, which moves some fights by a few frames.
- Every other reader of a Character's vt+0x30 position has the same height (review):
  - `Item::checkPickableProximity` (100 cm in X, Y and Z on foot). A dead NPC's Item lies at the NPC's scene node, so it was
    95 cm above the player's ground position, and out of reach where he stood 5 cm lower. `CityItemDrops::playerRootHeight` gives the item
    world the player's +156 after his animation.
  - `NPC::isOutsideSearchRadius` 0x2fd565, and the positions the AIManager controllers read (`CityPlaybackAiPlayer`,
    `CityFightAi`, `CityPedestrianAi`).
  - `Explosion::applyExplosionDamage` 0x32f769, for the pedestrians, the fight NPCs and the payphone attacker.
  - A hidden NPC in a seat (+236 0x400, +4 bit 1 clear) has the position of the car: NPC::GetPosition 0x2fd70d.

Open: the player's own entry in `applyExplosionDamage` is still at the ground, so he takes a few points too much near a wreck (57 for
49 at 650 cm of an 800 blast). vulkan.cpp makes that entry, and its script 36 smoke computes the same amount from the ground.

Limit: a pedestrian or fight NPC that only walks or stands by the stand-in's clip (its clock at -1) takes the rest pose's
height, not the walk's (a few centimetres).

Tests: `city_collision_test` (the punch's and the kick's position, the calls, one grab, one restart per hit), `city_items_test
--assets` (a fight's splash drawn from the retail scene around the hit, its end, a second hit, the level reload).

# OG-696: a Character is drawn at his body in the city game (CityRender)

A surviving officer who fled along his own car was drawn up to 2.7 m from his shadow. He was not alone: every NPC with a clip of
his own (a flee, a car hit, the exit from a car, a pull-out) was drawn with the clip's Bip01-node track still in the skeleton.
The run moved the pose and the track moved the drawing again, and each loop jumped back. A car hit's fall moved only the
drawing.

Original, `Character::updateAnimation` 0x2f3489 (`build/reviews/OG-668/arm`): after every evaluation the root node gets
setPosition(0, 0, 0) (0x2f367a..0x2f368a), whatever +149 is, and its Z is kept as +156. With +149 and a body, the root's
displacement in the frame, turned by the scene node, becomes the body's velocity. `Character::hitByCar` 0x2f6299 selects
17..21 with +149 set.

Port:
- `cityNpcUpdateAnimation` runs `retailCharacterUpdateAnimation`, the one body that the player and the retail session use,
  for the fight NPCs, the payphone attacker and the SpawnPoint pedestrians. It replaces `cityNpcRootMotion` (the average speed
  of the run and walk clips only) and OG-686's `cityNpcTakeClipTravel` (the thrown-out clip's whole travel at its end).
- `cityNpcClipSkeleton` draws, and gives the melee code, the clip with its root at (0, 0, +156).
- As in the original, `Character::setAnimation` leaves the root cache, so the first frame of a clip with +149 also carries the
  difference between the two clips' roots.

Deviations: a step off CityRender's ground or through a wall gets no velocity. The stand-in walk of a pedestrian keeps its own
motion. The Player's enter, exit and pull-out clips still leave his body at the door until they end (up to 1.1 m).

Checked against the retail session (review): a pedestrian hit at 28 km/h plays clip 18 there, its root travels (-46.85, -227.08) as
in CityRender, the body is carried away and pushed by the car, 164 follows after 3 seconds and ends 1.25 seconds later.

Diagnostic: `OPENGANGSTAR_OG696_REPORT_DRAWN_AWAY=1` reports on stderr every Character whose root is drawn more than 50 cm from his pose,
and every pedestrian whose pose is that far from his body.

Tests: `city_collision_test --vehicles` (a car hit's fall gives the body 2 m/s along the front; the thrown-out clip carries the
driver over its 3 m) and the asset mode (every clip of every SpawnPoint pedestrian is drawn within a metre of the body).
