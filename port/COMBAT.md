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
| `Explosion::applyExplosionDamage` 0x32f769, `drawExplosion` (body) | `retailApplyExplosionDamage`, `retailDrawExplosion` (OG-424: also over the CityRender victims, `retailCityApplyExplosionDamage`; OG-426: with `PlayerTest::applyDamage` 0x30142d's seated branch, the car's `applyDamage` and `AchievementManager::recordDamage` through `RetailCityExplosionReceivers`) |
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
  attachment and the `BulletTraceManager` impact scenes and material.
* `Explosion::loadExplosion` (the `p_explosion_00.bdae` scene) is a required producer.
  `LevelObject::CastRay` 0x3179d5, `Item::drop`, `GameObjectManager::getAttackableTarget`,
  `WeaponManager::createWeapon` and `getWeaponInList` are interfaces.
* The Character vehicle transitions that switchMoveAnimation reaches are required: hijacked,
  positionInVehicle, exitVehicle, getInVehicle, closeVehicleDoorFromInside and throwOutDriver.
  So are `AIManager::addAI(Vehicle*)` and the Vehicle fields of the seat completion (OG-142).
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

* Weapons. The original Locos and guards equip their Beretta (range 2000, cone 35, damage 40) on
  NPC::attackTarget(obj), so they shoot from up to 2000 cm and punch only inside 150 cm.
  flags356 0x40000 (force unarmed) is written only by CopController and GuardController. The
  CityPlayback adapter reports weapon type 0, so the opponents stay unarmed as before.
* Opcode 46 (0x33ac02) and ActorAttack 0x33b186 call NPC::attackTarget for every faction 1 / 2
  NPC; the port keeps `clearActorAttacks` (stop) and the once-hit `attacking` trigger. In
  script 27 Juan_00 is enabled during the fight and would join in the original.
* getAttackableTarget is the port's nearest-hostile choice (Side) with the health > 25 test.
  npcGoToVehicle holds. EvNPC events have no consumer. The blood splash records its position but
  is not drawn (Character +156 is taken as 0). The lock billboard is not drawn.
* NPC::applyDamage 0x2fed91 subtracts the damage from +220 without a floor (a 100-health Loco ends at -8
  after nine Fists hits). The port clamps the opponent's health at 0, as the old punch code did, because
  the CityPlayback defeat and payphone checks test `health == 0` (OG-415 review).
* Root motion uses the run / walk clips' Bip01 root speed along the NPC's front; punch root motion
  is ignored.
* The player's own punch (PlayerTest::attack) keeps the half-clip contact. The player's clock
  tracks only the punched reactions, and input is held only during 86 and 164.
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
