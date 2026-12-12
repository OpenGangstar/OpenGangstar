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

* Weapons: superseded by OG-422 below (the opponents now equip their record weapon and shoot).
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
gun switch on distance), but the CityPlayback guards are not AIManager guards (OG-423) and have
neither bit.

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

* CityRender draws no gun in the hand, no muzzle flash, no bullet trace or impact and no HUD hit
  warning: their positions and state are recorded only (`muzzleFlash`, `cityBulletTraces`,
  `hitWarning`). The traces draw lrand48 as in the original.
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
  Weapon code, but only the one-handed gun clips (50..54, 140) are bound: no current CityPlayback
  melee opponent uses another type, and a missing clip throws.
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
