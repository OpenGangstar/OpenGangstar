# Loaded weapon scalars, ammunition and reload

`RetailWeapon` owns the loaded scalar record and the sole mutable clip count
for one weapon. It consumes the authoritative `CityWeaponMetatype`; it does
not parse assets, construct a game object, attach a scene or create projectiles.
The composing canonical weapon must retain this state rather than rebuild a
clip snapshot for each operation.

`RetailWeaponAmmo` owns the initialized ammunition portion of the original
manager: two rows of seven signed32 counts and one unlimited policy, initially
zero/false. It borrows the canonical current Player context word by reference.
That reference must remain valid for its lifetime. It is not the complete
WeaponManager constructor or init, which also creates twenty game objects and
performs HUD effects.

## Scalar state

The loaded weapon type, ammo type, clip size, range, cone, damage, shoot
frequency and dry-shoot frequency remain signed32 values. Initial clip equals
the loaded clip size, including negative values. Clip and clip-size setters
write their separate original fields without clamping or implicitly reloading.
Double/two-handed predicates use the decoded loaded flags. Gun types are
1,2,3,4,5,6,8; projectile type is 7. Other firing flags, locking and readiness
state are outside this component.

## Ammunition and context

Each `getAmmo` and `setAmmo` independently resolves context=-1 from the current
borrowed Player word. Explicit contexts 0/1 bypass that lookup. There is no
cached context or second unlimited-aware reserve store.

`getAmmo` returns 1 only when actual stored count is nonpositive and manager
unlimited is enabled; otherwise it returns the actual signed count. `setAmmo`
skips a write when unlimited is enabled and stored>=requested. Ammo type 6 is
never written by this setter, even when unlimited is disabled. Negative and
extreme values are retained.

`counts()` exposes the sole actual raw store for later original producer and
restore composition. It does not implement those producers or save restoration.
Public get/set reject invalid type/context table accesses explicitly rather
than reproducing original out-of-bounds memory behavior. A valid explicit
context still works when the unused current Player word is invalid.

## Reload and mandatory sound

`reload(roleUnlimited, ammo, sound)` preserves original branch order:

- Per-call unlimited sets clip to clipSize without any ammo/context table
  lookup or write. It is independent of the manager unlimited policy.
- Otherwise it reads the current public reserve with AnyContext. Rocket type 7
  assigns clip 1 and subtracts1 only when reserve>0 or manager unlimited is
  enabled; an empty non-unlimited rocket retains its previous clip.
- Other types fill to clipSize and subtract it when sufficient or manager
  unlimited is enabled. Otherwise they assign clip=reserve and local reserve0.
- It calls `setAmmo` with AnyContext anew. Existing clip is never added back to
  reserve. Type6 and unlimited setter rules remain authoritative.
- Finally it calls the required reload-sound endpoint on the actual live
  weapon, including empty-rocket and per-call-unlimited branches.

`RetailWeaponReloadSound` has no default implementation. A genuine sound owner
must implement it for production composition. Its callback observes committed
clip/ammo state; mutations it makes survive because no deferred commit follows.
This component does not substitute a silent successful host.

Signed subtraction uses `retailSubtractInt32`, preserving the ARM signed32 bit
pattern without native signed overflow. The existing timeline helper and its
comments/arithmetic were moved unchanged into `retail_integer.h`, with only
the prefixed shared name and its three timeline call sites changed. There is
no general arithmetic framework or other timeline behavior change.

## Original evidence and validation

Recovered `Weapon::Load` assigns clip=clipSize and the exact decoded scalar
fields, and loads double/two-handed flags from source data. Original manager
`getAmmo0x331409`, `setAmmo0x33161d` and `Weapon::reload0x330bf9` establish the
rules above. Original scalar getters/setters and predicates are recovered in
the original `Weapon.cpp`; source offsets are evidence only and are not used
as native layouts. Manager constructor0x331285 starts unlimited false; the
separate init ammunition loop allocates/zeros both seven-word rows.

The independent reference replay executes 2,940 original controls: 84 get,
504 set and 2,352 reload cases. They include both contexts, manager/per-call
unlimited roles, type 6, rockets, retained clip and signed32 extremes. Native
Release/Debug snapshots match every output and mandatory sound observation.
Additional original controls confirm fresh AnyContext resolution, sound after
all state commits with surviving callback mutations, and per-call unlimited
bypassing even invalid unused ammo/context fields.

Native checks also cover invalid bounds, scalar setters/predicates and all 11
weapon definitions loaded through the existing asset decoder. Full x64 builds
and CTests include the existing timeline tests after helper extraction.

OG-143 adds `RetailCombatWeaponBinding` (retail_character.h), the combat view over this record:
its scalar getters are these fields, and `RetailWeaponCombatHost` keeps isReady, shoot,
shootProjectile, reloadRocket, the scene nodes, flags4 and the metatype required. The weapon
effects that firing produces (Rocket flight and explosion, Explosion::applyExplosionDamage,
BulletTraceManager) are ported in `retail_weapon_effects.h/.cpp`; see COMBAT.md.

OG-153 (below) adds the Weapon game object and the complete WeaponManager over these two stores.
Projectile ownership beyond the Rocket handle, scene attachment, sound playback and the
production bindings remain host interfaces. No manual gameplay or mission progression is used for
validation.

## Weapon game object and WeaponManager (OG-153)

`retail_weapon_manager.h/.cpp` ports the rest of Weapon.cpp and all of WeaponManager.cpp, plus
the PlayerTest weapon/cash accessors and `CHudManager::switchWeapon()` / `switchWeapon(int)`.
The scalar record and the clip are still the `RetailWeapon` above, and the reserve ammunition and
unlimited policy are still `RetailWeaponAmmo`. There is no second copy of either.

| Original | Native |
| --- | --- |
| `Weapon(int)` 0x330549, `Load` 0x330665, `loadWeaponFlash` 0x3305c9, `~Weapon` 0x3304f1 | `RetailWeaponState` (ctor, `load`, `release`), `RetailWeaponObject` |
| `show`/`hide`/`lock`/`unlock`/`reloadRocket`/`drawMuzzleFlash`/`isReady`/`playDrySound`/`playReloadSound`/`playShootSound`/`reload` | `RetailWeaponState` members of the same names |
| `shoot` 0x331021, `shootProjectile` 0x330fc5, `shootProjectileFromCar` 0x330e49, `shootFromCar` 0x330f49, `snipe` 0x330efd, `photo` 0x330ecd | same |
| WarmUp | the Weapon vtable keeps `LevelObject::WarmUp` 0x3167dd (empty), so `RetailWeaponObject` inherits it |
| WeaponManager ctor 0x331285, `init` 0x3312cd, `clean` 0x3311e9, `createWeapon` 0x33172d, `addWeapon`, `unlockWeapon`, `getAmmo`/`setAmmo`, `getWeaponInList`, `getCurrentWeapon`, `limitToWeapon`/`getWeaponLimitedTo`, `lockAllWeapons`/`unlockAllWeapons`, `setWeapon`/`setLHWeapon`/`setRHWeapon`, `swapWeapon()`/`(int)`, `nextWeapon`, `isWeaponUsable`(`FromVehicle`), `getKeepWeaponsWhenBustedCost` 0x331a09 | `RetailWeaponManager` |
| `CHudManager::switchWeapon()` 0x3238ad / `(int)` 0x323d19 | `retailHudSwitchWeapon` |
| `PlayerTest::richAsCroesus` 0x300ddd, `isRichAsCroesus` 0x300de5, `setCash` 0x300ded, `lockSwitchWeapon`/`unlockSwitchWeapon`, `switchWeapon(bool)` 0x3016b5 | `RetailPlayerWeaponState` and the `retailPlayer*` functions |

OG-665: the scene calls of `~Weapon` 0x3304f1 (`RetailWeaponState::release`) can throw in the
port. `RetailWeaponObjects::destroyWeapon`, and with it `WeaponManager::clean`, runs them before
the object is destroyed, so the error reaches the caller. The release runs once: when that
error unwinds through an owner that destroys the Weapon too, nothing fails again, and the first error
is the one that is reported. `~RetailWeaponManager` calls `clean` as the original's
destructor does. An error there, or in the destructor of a Weapon nobody released,
ends the process with its reason (`retailTeardownAbort`) and is never discarded.

Every other callee is a required interface with its original address and no default:
`RetailWeaponHost` (timer, sound, achievements, HUD selector, `Rocket::launch`, `PlayBulletTrace`,
the scene-node and timeline calls, Collada construction), `RetailWeaponObjects`
(`CreateGameObjectFromMetatype`, `AddGameObjectOfType`, `delete`), `RetailWeaponManagerHost`
(PlayerTest flags240, vehicle, context armor, the player scene nodes), `RetailWeaponHud`
(`AnimatedButton::setWeaponAnim`, `Ammo::setWeapon`) and `RetailPlayerWeaponHost`.
`RetailWeaponGameObjects` is the production `RetailWeaponObjects` over the canonical
`RetailGameObjectManager`, and `retailCreateWeaponObject` is the `RetailGameObjectFactory::createWeapon`
body: `new Weapon(4)`, then `Weapon::Load`. `RetailWeaponObject::combat()` is the OG-143
`RetailCombatWeaponBinding`, and its `RetailWeaponCombatHost` calls are bound to the ported
`isReady`, `shoot`, `shootProjectile` and `reloadRocket`.

Rules taken from the disassembly:

* createWeapon and init map types 0..9 to metatypes 50, 8, 41, 0, 128, 155, 42, 123, 130, 11.
  init does not hide the weapons or count them by type. createWeapon of a type outside 0..9 makes
  no object and then dereferences NULL in `AddGameObjectOfType`.
* `isWeaponUsableFromVehicle` is true for types 1..6 and false for 0, 7, 8 and 9. A type outside
  0..9 (unsigned) returns the manager pointer in r0, which callers read as true.
* `nextWeapon`: a limit below 10 (unsigned) wins and remembers the current weapon. Otherwise the
  remembered weapon is used when it is present, unlocked and usable. Otherwise the list is walked
  `(current + 1) % 10`, and `count` usable weapons are taken in at most 10 failed steps.
* `getKeepWeaponsWhenBustedCost` walks `MenuManager::s_WeaponShopData` (8 records of 20 bytes:
  the price, then category in the low halfword and index in the high halfword). An unlocked
  category-163 weapon costs `price*10*q/100`, where q is 2 for the pistol or Uzi when its pair
  (2 or 6) is unlocked too. The vest (category 73, index 1) costs `price*10*armor/20000` for
  positive armor of the current context. The products wrap and the divisions truncate.
  `retailWeaponShopData` is the retail table, read from the library's .data.
* `Weapon::Load` keeps flag bits 1 and 3. It loads the muzzle flash only when the weapon has a
  scene, builds the second gun only for a double weapon, and stops both scenes' timelines at their
  end. It ends with `delete[] LevelObject+28`, so `RetailWeaponObject::name()` is NULL after Load.
* `isReady` divides `1000 / frequency` signed and compares the elapsed time unsigned. With an empty
  clip it plays the dry sound when the dry period has passed. `shoot` alternates the two guns of a
  type-2 weapon with flag bit 1, and type 6 fires both. Every shot then stamps the time and plays
  its sound. Types 3, 5 and 6 alternate their shot sound with flag bit 3.

## Native adaptations (checked)

* An original NULL dereference, an index outside a 10-entry list, a context outside 0..1 or -1, and
  `__aeabi_idiv` by zero throw `RetailWeaponError`. Every such refusal that the oracle generated is
  replayed and must also throw natively.
* `Weapon(int)` leaves flag word +0x58 unwritten (heap bytes), and Load sets only bits 0 and 2. The
  port starts the word at 0, so the first type-2 shot uses the first gun and the first type-3/5/6
  shot sound is the "set" one. The oracle covers both values of bits 1 and 3.
* Never-written timeline fields (+0x68, +0x74) are `nullopt`. `drawMuzzleFlash` with a muzzle and
  no timeline written throws.
* `RetailWeaponState::reload` uses the canonical `RetailWeaponAmmo`. The original reaches the
  manager's arrays, which are NULL before `init`. The manager's own `getAmmo`/`setAmmo` refuse
  before init.
* `RetailWeaponManager::createWeapon` is a member (the original is static over `s_gom`).

## Evidence (OG-153)

The oracle scripts are in `port/build/reviews/OG-153/` (`og153_oracle.py`, `og153_save.py`,
`og153_gen.py`, `og153_gen_save.py`, with copies of the OG-114 and OG-127 bases). They run the
original text listed above under unicorn. Every other callee is a recording endpoint, and any other
PC or NULL-page access fails the case. `tests/retail_weapon_manager_original.inc` holds only the
int32 case inputs and FNV-1a 64 digests of the token trace and the final state.
`retail_weapon_manager_test` replays every case natively with the same endpoints.

| Family | Original code executed | Matched | Refusals matched |
| --- | --- | ---: | ---: |
| 0 Weapon functions | isReady (frequencies, signed/unsigned time, dry sound), shoot, shootFromCar, snipe, shootProjectile, shootProjectileFromCar, reloadRocket, the three sounds, lock/unlock/show/hide and the predicates, photo, ~Weapon, over types -1..10, flag bits, clips and node sets | 6,165 | 703 |
| 1 Weapon::Load (after a real Weapon(4)) | scene/no scene, flags4, flash dummy, NULL flash, animator lists with and without a controller, double and two-handed, the second gun and its flash | 876 | 24 |
| 2 Sequences | init, createWeapon, getAmmo/setAmmo, unlockWeapon, lockAll/unlockAll, limits, nextWeapon, swapWeapon, setLH/RH, isWeaponUsable(FromVehicle), getKeepWeaponsWhenBustedCost, addWeapon, clean; CHudManager::switchWeapon both; PlayerTest switchWeapon/lock/unlock/richAsCroesus/isRichAsCroesus/setCash; reload and shoot accounting with time advancing (6,820 operations, state compared after each) | 398 | 181 |
| 3 SaveGame blocks 2/3/13 | SampleAndSave and LoadAndApply with the real WeaponManager | 342 | 0 |
| 4 Retail creation (`--assets`) | the 10 retail weapon records (metatypes 50, 8, 41, 0, 128, 155, 42, 123, 130, 11) through Weapon::Load and createWeapon, in 3 scene configurations, against the native GameObjectManager over the retail catalogue | 30 | 0 |
| **Total** | | **7,811** | **908** |

A refusal is an original NULL dereference (for example `shoot` of a weapon without a muzzle flash,
or `unlockAllWeapons` over a NULL entry) or `__aeabi_idiv` by zero. The native replay must throw
for each of them.

Mutation checks failed the replay: the vest divisor 20000 -> 2000, reload sound 257 -> 256 and the `nextWeapon` step `% 10` -> `% 9` together gave 194 failures.

## Save binding (blocks 2, 3, 13)

`RetailWeaponSaveSource` and `RetailWeaponSaveTarget` implement the weapon methods of
`RetailSaveSource` / `RetailSaveTarget` as `final` over a `RetailWeaponManager`. The deriving
production class supplies the rest:

* Source: `ammo(type, context)` = `getAmmo`, `weapon(id, context)` = `getWeaponInList` then
  `isLocked`/`getClip`/`getClipSize`, `weaponLimit()` = `getWeaponLimitedTo(-1)`.
* Target: `lockAllWeapons`, `restoreWeapon` (`getWeaponInList(id, context)`, `setClip`,
  `setClipSize`, then `unlock` when the block is unlocked), `setAmmo(type, count, context)` and
  `limitToWeapon(id)` = `limitToWeapon(id, -1)`.
* The manager must be initialized before a sample or a load. The target's `switchContext` must
  store the Player context word that the manager's `RetailWeaponAmmo` borrows, because block 13
  resolves context -1 after block 12. Nothing is bound in vulkan.cpp yet.

## OG-210: the production K14 hosts

`world_host_weapon.h` binds every row of `RetailWeaponHost`, `RetailWeaponManagerHost` and
`RetailPlayerWeaponHost` (HOST_INVENTORY.md K14). `RetailWorldSession` composes the three hosts
(`weaponHost()`, `weaponManagerHost()`, `playerWeaponHost()`). The canonical Weapon objects (CGameFactory
creators), the WeaponManager built at step 9 and K28's `PlayerTest::switchWeapon` borrow them.

* Scene identities. A `RetailWeaponNode` is one of three things: a LevelObject +16 scene (the
  `RetailActorScene`, whose ISceneNode is its root), a scene that `constructFlash` / `constructSecondary`
  built, or a `RetailActorSceneNode` that `getSceneNodeFromUID` found below one of those. Each call resolves
  the identity against the live owners: the constructions the host holds and the global root's actor edges.
  An identity that no live owner knows throws. The host never casts an unknown pointer.
  OG-685: `WeaponManager::setWeapon` 0x331821 empties the hand with `removeAll` 0x273b4d before it adds the new
  gun, so the old gun has no parent and no edge. The original gun lives on: `LevelObject::Load` 0x316fed adds the
  scene to the root and never drops the `constructScene` reference, `~LevelObject` 0x3172e5 does. Natively
  `RetailLevelObject::constructedScene` is that reference. The host therefore also asks the WeaponManager's
  Weapons (`RetailWeaponManager::weaponOfScene`), and `addChild` 0x273479 grabs the scene from there. An NPC
  needs none of this: `NPC::equipWeapon` 0x2fe269 deletes its Weapon and creates a new one each time.
* `constructFlash` is `CColladaDatabase::constructScene(name, true, DefaultFactory)` 0x297e45. It makes one
  `RetailActorLoadedResource` per name and a fresh DefaultFactory scene. Then it runs `constructScene(bool)`
  0x297d8d: `constructAnimator()` const is added to the root. `constructSecondary` is 0x297ddd: the
  session's CGameFactory scene, whose construction (`RetailColladaSceneFactory`) already added the same
  animator (OG-246: the host adds none, so the root carries one). `firstTimeline` tests the list size as
  Weapon::Load does: an empty list is no timeline. Each construction holds one reference, which `drop`
  releases. A parentless scene dies with its last reference.
* Timelines are the `RetailTimeline` of the scene roots' animators. `jumpToStart` / `jumpToEnd` jump to
  CTimelineController +0x10 / +0x14 (`RetailTimeline::startTime` / `endTime`, OG-246); an unconfigured
  range throws.
* Character::switchWeapon 0x2f28ed and goFromCombatToIdle 0x2f27c9 are ported here
  (`retailCharacterSwitchWeapon` / `retailCharacterGoFromCombatToIdle`) over the Player's native
  Character fields and calls. Character::ready 0x2f26ad goes through the K05 `RetailPlayerCombatSource`.
* The K11 rows go to the session's `RetailWorldHud`, the K13 row to `RetailWorldAchievements`, and the K12
  `playSound` to the borrowed `RetailWorldWeaponSound`.

Precise blockers. Each one throws and names the unported owner:

* Moving or dropping an authored scene node: `addChild` of a `getSceneNodeFromUID` node, or `removeAll` /
  `remove` of a child that its scene's vectors own. Whole scenes move under any parent (OG-244 nested
  scene edges, SCENE_GRAPH.md): the Beretta's `Weapon::loadWeaponFlash` adds the muzzle flash under
  `flash_dummy_gun-node`, and `WeaponManager::setWeapon` moves a gun's LevelObject scene under the
  Player's `r_h_weapon-node`.
* `getAnimators` of a node whose first animator the host did not add (the native list is private).
* `Weapon::photo`'s CHudManager +0x74 (Background) byte +0x38, which `RetailHud` does not model.

OG-243: the original `WeaponManager::createWeapon` 0x33172d calls only CreateGameObjectFromMetatype,
setVisible(false) and AddGameObjectOfType. It links the Weapon into no list. `LevelObject::Load` already
preselected the Weapon's +0x20 list (0x3171ca getObjectList, 0x3171d2 str). So
`GameObjectManager::RemoveAndDestroy` 0x315f05 reaches that list's RemoveAndDestroy, whose Remove of a
never-linked entity clears only +0x20, and then deletes it. `RetailWeaponObject` has the same preselection.
`world_host_weapon_assets` destroys a created weapon through the real manager. `createWeapon` needs no
change; a throwing NPC teardown comes from a host that does not map the NPC's `RetailWeapon` to its
`RetailWeaponObject`.

Tests: `world_host_weapon` replays original executions (`tests/world_host_weapon_original.inc`,
`port/build/og210/og210_oracle.py`):

* 2232 switchWeapon / goFromCombatToIdle rows and 42 createWeapon rows.
* With assets: the original Weapon::Load trace of every retail weapon record, and three
  WeaponManager::swapWeapon traces through the production host. Each trace is compared up to the
  production blocker. OG-244: every Load trace passes the flash's nested addChild and drop. OG-246:
  every gun's Load trace completes (the CGameFactory root carries its animator); the RPG
  (`createWeapon(7)`) stopped before Load, at K01 `constructNode` 0x2971c9, until OG-247: its LevelObject::Load
  now constructs the `gun_rpg-node` subtree (no root animator), and its Load trace (10 calls, from
  `port/build/reviews/OG-247/og247_weapon_oracle.py`, the OG-210 oracle with the RPG rows) completes. The three swap traces complete, including setWeapon's removeAll and the gun's
  addChild under `r_h_weapon-node`.
* OG-685: `world_host_script_manager_assets` equips every ordered weapon pair and then the first weapon again on a
  loaded session. After each change the right hand holds that gun alone, the left hand the second gun of a double
  weapon only, and the gun is at the hand.
