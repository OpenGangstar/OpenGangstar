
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
| `Explosion::applyExplosionDamage` 0x32f769, `drawExplosion` (body) | `retailApplyExplosionDamage`, `retailDrawExplosion` (OG-424, OG-426, OG-427: `PlayerTest::applyDamage` 0x30142d with its seated branch, `AchievementManager::recordDamage`, `NPC::applyDamage` 0x2fed91 with notifyAttacked's EvNPC 9, and `Vehicle::applyDamage` 0x30a2e1 once per shape) |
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

* These were on this list and are ported: `LevelObject::canSeeLevelObject` 0x317381 and `CastRay` 0x3179d5
  (retail_raycast.cpp), `Weapon::isReady`, `shoot`, `shootProjectile` and `reloadRocket` (retail_weapon_manager.cpp) and
  `Rocket::Load` (retail_rocket_object.cpp).
* The Character vehicle transitions that switchMoveAnimation reaches are required: hijacked,
  positionInVehicle, exitVehicle, getInVehicle, closeVehicleDoorFromInside and throwOutDriver.
  So are `AIManager::addAI(Vehicle*)` and the Vehicle fields of the seat completion (OG-142).
  The NPC binding has all six. On the Player only positionInVehicle runs (PLAYER.md, "OG-760").
* Words of NPC that Character reads: +424 (faction), +428 (category) and +356 (flags). The original reads them only
  behind a test for category 5 (NPC): setReloadWeaponAnimation 0x2f1fc0, goToCombatIdle 0x2f25be, ready 0x2f277e,
  shoot 0x2f5cc8, exitVehicle 0x2f60ec, switchMoveAnimation 0x2f66b6 and punched 0x2f6d22. The Player has category 8,
  so his answers to these reads are refusals (OG-760).

## The NPCs' punches (OG-415)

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
* Character::punched 0x2f6c45 is `retailCharacterPunched` (retail_character.cpp): 93 and 94 give flinch 84, 92 gives
  85, the kicks 90 / 91 give 162, and 95 (the uppercut) gives the knockdown 86, which ends at -1 (down). A player at
  -1 with health selects 164 at once.
* The specific animation for context 1 (record[1], every fight NPC) maps 165 to 36
  civil_man_idle, 188 to 39 civil_man_run, 202 to 40 civil_man_walk and 212 to 41.
* Damage: NPC::applyDamage applies only with +4 bit 2 (or a TagForKill); Juan_00's +4 is 0x240,
  so the player's punches do not hurt him. The player takes damagePlayer (armor first).

Fight NPC records (shared_gameplay.gmap type 5, `build/reviews/OG-415/scripts/npc_records.py`):
Loco_00..07 and LocoGuard_00..03 carry +4 0x244, delay 500..1500, health 100 and weapon 1
(Beretta). Fists (metatype 50) have range 150, cone 25 and damage 12
(`scripts/weapon_metatypes.py`).

## The NPCs' guns (OG-422)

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
* Character::shooted 0x2f6b31 (`retailCharacterShooted`): returns while dying (86 / 175), at 164, dead or with
  movement 0x10000; vt+0x84 applyDamage(amount, source, false); a non-player takes 162 when down, else 84 or 85 by
  `lrand48 & 1`; the player plays 129 (no player animation).
* PlayerTest::applyDamage 0x30142d: armour first (`armor -= amount; amount -= old armor`, floored at 0), then health.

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

flags356 0x40000 (forced Fists) is set only by CopController state 8 at wanted level 1 or less; GuardController's ctor
clears it and its state 3 sets 0x80 (no gun switch on distance).

OG-433 (the two mutations the OG-422 review left alive; ARM in `build/reviews/OG-433/arm/`):

* NPCWeapon on a Fists NPC. Opcode 82 (0x33a616) runs NPC::SetWeapon 0x2fda11, then NPC::equipWeapon(0, 0) at
  0x33a642. SetWeapon stores +392 and replaces only a gun (by createWeapon(0)); a Fists NPC keeps its Fists. So only
  the equipWeapon call (createWeapon(+392) at 0x2fe302) arms an NPC that NPCWeapon gives a gun.
* NPC::applyDamage 0x2fed91 on a shot NPC without LevelObject +4 bit 2: `if (+4 & 4)` (0x2fed96, `lsls #29; bpl`)
  guards both the damage and NPC::notifyAttacked. Character::shoot never reaches it for such an NPC: at 0x2f5b3c it
  blocks any CastRay hit that is not the player, not the player's car and has no +4 bit 2, so Character::shooted is
  not called. PlayerTest::snipe 0x30577d does reach it: it calls Character::shooted on any category 5 (or 3) hit
  (0x3058a8..0x30594a) and makes no +4 test. The punch filter (Character::punch 0x2f71cc) blocks such NPCs too.
* These tests kill both, and also a Character::shoot that drops its own 0x2f5b3c block:
  * `playerSniper`: a snipe at a Loco_00 without bit 2 plays 84 / 85, takes no health, sets no
    target and raises only EvPlayer(22, 2), not the kill's 22 / 1.
* OG-590: SetWeapon with no Weapon (ARM in `build/reviews/OG-590/arm/`). The Weapon slot is NPC +308 (0x134); +392
  (0x188) is the weapon type. SetWeapon 0x2fda11 stores +392 first. When +308 is NULL (0x2fda28 `beq`) it runs the
  same tail as the gun branch without the RemoveAndDestroy: createWeapon(0), +308 = it, then
  AddGameObjectOfType(s_type[weapon +0x24]). It does not test createWeapon's result (0x2fda54 reads byte +0x24).
  equipWeapon 0x2fe269 is what leaves +308 NULL in a live NPC: it calls s_gom vt+0xc
  (GameObjectManager::RemoveAndDestroy 0x315f05, the vtable at 0x4abc40) with no test, and that returns at once for
  NULL (0x315f0e). `RetailNpc::setWeapon` and `RetailNpcCombatBinding::npcRemoveAndDestroyWeapon` already did this. No
  runtime code changed. `world_host_npc_test` now pins each +308 state on the production host: NULL, Fists, after
  equipWeapon's RemoveAndDestroy, and a gun.

## The weapon's scenes and the hit warning (OG-431)

| Original | What it does |
| --- | --- |
| `Weapon::Load` 0x330665 | `LevelObject::Load(record, CGameFactory)` (0x2db9a9), then `loadWeaponFlash`. A gun timeline gets `setLoop(false)` and `jumpTo(end)`. A double weapon builds its second gun with flags 2 and 16 on, and that gun's own flash. |
| `Weapon::loadWeaponFlash` 0x3305c9 | `constructScene(muzzle, true, &DefaultFactory)`, SetMaterialFlag(2 false, 16 true), the gun visible, the flash under `flash_dummy_gun-node`, then dropped and hidden. The timeline is the first animator's. |
| `Weapon::drawMuzzleFlash` 0x330311, `WepaonAnimCallback` 0x3302fd | `setVisible(true)`. With a timeline: `setLoop(false)`, `jumpTo(start)`, callback = hide the node. |
| `HitWarning::hit` / `update` 0x3284e9 / `draw2d` 0x328641 | `timers[side] = 255`. Each update subtracts `(int)(elapsed * 0.51f)`. Each positive timer paints frame 116 + side at (0, 0), tinted with alpha = the timer's low byte (r = g = b = 255). |

## Opcode 46, the guards' GuardController and the player's punch (OG-423)

Original logic (ARM, llvm-objdump `--mcpu=arm1136jf-s`):

* Opcode 46, Script::executeCommand branch 0x33ac02: GameObjectManager::GetFirst(0) 0x314ff5, then for each object
  (next at +0xc) with LevelObject::s_type[+0x24] == 5 (an NPC) and NPC +0x1a8 (424, the faction) equal to 2 or 1:
  vt+0x98 setNextAnimation(-1, 1, 0, 0, 0), then NPC::attackTarget(NULL) (bl 0x2fe338 at 0x33ac68). There is no
  isEnabled or isDead test, but a disabled NPC is not in list 0: LevelObject::disable 0x316e81 clears the enabled bit,
  removes the object (GameObjectManager vt+0x8) and re-adds it to list 2 (`Add(object, 2)` at 0x316eda;
  LevelObject::enable 0x316f55 adds it back to list 0 at 0x316faa). So the walk never reaches a disabled NPC, and the
  port's skip of a disabled opponent is the original's reach (OG-423 review).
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

NPC::Update 0x2ffe0d raises EvNPC 26 (step 3, 0x3003e4), 1 (the movement branch's arrival, 0x300874) and 5 (the wait
branch, 0x300280), which bring GuardController to its states 2 and 1. NPC::wait is 0x2fd735. AI.md (OG-439) has the
evidence and the sequence; in short, a player who gets more than 2000 cm from an attacking guard is lost (19, state
10), the guard runs to where the player was, waits 6000 ms there (state 2), runs back to its post (state 1) and idles
under its GuardController (state 3) until it sees the player again (18, state 8).

* EvNPC 1 reaches only AIManager controllers (none for +428 6).
* Deviation: CheckDestination (a Box2D ray) is not modelled; the adjusted destination is the destination.

## Script 27's allies (OG-438)

Opcode 46 (script 27 75) reaches LC_00 and Juan_00 as well as Loco_00..02: the C2M501 arrival enables them (39
Enable(Marker_C2M5LC00, LC_00), 41 Enable(Marker_C2M5J00, Juan_00)), walks them to Marker_C2M5LC01 / J01 (40 / 42
ActorWalkTo) and leaves them enabled, so they are in GameObjectManager list 0 when 75 runs.

* Records (shared_gameplay.gmap, `build/reviews/OG-423/logs/npc_records.txt`): +428 6 (Enable adds no controller:
  0x33bd96), +4 0x240 (no bit 2), faction 1, health 100, weapon 0 (Fists). Script 27 has no NPCWeapon; script 18 73
  NPCWeapon(LC_00, 0) also leaves LC_00 on Fists.
* For a faction 1 attacker and a faction 2 target there is no health test (0x316068 -> 0x3160b6: attacker faction 1 ->
  distance); the `getHealth > 25` test (0x316074..0x31607e) applies to a faction 2 attacker (a faction 1 target,
  0x31606c / 0x316070, or a target hostile to it, 0x3160a8). NPC::attackCurrentTarget's drop of a target at or below
  25 health (0x2ff5d1, `retailNpcAttackCurrentTarget`) is also faction 2 only, so an ally keeps punching a weakened
  Loco.
* No Loco takes an ally through getAttackableTarget (+4 0x240 fails 0x315f6a). A Loco an ally hits turns on him
  (NPC::notifyAttacked 0x2fed45: SetTarget(source)) and keeps him as target: his health never falls to 25. Its
  punches never reach him: for a target that is not the player (category 8, 0x2f71c6), Character::punch 0x2f710d
  calls Character::punched only if its +4 has bit 2 (0x2f71cc) and its category is 5 (0x2f71d2) or 3 (0x2f71d8), so
  he neither flinches nor loses health.
* Kills by an ally count for 79 (WaitKilled on the tags): the kill test is the Loco's health.
* (Corrected by OG-447.) The player's lock never takes an ally: PlayerTest::getAttackableTarget 0x303315 skips
  NPC::isHostileTo with Fists (0x30333c), but NPC::isTargetable (0x30338e) needs LevelObject +4 bit 2 (0x30120a),
  which +4 0x240 lacks. See "The player's lock and punch (OG-447)".
* Script 28's opcode 46 therefore does not reach them, in the original as in the port.
* Deviation (unchanged pattern): the bodies spawn with the Enable marker's yaw, not the walk's final heading; the
  attack turns them at once.

## The player's lock and punch (OG-447)

Verified in the ARM build (`llvm-objdump --mcpu=arm1136jf-s`) against `src/game/ai/PlayerTest.cpp`:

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

`retailCharacterPunch` calls it, for the NPC's punch and (OG-453) the player's. A
body without bit 2 (an ally, +4 0x240) takes no flinch, damage, sound or NPC::notifyAttacked from the player's
punch. Before OG-447 the player's punch flinched any body and only the damage tested bit 2.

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

The player's clock now holds 144 / 90..95 / 89; `playerPunching()` replaces the `playerPunchMs` stand-in timer. Win32
reports the F / gamepad Y release (CONTROLS.md "Keyboard and gamepad"). The lock (getAttackableTarget, the payphone acquire) goes to
89 through Character::goToCombatIdle as _SetTarget 0x3012c4 does.

Effects: every punch press that runs draws once more from the shared lrand48 stream and plays a swing; the harness
presses F as soon as a clip ends, so its presses fall inside the 500 ms window and run the combo (144, 92, 93, 95 with a
knockdown, 94) and kick downed targets. Script 26 to 28's fights take longer (see the review vitals).

## The rest of the player's attack button and clock (OG-457)

Checked in the ARM build (`llvm-objdump --mcpu=arm1136jf-s`, listings in port/build/reviews/OG-457/logs) against the
matched sources (COnFootControlHandler.cpp, CControlManager.cpp, Character.cpp, PlayerTest.cpp):

* **The stick closes the window.** COnFootControlHandler::onEvent 0x32ed5d passes EvStickMove (7) to handleStickMove
  0x32e615 only while unknown12 (handler +0xc) is set. With a magnitude above 0 (`__aeabi_fcmpgt` 0x32e620) it calls
  PlayerTest::move, sets unknown13 (+0xd) and stores 0 in CControlManager +0x24, unknown28[2] (resetStickState,
  0x32e63c). A 0 against the device's real time closes the 500 ms window. unknown12: the ctor sets it,
  handleAttackPressed clears it (0x32e7cc), CControlManager::update sets it when no punch clip runs and no press is
  buffered (0x32d856), CControlManager::unlock 0x32d445 sets it.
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
* **Clip ends** (PlayerTest::updateAnim -> PlayerTest::switchAnim 0x303bb9): a deferred animation (+0xf8) goes first
  (setAnimation(next, 1.0f, true, true, false), next = -1, 0x303bce..0x303bec); else Character::switchCombatAnimation
  0x2f517d (retailCharacterSwitchCombatAnimation) for every clip on the player's clock: 86 (and 175) move +240 0x2000
  to 0x4000, then 86 / 87 / 88 / 162 / 175 clear the animation; 164 selects the idle with +240 &= ~0x80000000, the
  hit-by-car clear and CControlManager::unlock; 96 the idle. Then PlayerTest::Update (0x3053f6..0x305444, after
  updateAnim): isCurrentAnimation(-1) with health selects 164.
* The camera's root height follows the same clip.
* **Walking**: PlayerTest::move 0x3026b9 returns over an animation canAnimationBeInterrupted refuses (86, 164) and
  otherwise selects its run, so the walk replaces any other clip on the player's clock (it was 89 only).
* **The player's category 8** is one fact (`meleeCategory`) for the player's own Character, another Character's view
  of it and Character::punched's victim test.

## The CControlManager lock word and the stick (OG-461)

Checked in the ARM build (`llvm-objdump --mcpu=arm1136jf-s`, listings in port/build/reviews/OG-461/logs):

* **The lock word.** CControlManager::lock 0x32d1bd runs the active handler's releaseKeyboardKeys and stores +0x14 =
  1; unlock 0x32d445 sets COnFootControlHandler unknown12 when the on-foot handler is the active one (`[r0] == [r0 +
  4]`) and stores +0x14 = 0. Every unlock clears the whole word: the player's 164 end (0x2f555a), the door's end, the script locks' ends and GSFailure::dtor 0x2e1fc2 (PlayerTest::Respawn
  0x304b96) at the retry.
* **The 13 lock callers** (every `bl 0x32d1bc`; logs/lock_callers.txt, logs/unlock_callers.txt):

  | Caller | Site | On the default Play path |
  | --- | --- | --- |
  | Character::openVehicleDoor | 0x2f508c, 0x2f50be | the car door action (state, as OG-457) |
  | PlayerTest::updateCarInteraction | 0x3041a2 | the car door action |
  | PlayerTest::stopDriving | 0x3047c6 | the car door action (the exit) |
  | CControlManager::exitSniping | 0x32d470 | only with the sniper handler active (weapon 8 / 9); exitSniping unlocks itself (0x32d4a4). OG-504: ported (`RetailSnipingControls`, VEHICLE.md "OG-504") |

  The fades unlock at their end unless a cinematic runs (0x33c936 -> 0x33cb54, 0x33c95a -> 0x33cb9c); setState unlocks
  when the cinematic ends (0x33f42a). Script::executeCommand's other unlocks are at 0x33c00c (after ActorGetIn's
  initDriving(false)) and 0x33c02c, and Character::exitVehicle's is at 0x2f615c (a driver NPC).
* **The lock button** is dropped under the lock (onEvent): the Loco fights' and the payphone's.
* **The walk is the stick.** `playerStickAccepted()`: unknown12 (`attackControl.stickEnabled`) and no lock, and
  PlayerTest::move's own return over 86 / 164. It replaces the `playerPunching` stand-in: unknown12 is clear from an
  attack press (0x32e7cc) until CControlManager::update sees no punch clip and no buffered press (0x32d856).
* EvStickReleased with unknown12 set and no lock is handleStickReleased(false) 0x32e5ed: PlayerTest::stopMoving, then
  with PlayerTest +0x164 combatMode PlayerTest::resumeAttacking 0x3015b9 (+0x148 = 1, +0xf0 &= 0xfffffdff:
  `retailPlayerResumeAttacking`, shared with RetailWorldControlsFoot), unknown13 = 0. The press's
  handleStickReleased(true) runs it too. No function of the library reads +0x148 (only the ctor 0x30375c and
  resumeAttacking store it).
* **The attack button with no payphone attacker** reaches handleAttackPressed: PlayerTest::attack's acquireTarget
  walks the fight Characters (none outside the fights: no lock) and Character::punch swings, draws lrand48 and plays
  its sound at nothing (0x2f71b4). Before ActorAttack, the lock WaitForLock waits on names no Character: none.
* **CControlManager::update runs while the player is on foot and alive.** On foot is the original's: update returns
  unless the on-foot handler is active (after its sniper part). PlayerTest::Update calls it whatever the health
  (0x304fc2), but on this path the dead player has no Character::die state (its 86 ends at -1, which the 5000 ms
  exit's goFromCombatToIdle would turn into the idle 165): the death in a fight fails the mission in the same frame
  (s_failure 5, GSFailure on top: no PlayerTest::Update), so only the death frame and a death outside the fight
  scripts differ. Kept, as before.

## The rest of the player's CControlManager input (OG-465)

Checked in the ARM build (`llvm-objdump --mcpu=arm1136jf-s`, listings in port/build/reviews/OG-465/logs/arm):

* **The car and shop buttons follow the lock, not the punch.** COnFootControlHandler::onEvent drops every button but
  the skip under the lock or a cinematic. Otherwise:
  * a car button release is handleEnterCarPressed 0x32e5d9 -> PlayerTest::initDriving(true) 0x301911, which tests
    only isInCinematic;
  * a shop button release is handleEnterShopPressed 0x32e5bd -> Shop::trigger(true) of the closest shop.

  Neither reads unknown12 or the punch.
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

## The old lock's notify in _SetTarget(NULL) (OG-564, OG-605)

PlayerTest::_SetTarget 0x301261 reads the old target (+0x108, 0x301270). If it is not NULL and is an NPC
(`s_type[old+0x24] == 5`, 0x30127e..0x30128c), it calls `NPC::notifyTargeted(old, false, this + 4)` (0x301302) before
the +0x108 store (0x301292) and Lock::setTarget. The false branch of notifyTargeted 0x2fedad reads
WeaponManager::getCurrentWeapon (0x2fedc8; the result is unused), raises EvNPC {16, 4, npc} and stores nothing at +312
(that store, 0x2fee08, is on the true branch only). The shared layer (`setRetailPlayerTarget`) already did this.

  * playerTestStop: PlayerTest::Stop 0x301a3d, `_SetTarget(NULL, false)` at 0x301a68, reached from
    failureScreenDestroyed.
  * The arrest adapter's playerClearTarget: NPC::_arrest, `_SetTarget(NULL, true)` at 0x2fd6de. It also needs
    `arrestPayphoneTargetLocked`, or it stays unbound.
  * FPSCamera::enter: `_SetTarget(NULL, false)` at 0x333f9a, after CHudManager::sniping and before hideMesh and the
    unlock.

# OG-613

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

# OG-617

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

# OG-630: the sniping frames' weapon reload precedes the lock block

ARM (`build/reviews/OG-628/arm/PT_Update.txt`): PlayerTest::Update's on-foot path (0x304f94 `b 0x305104`) calls
Character::checkForWeaponReload at 0x30510a. Then come the turn and move code, the lock block 0x3051f0..0x305224
(_SetTarget 0x30523a), the move-to block, the +372 dispatch and updateAnim 0x30539a. updateAnim's block reaches
CControlManager::update 0x304fc2 through `b 0x304fbe` at 0x30541e. The hidden-mesh branch (0x304f98, FPSCamera::enter's
hideMesh) runs none of the three.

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

In the original both precede the move-to block 0x3052c8 and the +372 dispatch.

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

# OG-636: the reload and the lock block on PlayerTest::Update's hidden-mesh path

VEHICLE.md "OG-636" has the ARM and the car's side. The player's side:
- The test at 0x304f92 has two halves: sniping (FPSCamera::enter's hideMesh) and driving. The bit is set at case 5 of the
  entry (startDriving's hideMesh) and is cleared at the exit press (stopDriving's showMesh), so the reload and the lock block
  run during the door clips.

# OG-639: hideMesh's bit on both copies of the player's Character word

VEHICLE.md "OG-639" has the ARM and the car's side. The player's side:
- Character::setAnimation 0x2f1d91 returns 0 while +0xec has 0x800 (0x2f1db4..0x2f1dbc, before every other path), and
  setNextAnimation 0x2f1f35 stores nothing (0x2f1f3a). The shared guard (guardRetailAnimationSelection: meleeSetAnimation,
  RetailCharacter::setAnimation, the actor binding) already tested its word; the bit simply was not stored for driving.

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

## OG-622: PlayerTest::move and the idle on the player's Character clock

The stick now runs PlayerTest::move 0x3026b9, and the idle is an ordinary clip on the clock.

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
- When Character::setAnimation accepts, it stores the root node's X / Y (0, 0 after updateAnimation) into the root
  cache +0x44 / +0x48 (0x3018fa..0x301908). Without it the body jumps back by the previous clip's whole travel at each
  handover (41 cm from 179 to 188). A plain setAnimation leaves the cache alone.
- PlayerTest::Respawn's tail setAnimation(-1), setAnimation(165) and +0xf8 = -1 (0x304bbc..0x304bd6) are
  `retailPlayerRespawnAnimation`. Without them the get-up 164 an arrest came in stayed on the clock and refused the
  212 of GSFailure's PlayerTest::Stop (0x2e1fce).
- The mode byte blocks the lock block's turn (0x305690, `& 0xfe`) while the player walks. This closes the gap OG-637
  lists as open.

- A stick release is handled in the control part after updateAnim, one step later than the original's event pump.
- The camera direction handed to move has no Z. The turn uses its horizontal part only.
- The rocket launcher's clips (149, 155 and the type 7 variants) are selected but not loaded: the player never carries one.
  Selecting one throws.
- The player's +0xf0 is held in two words: RetailPlayer::flags240 (the door machine) and playerCombat.movementFlags
  (the Character clock). The first never holds a mode of 2 or 4, so the OR adds no false 0xfe. They can still
  disagree: a stopMoving on the door machine's word leaves the clock's mode and picks no stop clip. One shared word
  needs the door machine to bind the clock's; that is open.

# OG-668: the blood splash

- `Character::showBloodSplash` 0x2f30d5 (b_isBloodOn): the first hit grabs `s_bloodsplash` (a pool of
  `./p_blood_00.bdae`, `Character::loadBloodObjects` 0x2f18b5), sets material flags 2 off, 16 on and 128 off and adds the scene
  to the root node. Every hit then does setVisible(true), setPosition, updateAbsolutePosition and, on the first animator's
  timeline, setLoop(false), jumpTo(start), setScale(1) and the callback. There is one scene for the whole game. A second hit
  moves and restarts it. The second vector argument is not read, so it has no direction, and no bone is involved.
- It has four callers: `Character::shoot` (0x2f5e3e, the ray's hit point), `Character::kick` (0x2f70c6, the victim's
  position), `Character::punch` (0x2f73a6, the victim's position raised by half the attacker's +156) and
  `PlayerTest::snipe` (0x305980, the ray's hit point). A car, a fire and an explosion raise none, and the game has no other
  melee weapon. The Player is a victim like any other.
- `BloodSplashAnimCallback` 0x2f2c35 ends it: jumpTo(start), setScale(0). The node stays visible and has no particles.

# OG-696: a Character is drawn at his body

Original, `Character::updateAnimation` 0x2f3489 (`build/reviews/OG-668/arm`): after every evaluation the root node gets
setPosition(0, 0, 0) (0x2f367a..0x2f368a), whatever +149 is, and its Z is kept as +156. With +149 and a body, the root's
displacement in the frame, turned by the scene node, becomes the body's velocity. `Character::hitByCar` 0x2f6299 selects
17..21 with +149 set.

# Facts of the original that belonged to deleted sections

These were found while the second game (removed by OG-746) was written. The addresses are those of libsanangeles.so.

* ActorAttack is 0x33b186. As opcode 46 (0x33ac02) does, it calls NPC::attackTarget.
* Character::punch 0x2f710d: `retailCharacterPunchTarget` (retail_character.cpp) is the filter of its target
  (0x2f71b2..0x2f71dc, 0x2f73d0). Without a target the punch still picks its clip and plays the swing.
* PlayerTest::setAnim is 0x3018d1.
* The CControlManager constructor 0x32d235 sets the release stamp (+0x24) to 0.
* PlayerTest::onObjectKilled 0x304c05 on the release of a dead target: a lrand48 draw and a kill line for NPC +428 0 to 3
  (the Locos are +428 6 and the LocoGuards +428 5, so none draws), then EvPlayer(22, 0 / 7 / 1) by +4 bit 7 and +428.
* PlayerTest::Update on foot runs checkForWeaponReload (0x30510a), the lock block (0x3051f0) and updateAnim (0x30539a) in
  this order, once a frame.
* The lock block's hidden test is the scene node's isVisible (ISceneNode vt+0x48, 0x272881). LevelObject::disable 0x316e81
  hides the node (vt+0x50, 0x316eb8). When PlayerTest +0x108 is the disabled object it also calls Character::SetTarget(NULL)
  (vt+0xdc, 0x2f147d; 0x316f16..0x316f38, with the test of the target at 0x316f26 and 0x316f28).
* Character::die (0x2f2e9c..0x2f2eae) runs Lock::setTarget(NULL) only, when Lock +4 names the dying Character. That is the
  billboard, not PlayerTest +0x108. NPC::attackTarget() tests its target at 0x2ff602 and 0x2ff642.
* GS3DStuff::unload unlocks the controls at 0x2de92a, GS3DStuff::load at 0x2e04a6.
* Character::setVehicle 0x2f14ad (vt+0xb8, the NPC's too) stores +188 only.
* A tap on a car locks it: CameraManager::tappedTarget's second getClickedTarget pass (0x33307a) takes objects of s_type 3,
  and processTouchRelease calls `_SetTarget(hit, true)`. `_SetTarget` tests flags240 & 0xfe at 0x301322.
* PlayerTest::move stores the mode 0x202 or 0x204 in +0xf0 (0x3028c2, 0x302c4a, 0x302ce8, 0x302d50). PlayerTest::stopMoving
  stores mode 1 (0x3019e8..0x3019ee).
* `NPC::isOutsideSearchRadius` is 0x2fd565. NPC::GetPosition 0x2fd70d gives the position of the car for an NPC hidden in a
  seat (+236 0x400, +4 bit 1 clear).
* PlayerTest::updateCarInteraction (0x3041a2, 0x304288), PlayerTest::stopDriving (0x3047c6) and finishedStopDriving (0x301e9a) lock
  and unlock the CControlManager word during the door clips. Any other unlock ends that lock too.
* PlayerTest::moveTo's run replaces an interruptible clip (setAnim at 0x3024a2). PlayerTest::onTargetReached 0x3017b0 clears
  combatMode (+0x164, 0x3017b8).
* HudHighlight 111 (0x339de8) blinks only with tutorials enabled (ScriptManager +78).
* PlayerTest::snipe reloads the empty clip in the call that fires its last round (0x3058b2 and 0x3059e2: Weapon::reload(false)
  0x330bf9).
* A flinch that replaces the punch clip leaves +240 0x10000000 set, and CControlManager::update returns before its unknown12
  store (0x32d7ca). The flinch ends in goToCombatIdle (0x2f5264, 89 looped), which keeps the bit. switchCombatAnimation's
  default (0x2f5192) at the first loop end of 89 clears it, so the stick is off until then.
* The Player's scene node is set after the physics loop (UpdateSceneNode, called at 0x2e0ad2). SpawnPoint::UpdateSpawnCenters is
  0x307101.
* Script::executeCommand's WaitKilled calls showHighlight(-1), whose body 0x316d09 changes material flags and animators only.
