# Original world-load driver (OG-136, OG-145, OG-155, OG-156)

Status: **implemented** in `retail_world_load.h/.cpp`, with
`tests/retail_world_load.cpp`. The native driver runs the original
`GSLoading::update` / `GS3DStuff::load` step machine. It is checked against
original ARM execution of the same step machine over the retail data, and it
completes every step 0..13 there, including NPC::init on the 118 pooled NPCs
(OG-145). Since OG-156 every `RetailGameObjectFactory` creator is canonical:
no retail object of any kind is created by a capture or a derived-class
creator (see "Remaining host methods" for what production still binds).
`city_view.cpp` and `vulkan.cpp` are **not** changed. See "Production
integration task specification".

| Original (Thumb) | Native |
| --- | --- |
| `GSLoading::update(StateMachine*)` 0x2e2c09 | `RetailLoadingState::update(loader, host)` |
| `GS3DStuff::load(int, int&)` 0x2dfb15 | `RetailWorldLoader::load(step, percent)` |
| `LoadingPercents` (.rodata 0x414c4c) `{1,1,2,4,2,3,3,2,2,5,3,2,2,1}` | `RetailWorldLoader::loadingPercents` |
| `GS3DStuff::loadCityDesc` 0x2db62d | `readRetailCityDesc` |
| `WorldDescriptor(const char*)` 0x322afd, `Structs::WorldDescriptor::Read` 0x322ac1 | `readRetailWorldDescriptor` |
| `World` 0x3227e1, `World::AddFromDescriptor` 0x3228dd | `RetailWorld`, private `addFromDescriptor` |
| `GS3DStuff::loadCityGameObjects` 0x2db709 | the `addFromDescriptor` calls of steps 3 and 5 |
| `GameObjectManager::Setup` 0x315edd (ctor 0x315e5d, `LoadMetatypes` 0x315b4d) | step 2: `loadCityMetatypeCatalog`, then the `RetailGameObjectManager` |
| `LevelObject::setup` 0x3167e1 | `RetailLevelObjectTables::setup` (step 2) |
| `SceneNodeManager::setup` 0x32141d | `RetailScenePoolManager::setup` (step 0) |
| `PhysicAttributes::InitWorld` 0x31a951 | `RetailPhysicAttributesWorld` + `initWorld` (step 6) |
| `GameObjectManager::SpawnGameObject` 0x315a15 | `RetailGameObjectManager::spawnGameObject` |
| `Vehicle::WarmUp` 0x30a1c9 | `RetailVehicle::warmUp` (new, see "Changes outside") |

## Step machine

`GSLoading::update`:

1. While `unknown4 <= 13`, format the old percent with `"%i%%"` and pass it to
   `MenuManager::setText(8, ...)`. Then run `unknown4 = GS3DStuff::load(unknown4, unknown8)`
   and clear the touch screen.
2. Otherwise, increment `unknown4`.
3. When `unknown4 == 17`, switch to `GS3DStuff`.

`GS3DStuff::load(step, percent)` first adds `LoadingPercents[step]` to the
percent, and then runs the step:

| Step | Original | Native |
| ---: | --- | --- |
| 0 | `loadPerformanceProfile("./PhonePerformanceProfiles.gmap")`, `SceneNodeManager::setup`, `addMaterialRenderer` | host (OG-167 session: `retailLoadPerformanceProfile`), `pools.setup()`, OG-168 session: `retailGS3DStuffAddMaterialRenderer` |
| 1 | `setOption(128, true)`, `lastTime = getRealTime()`, `targetFrameRate = 100` | host; `lastTime()` |
| 2 | `GameObjectManager::Setup` (LoadMetatypes), `LevelObject::setup`, `loadCityDesc("./cityparts.array")`, part/step = 0 | native |
| 3 | Read the `WorldDescriptor` of the current part. Pass 0 runs `loadCityVisual`; every other pass runs `AddFromDescriptor(spawnPointsOnly=true)` (LoadSpawnPoints). Advance the part; after the last part, reset the part and advance the pass. Return 3 while part < count and pass <= 1, else 4. | host `loadCityVisual`; native LoadSpawnPoints |
| 4 | City build: sun node, lights to the root, `OctTreeAABB(city, 20)`, batch (VISIBILITY.md) | host `buildCity` |
| 5 | For every part: descriptor, `AddFromDescriptor(false)` (Load), `delete[]`. Then `delete[] s_cityParts`, `SpawnPoint::CreateAllSpawnInstances`, camera far value 9000 | native Load; host for the rest |
| 6 | Heightmap `constructScene` + `CreateNeighborTris` + drop, `LoadArrays("./nav_mesh_arrays.bin")`, `InitWorld`, five visibility arrays | host, host, native `initWorld`, host |
| 7 | Sky box | host; OG-159 session: `RetailSkyBox` |
| 8 | Sun glow billboard | host; OG-159 session: `retailCreateSunGlow` |
| 9 | `new PlayerTest(s_world)`, `AddGameObjectOfType(s_type[player+40])`, WeaponManager init/setPlayer, minimap follow, `switchContext(0, false)` | host, native `addGameObjectOfType`, host |
| 10 | For lists 0, 1, 2: category 5 `init()`, category 15 with `Item+88 == 3` minimap tracking, category 4 `addWeapon`; then `CleanNode(sceneNode)` | native traversal and `RetailNpc::init` (OG-145: Character::init, SetWeapon, setAnimation through `s_timelineController`); host for the rest |
| 11 | `setGameLoaded(true)`, scripts (missions, `GameContinue`, `loadScript`), highlights, blood objects, Player script/camera mode | native flag; host; OG-159 session: all but `GameContinue` and `s_playerTest`; `enterMode` is the session's since OG-173 (`RetailPlayerCameraHost`) |
| 12 | Bullet manager, `TrailMgr` (4, 60, 0, 600, 25, 0.15), fog, orientation, WantedLevelManager | host; OG-159 session: all |
| 13 | Sound buffers, touch inputs `!isInCinematic`, `SetDrawAll(true)`, controls init/unlock, iPod playlist when > -2 | host with the original branches natively; OG-159 session: all |

With the 9 retail parts this is 3 + 18 + 10 load calls plus 3 counter
updates: 34 updates, ending at 101 percent.

Every unported callee is a required `RetailWorldLoadHost` or
`RetailLoadingHost` method. Each method is named after its original call and
has no default.

Checked domains (the original is unchecked):

* a step outside 0..13;
* `Setup` run twice (the original leaks the first manager);
* step 3 after step 5 deleted the parts (use after free);
* a part index outside the list;
* a negative part count;
* `AddFromDescriptor` before `Setup` (NULL `s_gom`);
* a missing resource;
* a category-5 object that is not a Character.

`AddGameObjectOfType` keeps the OG-106 category check. For example, the
original `typeCounts[-1]` write rejects.

## Physics world

`RetailPhysicAttributesWorld` owns `PhysicAttributes::s_world` and the ground
body. Native adaptation (checked): `RetailVehicle` binds its `b2World&` at
construction, but the original constructs vehicles at step 5, before
`InitWorld` runs at step 6. The `b2World` is therefore constructed with
InitWorld's constant arguments (bounds of ±2000 m, zero gravity, sleep on)
when the owner object is built. `initWorld()` then runs the remaining
statements in original order:

1. `SetPositionCorrection(true)`
2. `SetContinuousPhysics(false)`
3. set the contact listener
4. set the contact filter
5. create the ground body

The listener and filter are supplied by the host, standing in for the
original `new ContactListener` and `new ContactFilter`. Any body created
before `initWorld` makes it throw, because the original would use a NULL
`s_world` there. No retail vehicle creates a body during Load: all level
vehicles are pooled, so the Load scene block and `CreateBody` are skipped.

## SpawnGameObject

`spawnGameObject(index)` runs the original steps in order:

1. `createGameObjectFromMetatype(index)`, the OG-116 wrapper with its WarmUp
   and byte-36 store.
2. `Add(object, object->unknown40)`. Add's own mapping applies.
3. `delete[] name; name = 0`.

A SpawnPoint payload throws before step 2, after its side effect, as in the
wrapper.

## Canonical creators

`RetailCanonicalGameObjectFactory` (a `RetailGameObjectFactory`) implements:

* `createVehicle`: `RetailVehicle(world, s_world, host)` constructs the object
  (`Vehicle(int)` 0x30a955). `RetailVehicle::load` then runs `Vehicle::Load`
  0x30ff41 with `CCarFactory`, over the `CityVehicleDefinition` decoded by the
  existing `readCityVehicleDefinition`. The decoder reads the same record
  bytes that the GOM read (`RetailVehicleRecord::encoded`).
* `createNpc`: `RetailNpc(npcWorld)` (`NPC(int)` 0x2fe3c9), then
  `NPC::Load` 0x2fdcfd with `CGameFactory`. The NPC and Character worlds are
  built on the first call and bound to the manager's world. A second manager
  world rejects.

* **OG-155** `createCheckpoint`, `createShop`, `createPath` and `createItem`:
  `RetailCheckpointObject` / `RetailShopObject` / `RetailPath` / `RetailItem`
  (`retail_level_object_kinds.h`, LEVEL_OBJECT.md "Derived kinds (OG-155)")
  over the kinds world, then the kind's own Load (`Checkpoint::Load` 0x2f7601,
  `Shop::Load` 0x305d81, `Path::Load` 0x300bc5, `Item::Load` 0x2fc6bd). The
  kinds world (the manager's world, `CGameFactory`, the class statics
  `RetailLevelObjectKindsGlobals` and the required `RetailLevelObjectKindsHost`)
  is built on the first call and bound to the manager's world, like the NPC
  worlds. `RetailCanonicalCreatorOwners` gains `kindGlobals` and `kindHost`.

* **OG-156** the five remaining creators. **No creator is left to a derived
  class**; `RetailCanonicalGameObjectFactory` is complete:
  * `createTransformation`: `RetailTransformation` (`Transformation(10)`
    0x3079ed, `Transformation::Load` 0x30785d) over the kinds world. Its
    `GetRight` 0x307809 / `GetFront` 0x30794d no longer throw: they are
    `quaternion::operator*(vector3d)` 0x251d99 (`retailVehicleRotate`) of the
    stored rotation and (-1, +0, +0) / (+0, -1, +0) (LEVEL_OBJECT.md,
    "OG-156").
  * `createSceneCamera`: `RetailSceneCameraObject` (`SceneCamera(7)`
    0x334fa1, `SceneCamera::Load` 0x334fe9) over the kinds world. The Camera
    part is the first base and the returned `shared_ptr<RetailLevelObject>` is
    the upcast Transformation base, the original `complete + 28` that the GOM
    adds and warms. Load composes the OG-126 `RetailSceneCamera::load`.
  * `createRocket`: `RetailRocketObject` (`retail_rocket_object.h`; `Rocket(12)`
    0x32fd91, `Rocket::Load` 0x32fb19), ONE LevelObject owning the OG-143
    `RetailRocket`. Its unported callees are the required
    `RetailRocketObjectHost`; `RetailCanonicalCreatorOwners` gains `explosion`,
    `explosionHost` and `rocketHost`. Rocket(int) reads `PlayerTest::GetPlayer`,
    so a Rocket loaded without a Player is the original NULL owner
    dereference and throws. OG-665: the Rocket follows the lifetime of its
    owner. A call on a destroyed owner throws, and `~Rocket` 0x32fd15 skips
    `Character::onRocketLaunched` for one. The original cannot get there: a
    listed Rocket dies in `GameObjectManager::Clear`, before `delete
    playerTest`, and nothing deletes a Rocket in no list. Natively the manager
    does, after the Player, for a launch that failed before `Add`.
  * `createSpawnPoint`: `RetailSpawnPointSystem::create` (SPAWN_POINT.md,
    "Integration contract"); nothing is returned to the GOM.
  * `createWeapon`: `retailCreateWeaponObject` with CGameFactory and the new
    owner `weaponHost` (WEAPON.md).

  The spawn-point system and the Weapon's `RetailWeaponObjects`
  (`RetailWeaponGameObjects`) are built over the manager, which exists only
  after step 2. The caller binds them with `bindSpawnPoints` /
  `bindWeaponObjects` after the update that ran step 2 and before the one that
  runs step 3 (LoadSpawnPoints). An unbound creator throws; a second, different
  binding throws.

The base LevelObject (tag 0 and every unknown tag) stays the GOM's own
`RetailLevelObject` path from OG-116.

## Changes outside this module (minimal)

* `retail_game_object_manager.*`:
  * `spawnGameObject`;
  * `RetailVehicleRecord::encoded`, the record image copied through the
    stream's own word reads after `Structs::Vehicle::Read`.
* `retail_vehicle.*` (two overrides and one host method):
  * `warmUp` is `Vehicle::WarmUp` 0x30a1c9: `LevelObject::WarmUp`, then
    `SceneNodeManager::manage(s_nodePoolID[type], this, 19)` when pooled.
    Without it, the base empty WarmUp would silently skip the pool
    management that every retail level vehicle reaches.
  * `setupSceneNode` is the pool setup that `manage` reaches. OG-136 forwarded
    it to a host method; since OG-157 it is the native `Vehicle::setupSceneNode`
    0x309a4d (see "OG-157").
  * The only other implementer, `tests/retail_vehicle.cpp`'s Host, gets that
    method and throws "not reached".
* OG-136 changed none of `retail_npc.*`, `retail_character.*` or `retail_level_object.*`.
  OG-145 changes `retail_character.*`, `retail_npc.cpp` and `retail_actor_animation*`
  (see "Pooled NPC animation at step 10").
  SpawnGameObject's name delete uses the existing `friend` access.
* OG-155: `retail_level_object.h` gains the protected `releaseName()` (Item::Load's
  `delete[] name`). `retail_mission_lifecycle.*` and `retail_menu.*` are unchanged;
  `RetailCheckpoint`, `retailCheckpointLoad`, `retailShopUpdate` and
  `retailShopTrigger` are composed as they are.
* OG-156:
  * `retail_weapon_effects.h`: `RetailRocket::load(values)`, one inline store.
    Rocket(int) constructs the RetailRocket (its `loadExplosion`) before
    Rocket::Load copies the six words, so the values can no longer be a
    constructor argument only.
  * `retail_level_object_kinds.*`: `RetailTransformation::getRight` /
    `getFront` and the new `RetailSceneCameraObject`.
  * new `retail_rocket_object.*` (one appended CMake block).
  * `retail_camera.*`, `retail_spawn_point.*` and `retail_weapon_manager.*` are
    unchanged; `RetailSceneCamera::load`, `RetailSpawnPointSystem::create` and
    `retailCreateWeaponObject` are composed as they are.

## Pooled NPC animation at step 10 (OG-145)

Step 10 calls `NPC::init` 0x2fdaad (vtable 0x7c) on every NPC of lists 0..2.
In retail that is 118 pooled NPCs. None of them has its own +164 binding
(only the pool-255 Load tail binds that); their pool nodes were bound by
`NPC::setupSceneNode` into its local AnimationInfo (OG-157). The original body:

1. `Character::init` 0x2f1715: health = max, flags4 &= ~0x10, flags240 = 0.
2. `NPC::SetWeapon(+392)` 0x2fda11: store the type. With no weapon (+308),
   `WeaponManager::createWeapon(0)` (its case 0 is
   `CreateGameObjectFromMetatype(50)`, "Fists"), store it, then
   `AddGameObjectOfType(s_type[weapon byte 36])`.
3. `Character::initPhysic` when flags4 bit 0 or 0x80 (no retail NPC reaches it).
4. vt+0xa0 `Character::setAnimation(getSpecificAnimation(165), 1, true, false, false)`.
5. +312, +196, flags240, +348, +340, +344 = 0, +352 = -1, +356 = 0.

`Character::setAnimation` 0x2f1d91 does not use the object's animator. On an
accepted change it reads `Character::s_timelineController` (GOT+0x4570 =
0x4b7db4) and stores its `getClipStart` / `getClipEnd` / `getClipLength`
(vt+0x20/+0x24/+0x28) into the Character's own clock (+0x80/+0x84/+0x88).
The rest of the selection runs over the Character's own fields (CHARACTER.md,
"OG-145"). That controller is the timeline of the first `bindAnimation`. In the world load
that is the first pooled NPC's `NPC::setupSceneNode` at step 5 (OG-157; OG-145
had attributed it to the Player's `PlayerTest::switchContext` at step 9, whose
binding now finds it already retained).

Native: `RetailCharacterGlobals::animation` names the application
`RetailActorAnimationGlobals`, whose `sharedTimeline()` is
`s_timelineController`. `RetailCharacter::setAnimation` is
`selectRetailActorAnimation` (shared with `RetailActorAnimationBinding::select`)
with `RetailCharacterTimelineIntervals`. No binding is needed. Before any
timeline is retained, an accepted change throws (the original NULL dereference);
the clear path does not. `RetailNpc::init` now also clears +312
(targetingCharacter). The world-load driver itself is unchanged: it runs every
step 0..13 over the retail data and switches state after 34 updates at 101
percent.

## Item / Checkpoint / Shop / Path at steps 5 and 10 (OG-155)

Step 5 now constructs and loads every retail object of these kinds
canonically (92 Items, 359 Checkpoints, 11 Shops, 84 Paths). What the loader
observes:

* Item names are deleted by `Item::Load` (the `object` lines show `name=null`).
* `Item::WarmUp` 0x2fc2b1 manages the Item pool with count 2 (`setup Item n`
  lines, the pool's `setupSceneNode` reaching the required
  `setupItemSceneNode`). Checkpoint, Shop and Path keep the empty
  `LevelObject::WarmUp`, so no `warm` line exists for them on either side.
* Each type-3 Item (52 badges) reads the wanted level
  (`WantedLevelManager::getInstance`, configured 0): `lock()` (flags have
  neither 0x100 nor 2: only +96 = 0), then +96 = +92 - 1.
* Each Shop registers with the MiniMap (`registerForMapTracking(this, false)`,
  icons 45 / 49 / 51), and metatypes 31 / 33 take `s_numShopRental` /
  `s_numShopWeapon` ids.
* At step 10, `itemValue88` is the canonical Item's `itemType` (before OG-155,
  a configured 3 on every Item). Only the 52 badges register for map tracking,
  instead of all 92.

## Evidence (original execution)

**OG-156:** `port/build/reviews/OG-156/stack/og156_world.py` is a separable
mixin `OG156` (installed by `install156()`) stacked on OG-157 as
`World156(OG156, World157)`; `og157_world.py`, `og155_world.py`,
`og145_world.py` and the rest are copied unchanged next to it. A later task
stacks `WorldN(OGN, World156)`. The step-5 lines of the lower layers come
first, then `newStates()`. On top of everything World157 runs, the full
original world-load run executes for real:

* the Transformation ctor 0x3079ed and `Transformation::Load` 0x30785d of
  every retail Transformation (1,529);
* the SceneCamera ctor 0x334fa1 (`Camera()` 0x331cd1, Transformation ctor at
  +28, `SceneCamera::init`) and `SceneCamera::Load` 0x334fe9 of every retail
  SceneCamera (950); the object is identified by its +28 base;
* the SpawnPoint ctor 0x306df1 and `SpawnPoint::Load` 0x306b11 of every retail
  SpawnPoint (3,133), with `resetSpawnTime`, `SetRotation` (the real
  `quaternion::set`), `irr::os::Randomizer::rand` and `add`.
  `CreateAllSpawnInstances` stays the step-5 recording endpoint;
* after step 5, the real `Transformation::GetRight` 0x307809 / `GetFront`
  0x30794d (`quaternion::operator*(vector3d)` 0x251d99) on all 3,025
  Transformation-derived objects (1,529 Transformations, 950 SceneCameras,
  359 Checkpoints, 11 Shops, 92 Items, 84 Paths); 1,764 of them have a
  non-identity result.

The retail level files hold no Rocket (tag 12) and no Weapon (tag 4): the
harness counts 0 creations of each. Added endpoints: `__aeabi_idivmod`
(integer semantics) and an allocating `operator new(MemHint)`; `__aeabi_fsub`
only when no lower layer hooks it (World157 already does).

After the OG-155 `statics` line the trace adds one `kind` line per
Transformation (position, rotation, material / triangle ids) and SceneCamera
(Transformation position / rotation, Camera position, look-at, +0x70 words),
one `axes` line per Transformation-derived object, one `spawn` line per
SpawnPoint in `s_spawnPoints` order (the og117 words: position, rotation,
material, triangle, timer, group), the 19 `spawngroup` lines and the
Randomizer seed. The `warm` lines of Transformation / SceneCamera disappear
on both sides: their WarmUp is the empty `LevelObject::WarmUp`.

The combined run (`stack/og156_original.trace`) wrote 48,846 lines (34
updates, 101 percent; 65 real setups as in OG-157). The native driver, Release
and Debug, matches the projection on **all 30,661 lines** (digest
`0x485628f018538c3d`): OG-157's 24,483 plus the 6,178 OG-156 lines (2,479
Transformation/SceneCamera `kind`, 3,025 `axes`, 3,133 `spawn`, 19
`spawngroup`, one `spawnrandom`, minus the 2,479 former `warm` lines). The
landmark calls (3,547), creations (6,297) and Add calls (3,164) are those of
OG-155/157. `rand` is real Randomizer code, so the 3,133 timers and the final
seed 1390335574 come from the original stream. The digest in
`tests/retail_world_load_original.inc` is regenerated (numbers only).

Six negative controls over the combined trace (`stack/negatives.py`) each
fail at their edited line: one SpawnPoint timer +1 and one GetFront word
changed by one ulp (OG-156), and OG-157's four edits (shadow
`SetMaterialFlag`, CarSounds maximum, NPC shadow `@root`, Item `itemType`)
applied to the same line of the combined trace.

**OG-155:** `port/build/reviews/OG-155/og155_world.py` extends
`og145_world.py` (copied unchanged with `og136_world.py`, `og116_gom.py` and
`og099_*.py`): the REAL Item, Checkpoint, Shop and Path ctor and Load (with the
real Transformation ctor / Load / SetPosition / SetRotation, Checkpoint /
Item SetPosition, `Item::lock` / `unlock`, `LevelObject::setAnimation`,
`irr::core::quaternion::set` 0x2185c9 and `quaternion::normalize` 0x1c8d11)
run for every retail object of these kinds, and the real `Item::WarmUp`. The
soft-float helpers are IEEE endpoints; `sin` / `cos` are the host C library.
Configured: `WantedLevelManager::getInstance` returns +8 = 0. After step 5 it
writes one `kind` line per object (Transformation position and rotation bits,
material / triangle ids, the Checkpoint words, the Shop id and trigger, the
Item words, the Path transform, count and every converted waypoint), the
ordered `minimap` registrations and the class `statics`. The run wrote 41,060
lines (`og155_original.trace`).

Ignored and reproducible: `port/build/reviews/OG-145/`. `og145_world.py`
extends the copied OG-136 harness (`og136_world.py`, `og116_gom.py`,
`og099_*.py`). It executes the original `GSLoading::update` in a loop until
`switchState<GS3DStuff>`. Every step of the original `GS3DStuff::load` runs,
with the real code of the following:

* GOM `Setup`, ctor, `LoadMetatypes` and the GameObjectList ctor;
* `LevelObject::setup`, `loadCityDesc` and `loadCityGameObjects`;
* the WorldDescriptor ctor, Read and dtor, and `World::AddFromDescriptor`;
* GOM `Load`, `LoadSpawnPoints`, `LoadGameObject`, `GetFirst`, `Add` and
  `AddGameObjectOfType`;
* every typed reader, and BufferStream, DataStream and Stream;
* the LevelObject ctor, Load and WarmUp (and, at step 11, `loadHighlights`);
* the real Vehicle ctor, `Vehicle::Load` and `Vehicle::WarmUp`, and the real
  NPC ctor (with the Character ctor), `NPC::Load` and `NPC::WarmUp`;
* **OG-145: the real `NPC::init`, `Character::init`, `NPC::SetWeapon`,
  `Character::getSpecificAnimation`, `Character::setAnimation`
  (`canAnimationBeInterrupted`, `setNextAnimation`), `NPC::getWeapon`,
  `Weapon::getWeaponType` / `isTwoHanded`, and the real
  `CTimelineController::getClipStart` / `getClipEnd` / `getClipLength`.**

The other derived kinds stay OG-116 captures: a real base ctor, a real base
Load and a proxy WarmUp. Every other callee is a recording endpoint. That is
either a symbol entry with a configured return value (constructors receive a
recording vtable and return `this`), or a vtable slot of a recording fake
engine object. Any other PC fails the run. The soft-float helpers
`__aeabi_fcmplt` and `__aeabi_f2iz` that setAnimation can reach are IEEE
endpoints, like the existing `i2f` / `fmul`. A guard rejects a run whose
recording stubs would reach the harness continuation stub (each fake object
takes 128 stubs of a 64 KiB page, so the 118 weapons share one vtable).

Configured endpoint state, stated in the script:

* `PlayerTest(b2World*)` writes its two effects that step 9 reads:
  `objectType = 254` and `s_type[254] = 8` (PlayerTest.cpp).
* `PlayerTest::switchContext` (step 9) performs the effect of its
  `bindAnimation` that step 10 reads: `s_timelineController` = the first
  retained `CTimelineController`. Its library holds 213 records
  `{name, start, end}` with the values that the ORIGINAL getters returned over
  the ORIGINAL-loaded `anim_ingame.bdae` (`OG-082-original-clips.json`). The
  real getters read them.
* `WeaponManager::createWeapon(0)` returns a Weapon of metatype 50 (byte 36)
  with the decoded Fists values `getWeaponType` = 0 (+0x34) and
  `isTwoHanded` = 0 (+0x58 bit 2). It performs `LevelObject::Load`'s
  first-load `s_type[50] = 4` (retail has no loaded Fists object, so the
  entry is -1 before) and its own `AddGameObjectOfType(s_type[50])`. Its
  `setVisible` is not reached, because Fists has no model.
* The one retail Item has `+88 = 3`.
* `isLocked` returns 1, `getPlaylist` returns 3, and `isInCinematic` and
  `GameContinue` return 0.

The native test configures the same values. Its `switchPlayerContext0` runs
the timeline statements of the binding through the existing
`RetailActorAnimationHost` (construct the animator, retain its timeline when
none is retained, detach, release) over `RetailActorAnimationGlobals` loaded
from the retail `anim_ingame.bdae`. The native clip intervals therefore come
from the native decoder, and the original ones from the original getters.

### Comparison projection

The C++ comparator (`project` in the test) applies these rules:

* Each `GS3DStuff::load` prologue (`Application::GetInstance`,
  `getVideoDriver`, `getSceneManager`) is dropped. These are the loader's
  borrowed owners.
* Landmarks of callees that are ported natively are dropped:
  `SceneNodeManager::getInstance` and `setup`, `GSLoading::setGameLoaded` and
  `PhysicAttributes::InitWorld`.
* `add`, `rec` (framing, proven by OG-116), `pool` requests, `base-` markers
  and `deep` calls are dropped. Placement and pools are compared by the final
  list, table and poolsummary lines.
* `manage` and the `warm` lines of the canonical kinds are dropped. Native
  WarmUp is observed through the pool `setup` calls it produces. The oracle
  expands each `manage` into one setup per not-yet-managed node, which is the
  OG-103 pool's rule.
* ResStream names are compared without `./`.
* The World words compared are `+8`, `+0xc` and `+0x10` (unknown8, unknown12
  and flags).
* `ext` calls inside the real ctor/Load to natively ported callees
  (Character/Vehicle virtuals, `@plt` helpers, owner singletons) are dropped.
* **OG-145:** each `init n` entry marker is dropped (NPC::init has no host
  call). Each `ext n WeaponManager::createWeapon` becomes the native
  `weapon 0` line of `RetailNpcHost::createWeapon(0)`. No other line inside
  `NPC::init` reaches an endpoint. The `after-init` type counts and the 118
  `npc` state lines are compared verbatim: animation id, start, end, length,
  cursor and rate bits, the three option bytes, speed multiplier, next
  animation, flags240, health, max health, flags4, weapon type, weapon
  presence, +312, +340, +344, +348, +352 and +356.
* **OG-145:** steps 11..13 and the state switch are now compared line by line
  in the retail run itself. The test host's `loadHighlights` opens the same
  resource, which stands for the original's ResStream of
  `./Highlights.array`. Its two `findOrCreatePool` requests are `pool` lines
  and are dropped.

* **OG-155:** `ext n MiniMap::registerForMapTracking` lines inside Shop::Load
  are dropped; the registrations are compared by the after-load `minimap`
  line against the native `RetailMiniMap` registry. `Application::GetInstance`
  ext lines were already dropped. The canonical kinds have no `warm` line.

### Results

The original run finished `GSLoading` in 34 updates at 101 percent and wrote
40,900 trace lines. These are the 40,781 OG-136 lines, with 118 recorded
`Character::setAnimation` ext lines of the Character ctor removed (that code
now runs for real and the projection dropped them before), 118
`createWeapon` ext lines added inside the real `NPC::init`, and the 119
state lines after step 10 added. The trace includes:

* 6,297 creations: 3,133 SpawnPoints, plus 3,164 Load objects;
* 139 real Vehicle/NPC objects: 21 Vehicles and 118 NPCs, each with its real
  ctor, Load and WarmUp;
* **118 real `NPC::init`, each followed by its state: 103 NPCs at animation
  36 (context 1) and 15 at animation 42 (context 2), each with the original
  interval, rate 1.0 and loop, weapon type 0 (Fists) and `after-init`
  type count 236 for category 4 (two per NPC);**
* 3,164 original Add calls and 12,594 framed records;
* 3,587 landmark calls of the driver.

The native driver (`retail_world_load_test --assets <dir>
og145_original.trace`, Release and Debug) completes GSLoading over the
retail data. It matches the original projection on **all 22,909 lines**, from
the first percent text to `done updates=34 step=17 percent=101`, including:

* every percent text and every step 0..13 landmark, in order;
* every ResStream, in order, with its size;
* all 6,297 creation and typed-record dumps, and the step-5 state;
* the step-9 type counts after the PlayerTest add;
* all of step 10: every `CleanNode`, the Item minimap registration, the 118
  NPC inits and their 118 states;
* steps 11..13 and the state switch.

**OG-155:** over `og155_original.trace` (41,060 lines), the native driver
matches the projection on **all 22,926 lines**, including the 546
Item/Checkpoint/Shop/Path `kind` state lines (every rotation bit pattern and
every Path waypoint), the 11 Shop MiniMap registrations, the class statics
(30 health crates, 10 armor vests, 3 rental and 3 weapon shops), the 52
step-10 badge registrations and the Item pool setups. The digest in
`tests/retail_world_load_original.inc` is regenerated from this trace.

The 48 landmarks of steps 11..13 also match those of the complete synthetic
run. CTest `retail_world_load_assets` replays the FNV-1a digests of both
sequences (`tests/retail_world_load_original.inc`). Negative controls: two
list-2 entries swapped (OG-136), and one NPC clip end changed by 1 ms
(`og145_negative.trace`), both fail the comparison. The synthetic test covers
an unbound NPC that completes the load, and NPC::init before step 9 (the NULL
`s_timelineController` rejects; the clear path does not need it).

## The real PlayerTest constructor at step 9 (OG-158)

Step 9's `createPlayer` is now the canonical Player (PLAYER.md):
`retailWorldLoadCreatePlayer(player, playerWorld, s_world)` constructs `RetailPlayerObject`,
whose constructor ports `PlayerTest::PlayerTest(b2World*)` 0x303701 (objectType 254 and
`s_type[254] = 8` are its own stores). The test host builds its `RetailPlayerWorld` over the
manager's level world and the same Character owners the NPCs use.

Evidence: `port/build/reviews/OG-158/og157/og158_world.py` is one more mixin layer over the
combined OG-156 stack (`og156_world.py` over `og157_world.py` over `og155_world.py` over
`og145_world.py`, copied unmodified from `port/build/reviews/OG-156/stack`):
`World158(OG158, World156)`. `OG158` needs only an OG-145-derived WorldLoad below
it (`install158()`, `playerLine()`; its `ext player` context is not an OG-157 canonical
object context), so later layers stack on it the same way. Step 9 executes the REAL constructor and the real Character ctor it starts with.
Its callees are recorded as `ext player <callee>`:
`Application::GetInstance`, `device.vt+0x24` (getSceneManager), the `PhysicAttributes(int,
b2Body*)` ctor endpoint, `_SetTarget`, `b2World::CreateBody`, `b2Body::CreateShape`,
`SetMassFromShapes`, `SetMass`, `device.vt+0x38` / `timer.vt+0x8` (getRealTime) and
`Factions::init`, then the stack `b2CircleDef` destructor. After step 9 a `player` line dumps
what the constructor wrote: metatype byte, `s_type[254]`, flags4, health, max health,
currentAnimation, flags240, +332, +388, cash, context, and the circle definition and mass it
passed to Box2D (friction, restitution, radius, filter category/mask/group, mass).

Configured endpoint state: the unported `PhysicAttributes(int, b2Body*)` ctor stores its +0
pool index 0 (the constructor's inline `getIndex` reads it for the filter group, index + 1;
the native group is the Player's one-slot height pool index + 1); `CreateBody` returns a
fresh body whose inertia and local centre read 0; the timer returns 123456 (OG-145).

Projection: inside the constructor the Box2D calls and the device getters are dropped (the
native body is the ported `RetailActorPhysics` body; its result is the `player` line), as is
`Application::GetInstance` (an existing rule). The remaining `ext player` lines and the
`player` line are compared verbatim: the native host records `PhysicAttributes` ctor, `_SetTarget`,
`timer.vt+0x8` and `Factions::init` in that order. (OG-170 replaced the `_SetTarget` and
`Factions::init` endpoints by the real functions; see "OG-170".)

WeaponManager `init` / `setPlayer` and `switchContext` stay step-9 landmarks in this
comparison (endpoints on both sides; switchContext keeps its configured
`s_timelineController` effect). Their native ports are `RetailWeaponManager::init` /
`setPlayer` (OG-153) and `RetailPlayerObject::switchContext` (OG-158); their binding is in
PLAYER.md.

## Step-9 target and factions, the context scene preparation and CleanNode (OG-170)

Ported:

| Original | Native |
| --- | --- |
| `PlayerTest::_SetTarget` 0x301261 | `RetailPlayerObject::setPlayerTarget(replacement, changeCamera)` over the existing `setRetailPlayerTarget` (retail_character_target, CHARACTER_TARGET.md) with the common Character target (+264), flags240 and the lock bytes `lockRequested` +353 / `targetLocked` +354 / `lockUpdatePending` +355. Its callees are `RetailPlayerObjectHost::targetWorld()` (a `RetailPlayerTargetHost`): NPC::notifyTargeted 0x2fedad, CameraManager::getInstance 0x332539 (mode +0x10, enterMode 0x3322bd), Character::goToCombatIdle 0x2f2581, Lock::getInstance 0x2fd1cd / setTarget 0x2fd205. Every former `host.setTarget(...)` of the Player (ctor, Stop, Update's target checks, the OG-140 car state machine and the OG-018 controller's `_SetTarget(0, ...)`) now calls it; `RetailPlayerObjectHost::setTargetObject` is removed. |
| `Factions::init` 0x2fbf79 and the five other Factions functions | `RetailFactions` (new retail_factions.h/.cpp): `Factions::s_factions` (.bss zero), `init` stores [0], [3], [4], [5] = 0, [1] = 1, [2] = 2 in that order. `RetailPlayerWorld::factions` is the one application instance; the PlayerTest ctor runs `init` (the `initFactions` host method is removed). An index outside 0..5 (undefined in the original) throws. OG-181: shoot's `Factions::isFactionFriendly` (0x2fc009) reads that table through `RetailCharacterCombatHost::factions()`; consumers and ownership are listed in retail_factions.h. |
| `GS3DStuff::CleanNode` 0x2dc2cd | `retailCleanNode(RetailActorScene *)` / `(RetailActorSceneNode &)` (retail_world_load.h): NULL returns; children first (saved next link); then a node whose `getName()` contains `_PIVOT` and has no child left is `remove()`d. A parentless node is left alone (Irrlicht `remove`), a scene root on the global root is `RetailActorGraph::removeChild`. Removing a node inside an actor scene throws: `RetailActorScene` cannot destroy one of its nodes. No retail scene reaches that case (below). `RetailSessionHost::cleanNode` is now `retailCleanNode` (step 10 no longer goes to the frontier). |
| switchContext's new-scene preparation 0x301b5e..0x301c0a | `RetailPlayerObject::prepareContextScene`: `setRetailActorMaterialFlag(root, 16 / 2 / 4, true)`, `RetailPlayerObjectHost::setContextMaterialFiltering(scene, false, true)` (SetMaterialFiltering 0x2dc4a9), `setRetailActorColor(root, 0xff3f3f3f, Color3)`, white Color0 / Color1, `0xffe5e5e5` Color2, `setContextCulling(scene, 2)` (SetCulling 0x2dc079), `retailCleanNode`. The `prepareContextScene` host method is removed. |

Retail reach. Every step-10 CleanNode over the retail data is `CleanNode(NULL)` (3,164 calls in
the oracle trace; the pooled objects hold no scene at step 10), whose body returns at 0x2dc2d6.
A byte scan of the extracted retail data finds `_PIVOT` in 52 `.bdae` files (buildings, the
`car_*` bodies, checkpoints, guns, `target_*`), but not in `char_pthug.bdae` or
`char_pthug_jail.bdae`, the two scenes switchContext prepares. The `_PIVOT` removal inside an
actor scene is therefore not reached by the world load.

Evidence: `port/build/reviews/OG-170/stack/og170_world.py` is a separable mixin
`OG170` (`install170()`, `targetLine()`) over the copied, unmodified OG-167 stack
(`port/build/reviews/OG-167/stack`), so one combined stack carries the OG-167 and OG-170 mixins:
`World170(OG170, World158)` writes `og170_world_load.trace` and `Session170(OG170, World167)`
writes `og170_session.trace` (the world variant imports neither og159_world.py nor og167_world.py, whose
module-level real-code ranges World158 is not configured for; the test host has no OG-159 /
OG-167 steps). The REAL `_SetTarget` (0x301260..0x301358) and `Factions::init`
(0x2fbf78..0x2fbf94) now execute inside the real PlayerTest ctor. Their callees are recording
endpoints: `ext player _ZN13CameraManager11getInstanceEv`, `_ZN4Lock11getInstanceEv`,
`_ZN4Lock9setTargetEP11LevelObject` replace the old `_SetTarget` line, and the old
`Factions::init` line is gone. Configured: the CameraManager's mode word +0x10 is 0 (the
CameraManager ctor 0x3323d1 stores 0 there at 0x332424); `Lock::getInstance` / `Lock::setTarget`
keep their og099_lifecycle endpoints (its 16-byte Lock object); called from `_SetTarget` they also
write their landmark and the setTarget argument is recorded (every other caller is unchanged);
`NPC::notifyTargeted`, `enterMode` and `goToCombatIdle` fail the run if `_SetTarget` reaches them
(step 11's own `enterMode` landmark is unchanged). After step 9 an `og170` line holds the Player target
(+0x108), the three lock bytes, the Lock::setTarget argument and `s_factions[0..5]`:
`og170 player target=null locks=0,0,0 lock=null factions=0,1,2,0,0,0`. The native test hosts
record the same callees (their `targetWorld`), write the same line, and run `retailCleanNode` after
each step-10 landmark (the session decorator writes the landmark the frontier used to write).

Results (Release and Debug): the regenerated original traces differ from OG-158's / OG-159's only in
these lines (`_SetTarget` and `Factions::init` endpoint lines replaced by the three callee lines,
plus the `og170` line): `og170_world_load.trace` has 48,863 lines (OG-158: 48,861) and
`og170_session.trace` 50,892 (OG-167's `og167_original.trace`: 50,890). The native runs match the
projection on all **30,668 lines** with the test host (digest `0x07e706bddac8cef9`; OG-158:
30,666, `0x4e0121030ecb5fac`) and on all **30,954 lines** with the session (digest
`0xde28574c618b2be0`; OG-167: 30,952, `0x8750f8a874749a89`). The step 11..13 tail digests are unchanged (48 /
`0x4ca6cd1cde6a30b5`, 41 / `0x1df4533a668806d7`). `tests/retail_world_load_original.inc` and
`tests/retail_session_original.inc` carry the new numbers, generated only from these original
traces. Before regenerating, a copy of the OG-159 stack reproduced `og159_original.trace` byte
for byte; the combined stack's world trace is byte-identical to the one first generated over the
OG-159 copy. Four negative controls (`negatives170.py`: one `factions` value and one Lock landmark in the
world trace, one `factions` value and the CameraManager landmark in the session trace) each fail
at their line.

Native checks (`retail_player_object_test`): the ctor's calls and the factions / lock words;
`_SetTarget` with an NPC replacement (notify, enterMode(1, 0.3), goToCombatIdle, Lock), a second
replacement (the previous NPC released), NULL with changeCamera and flags240 mode 1 (enterMode(0)),
NULL while moving (no camera call), NULL in lock-camera mode; every Factions function and the
out-of-range index; switchContext's native material and colour state on the new scene and its
`SetMaterialFiltering(0,1)` / `SetCulling(2)` host calls; CleanNode(NULL), a kept `_PIVOT` node with
a child, case-sensitive matching, and the rejected removal inside an actor scene. The 17 original
PlayerTest cases still match (880 projected lines): none of them reaches `_SetTarget`.

### Limitations (OG-170)

* `GS3DStuff::SetMaterialFiltering` and `SetCulling` stay host methods (texture-layer filter
  bytes and `setAutomaticCulling` are not modelled by `RetailActorScene` / `RetailMaterialState`).
* `bindBodyUserData` (Box2DUserInfo over `FindAMesh`) stays a host method.
* No native Lock (billboard) or NPC::notifyTargeted owner exists; `targetWorld` names them.
* CleanNode's removal of a `_PIVOT` leaf inside an actor scene throws (no retail world-load scene
  reaches it).
* The oracle exercises only `_SetTarget(0, false)` (the ctor call); the replacement paths are
  checked natively against the disassembly (0x301298..0x301300) and the existing
  `setRetailPlayerTarget` tests.

## Production integration task specification (OG-145; not done here)

city_view.cpp and vulkan.cpp belong to another worker. This section is the
task to hand over. Its acceptance test is that a production build reaches
`RetailLoadingState::update() == true` over the retail data, with no host
method that throws or is stubbed.

### 1. Ownership

One application-level `RetailWorldSession`, constructed before the GSLoading
state. It holds the following, in declaration order (destroyed in reverse):

1. the shared `RetailActorGraph`, the `RetailScenePoolManager` (with the
   device timer) and the `RetailLevelObjectTables`;
2. **`RetailActorAnimationGlobals` (anim_ingame catalogue, full library and
   `s_timelineController`), loaded once from the resources. It must outlive
   every Character and binding.** The session's `RetailCharacterGlobals`
   points `animation` at it.
3. `RetailPhysicAttributesWorld`, which replaces the current
   city_view/test-built `b2World`s, and the `RetailContactFilter` and
   `RetailContactListener` (retail_contacts) bound to it;
4. the CGameFactory and CCarFactory implementations over the existing
   CityAssets/DefaultFactory scene construction (`RetailLevelObjectFactory`);
5. the canonical NPC/Character owners (`RetailCharacterGlobals`, a
   `RetailCharacterHost`, the `RetailRandom48` stream, `RetailWeaponAmmo`,
   `RetailNpcGlobals`, a `RetailNpcHost`) and the vehicle host;
6. a `RetailCanonicalGameObjectFactory` (OG-156: complete, no subclass needed)
   with the Weapon / explosion / Rocket owners, and, bound after step 2, the
   `RetailSpawnPointSystem` (with the application's one
   `RetailIrrlichtRandomizer` and the world `CityNavigation`) and the
   `RetailWeaponGameObjects` over the manager.
7. `RetailWorldLoader` and `RetailLoadingState`.

The manager is owned by the loader. Its objects borrow the catalogue that the
loader keeps.

### 2. Frame loop (vulkan.cpp)

While loading, call `RetailLoadingState::update` once per frame (one step per
GSLoading update, as in the original). Draw the existing loading splash with
`percent()` (the original GSLoading::draw frame is `percent / 5 + 2`). When
the call returns true, enter the existing gameplay state. Exceptions are
fatal load errors. Do not catch and skip them.

### 3. Host bindings, step by step

* Step 0/1: the performance-profile loader, the material renderer and the
  device clock. `realTime` must be the same integer millisecond clock that
  `RetailWorldUpdate` uses (WORLD_UPDATE.md).
* Step 3 `loadCityVisual` and step 4 `buildCity`: the
  `retailVisibilityCityWorld` / `RetailVisibilityOctTree` construction from
  VISIBILITY.md, over the descriptor's `scenePath`. The renderer keeps the
  CityAssets district scenes. `_low.bdae` (`unknown12`) is not loaded, as in
  the original.
* Step 5 `createAllSpawnInstances`: `createAllSpawnInstances()` of the
  `RetailSpawnPointSystem` bound to the creators (OG-117, over
  `createGameObjectFromMetatype`); it replaces `CitySpawnScheduler`. The test
  host keeps it a landmark, like the oracle endpoint.
* Step 6: `createNeighborTris` / `loadArrays` are the existing
  `RetailHeightController` / navigation (`city_assets` CityNavigation)
  construction. `contactListener` / `contactFilter` are the session's
  retail_contacts objects.
* Step 9: the Player construction, which must perform PlayerTest's
  `objectType = 254` and `s_type[254] = 8` (OG-158: `retailWorldLoadCreatePlayer`, the real
  constructor; `initWeaponManager` = `RetailWeaponManager::init`, `setWeaponManagerPlayer` =
  `setPlayer(player)`, `switchPlayerContext0` = `player->switchContext(0, false)`, PLAYER.md). **`switchPlayerContext0` must
  bind the Player through `RetailActorAnimationBinding` over a
  `RetailActorAnimationHost(playerScene, graph, animationGlobals)` (the
  `char_pthug.bdae` actor, root `Bip01-node`). That first binding retains
  `s_timelineController`. Step 10 throws if it has not happened.**
* Step 10 (the OG-145 boundary, now native):
  * `RetailNpcHost::createWeapon(0)` is `WeaponManager::createWeapon(0)`:
    `createGameObjectFromMetatype(50)` (Fists), hide its scene when it has
    one, `addGameObjectOfType(s_type[50])`, and return the `RetailWeapon`
    of that object. Its `LevelObject::Load` performs the first-load
    `s_type[50]` write that SetWeapon reads next. `weaponCategory` returns
    `s_type[weapon metatype]`.
  * `RetailNpcHost::initPhysic` is `Character::initPhysic` (reached only by
    NPCs with flags4 bit 0 or 0x80; none in retail).
  * `RetailCharacterHost::inCinematic` is `ScriptManager::isInCinematic`.
  * `itemValue88`, `registerForMapTracking`, `addWeapon` and `cleanNode` are
    the Item field, the MiniMap, WeaponManager::addWeapon and
    GS3DStuff::CleanNode (`retailCleanNode`, OG-170; the session binds it).
* Steps 7, 8 and 11..13 go to their existing or future owners: sky box, sun
  glow, ScriptManager (missions, `GameContinue`, `loadScript`),
  `LevelObject::loadHighlights` (opens `./Highlights.array`, pools
  `target_thug.bdae` / `target_car.bdae` with minimum 6),
  `loadBloodObjects`, HUD/minimap, sound and controls.

### 4. Remove duplicates after integration

city_view's direct `CityDistrict::objects` decoding for vehicles, spawn
points and scripts becomes reads of the manager's objects. The tests' private
`b2World` constructions are replaced by `RetailPhysicAttributesWorld`. Any
second anim_ingame catalogue or timeline in city_view is replaced by the
session's `RetailActorAnimationGlobals`.

### 5. Acceptance

* A production run over the retail data ends `GSLoading` after 34 updates
  at 101 percent.
* After step 10, each of the 118 NPCs holds the state the comparison proves
  (animation 36 or 42 with its original interval, Fists weapon), and the
  category-4 count is 236.
* `retail_world_load_assets` stays green. A production host trace recorded
  in the same format matches the projection above.

## Remaining host methods for production (OG-156; OG-151 / OG-159)

No creator remains: every `RetailGameObjectFactory` method is implemented by
`RetailCanonicalGameObjectFactory`. What a production world load still has to
supply are host methods. They fall into two groups. Each name is the method of
`RetailWorldLoadHost` / `RetailLoadingHost` (or of a creator-owner host) whose
original callee it stands for.

**A. The callee has a native port; production only binds it.**

| Host method | Native component to call |
| --- | --- |
| `createAllSpawnInstances` (step 5) | `RetailSpawnPointSystem::createAllSpawnInstances` (OG-117), the system bound to the creators |
| `setCameraFarValue` (5) | `RetailCameraNode::farValue` of the application `RetailCameraManager` (OG-126) |
| `contactListener`, `contactFilter` (6) | `retail_contacts` listener / filter |
| `createNeighborTris`, `loadArrays` (6) | `RetailHeightController` construction, `CityNavigation` (city_assets) |
| `loadCityVisual` (3), `buildCity` (4) | `retailVisibilityCityWorld` / `RetailVisibilityOctTree` (VISIBILITY.md) |
| `createSkyBox` (7), `createSunGlow` (8) | `retail_sky.h` sky box and `RetailSunGlow` (SKY.md) |
| `initWeaponManager`, `setWeaponManagerPlayer` (9), `addWeapon` (10) | `RetailWeaponManager::init` / `setPlayer` / `addWeapon` (WEAPON.md) |
| `hasMinimap`, `registerForMapTracking` (10) | the HUD's `RetailMiniMap` (`registerForMapTracking`) |
| `itemValue88` (10) | `RetailItem::itemType()` of the canonical Item (OG-155) |
| `loadScript` (11), `inCinematic` (13) | `RetailScriptVm` (`loadScript`, `isInCinematic`; SCRIPT_VM.md) |
| `cameraEnterPlayerMode` (11), `setCameraTouchScreenInputs` (13) | `RetailCameraManager::enterMode(0, player, 0, 0)` / `setTouchScreenInputs`; both are `RetailSessionHost`'s (OG-159 / OG-173: `RetailPlayerCameraHost::enterPlayerMode`) |
| `createTrailManager` (12) | `RetailTrailManager::init(4, 60, 0, 600, 25, 0.15)` (retail_trail.h) |
| `createBulletManager` (12) | `RetailBulletTraceManager` (OG-143 state; its scene node is the renderer's) |
| `setLoadingText` (GSLoading) | the menu runtime's `MenuManager::setText(8, ...)` (retail_menu.h) |
| Vehicle / NPC / kinds host methods reached by Load (since OG-157 the scene / animator / texture boundaries of the native setupSceneNode, bindAnimation, loadExplosion and Init*Sounds; NPC `createWeapon` / `weaponCategory`; kinds `wantedLevel`, `minimap`, `setupItemSceneNode`) | as specified in VEHICLE.md / NPC.md ("OG-157"), LEVEL_OBJECT.md and "Host bindings" above; `createWeapon(0)` is `RetailWeaponManager::createWeapon` |

**B. The callee itself is not ported.**

* Step 0: none. (`loadPerformanceProfile` is ported since OG-167: "Performance profile (OG-167)";
  `addMaterialRenderer` is ported since OG-168, MATERIAL_RENDERERS.md.)
* Step 1: `setDriverOption`, `realTime` (device timer), `setTargetFrameRate`
  (Application +88).
* Step 6: `allocateVisibilityArrays` (the five `newPointerArray` allocations).
* Step 9: `createPlayer` (`PlayerTest(b2World*)`, OG-158),
  `followPlayerOnMinimap` (`MiniMap::setFollowedObject`), `switchPlayerContext0`
  (`PlayerTest::switchContext`, OG-158; the Player animation binding).
* Step 10: `cleanNode` is `retailCleanNode` in the session (OG-170).
* Steps 7, 8 and 11..13: **OG-159** `RetailSessionHost` (retail_session.h) owns
  every method of these steps except the three below; see "Session host
  (OG-159)". Still without a native owner (the session binds them to its
  frontier host, unstubbed):
  * `mainMenuGameContinue` (`Menus::MainMenu::GameContinue`: the MainMenu
    +0x68 byte; no native MainMenu state);
  * `setScriptPlayer` (`ScriptManager::s_playerTest = GS3DStuff::playerTest`:
    a store of the OG-158 Player pointer into an unported ScriptManager
    static);
  * `cameraEnterPlayerMode` (`CameraManager::enterMode(0, player, 0, 0)`):
    native since OG-173, `RetailSessionHost::cameraEnterPlayerMode` runs
    `RetailCameraManager::enterMode` with `RetailPlayerCameraHost` over
    `GS3DStuff::playerTest` (CAMERA.md "OG-173"). It needs the Player's step-9
    context scene (`switchPlayerContext0` must run the real
    `RetailPlayerObject::switchContext`).
* GSLoading: `clearTouchScreen` (`TouchScreenBase::clear`), `enterGame`
  (`switchState<GS3DStuff>`).
* The new OG-156 owner hosts are not reached by the retail world load (no
  level file holds a Weapon or a Rocket, and SpawnPoint::Load calls no host):
  `RetailRocketObjectHost` (`PlayerTest::GetPlayer`, `new PhysicAttributes`,
  the gun-dummy attach, `SetPhysicInfo`, and the flight scene / physics /
  sound callees), `RetailExplosionHost`, `RetailWeaponHost` and
  `RetailSpawnPointHost`. They are needed once gameplay runs.

## Limitations (not claimed)

* Unported callees are host methods. Their own behaviour (scene build, sky,
  player, scripts, highlights, sound, WeaponManager) is not ported or
  claimed. Only their call order and the configured effects stated above
  are compared.
* The Player's `bindAnimation` is not executed in the oracle. Its
  `s_timelineController` effect is configured from original getter output
  (OG-082). Natively only the timeline statements of the binding run, over a
  fixture actor; the Player actor binding is unported.
* `WeaponManager::createWeapon` is an endpoint on both sides. The real
  Fists `Weapon` ctor/Load is not executed. Its returned fields are the
  decoded Fists record values.
* Since OG-157 `Vehicle::setupSceneNode`, the Vehicle Load sound/explosion tail
  and the NPC pool-255 tail are native (see "OG-157" for what stays a host call). The derived Load *fields* of Vehicle (OG-108)
  and NPC (OG-112) are covered by those tasks' fixtures. Here they run
  natively, and their object, list, pool and host-call effects are compared.
* Only the NPC::init words listed in the projection are compared. +196
  (lastHitVehicle) is a native weak pointer that is reset, not dumped.
* No production caller constructs the loader yet (see the specification
  above).
* OG-156: no retail level object is a Rocket or a Weapon, so `createRocket`
  and `createWeapon` are not compared with original execution here. Weapon
  Load is the WEAPON.md-verified `retailCreateWeaponObject`; `Rocket::Load`'s
  owner / weapon / gun-dummy branch is ported from the disassembly and only
  checked synthetically (no Player owner rejects; a non-projectile owner weapon
  is dropped). SceneCamera destructors and the Rocket destructor path are not
  executed. In SpawnPoint::Load the `quaternion::set` sin/cos and the float
  helpers are the same IEEE / host-libm endpoints as in OG-117 / OG-155
  (`Randomizer::rand` is real).
* OG-155: `sin` / `cos` inside the original `quaternion::set` are host C
  library endpoints in the oracle, as in the native `retailSceneEulerQuaternion`;
  the Android libm results are not claimed. The wanted level at step 5 is a
  configured 0.

## Vehicle and NPC scene setup at world load (OG-157)

`Vehicle::setupSceneNode` 0x309a4d, `NPC::setupSceneNode` 0x2fd8bd, the NPC
pool-255 Load tail, `Vehicle::loadExplosion` 0x309045 and the CarSounds Init
binding are native (VEHICLE.md and NPC.md, "OG-157"). Only the vehicle/NPC
creator hooks of this module are unchanged; the test hosts changed.

### Original execution

`port/build/reviews/OG-157/og157_world.py` imports the unmodified OG-155 oracle
(`og155_world.py`, itself over `og145_world.py`). Its additions are a separable
mixin (`OG157`, installed by `install157`) and apply only inside Vehicle/NPC
contexts. The OG-155 kinds keep their endpoint lines, and the Item pool setups
keep the setup-line-only rule. In addition to the OG-145 and OG-155 code, it
runs the real
`Vehicle::setupSceneNode`, `NPC::setupSceneNode`, `Character::bindAnimation`,
`Vehicle::loadExplosion`, the four `Vehicle::Init*Sounds`, the CarSounds ctor,
`CarSounds::Init` and its helpers (VEHICLE.md, "OG-157"). Its
`SceneNodeManager::manage` endpoint keeps the OG-103 rule of the OG-136
oracle (one setup per not-yet-managed node) and now calls the owner's real
vtable slot 0x08 with a fresh recording scene and a zeroed parameter array.

Endpoints inside a Vehicle/NPC context are recorded as one canonical
`ext <ordinal> <operation> <labels>` line each: `constructAnimator`, the animator
slots `getTimelineCtrl` (vt+0x44), `setTimelineCtrl` (vt+0x3c) and `onBind`
(vt+0x28), `drop`, `getSceneNodeFromUID`, the node's `addAnimator` (vt+0x7c),
the first child's `setRenderingLayer` (vt+0xec), `SetColor`, `SetMaterialFlag`,
`FindAMesh`, `getTexture` (driver vt+0x54) and the root's `addChild` (vt+0x6c).
Owner lookups are silent; any other endpoint keeps its OG-145 line, which the
native side would not produce.

Configured endpoint state:

* `getSceneNodeFromUID` resolves every UID that the setups look up, per
  (scene, uid). A byte scan of the retail data finds every one of the eleven
  vehicle UIDs in each of the 21 `car_*.bdae` body models and the four NPC UIDs in
  the `char_*.bdae` models. The native test scene fixture carries exactly these
  nodes.
* The CRootSceneNode record (node - 100 + 0x28, word +8) is the `record` object.
* `constructAnimator` returns a fresh animator (reference count 1). For
  `./anim_ingame.bdae`, `getTimelineCtrl` is the OG-145 CTimelineController with
  the 213 original clip records; for `./anim_car_explode.bdae`, a non-NULL
  timeline object.
* `PlayerTest::switchContext` sets `s_timelineController` only while it is still
  NULL, which is bindAnimation's own rule. The first NPC setup at step 5 has
  already retained it, so the step-10 NPC states are unchanged.

### Native side and projection

The native test hosts implement the new host methods. `sceneOperations` and
`animationScene` return the existing `RetailActorAnimationHost` over the
genuine scene owner, wrapped by a decorator. The decorator records each
operation as the same canonical line and then performs it. The host's
`constructAnimator`, `animatorTimeline` and `texture` record their lines. The
door animator's `onBind` stands for the node's `addAnimator`, because native
`addAnimator` calls it. The `setup <kind> <n> pool=<p> count=<19|6>` marker is
written by the first host call of each setup. Native setups reject any count
below 19 or 6, so the marker writes WarmUp's constant count.

Three things are compared as state rather than as calls:

* `drop` and `addChild root`. After step 5, one `params` line per managed pool
  node lists its labelled words. These cover the animator reference counts
  (`#1` for the door animators) and `@root` on a shadow that is now a child of
  the global root.
* NPC word 0. The original stores the AnimationInfo animator; the native
  stores the pooled AnimationInfo binding (`RetailNpcPooledAnimation`). The
  projection renames that label to `info`.
* The Vehicle::Load tail. After each Vehicle::Load, a `sound` line holds the
  Vehicle sound words (+428..+488, soundMaximumRpm +436, gear +368) and the
  CarSounds words that Init writes. Those are: maximum, RPM, load, previous
  load, margin, gears, filter state and coefficient bits, both banks (ids,
  reference/lower/upper RPMs, channels, gain, fade remaining/state, active),
  rumble, startup, clutch and turbo enables, sound mode and the enabled flag.

### Results

The combined original run takes 34 updates and writes 42,668 lines. These
include 65 real Vehicle/NPC setups (34 Vehicle and 31 NPC), 21 real
Vehicle::Load tails and OG-155's 546 Item/Checkpoint/Shop/Path states. The native
retail run (`retail_world_load_test --assets <dir> og157_original.trace`, in
Release and Debug) matches the projection on all **24,483 lines** (digest
`0xd622b6525443014e`; OG-155 alone was 22,926). That covers
the 65 setups with their canonical lines and parameter words, the 21 sound
states, and everything that OG-145 compared. CTest `retail_world_load_assets`
replays the new FNV-1a digest (`tests/retail_world_load_original.inc`, numbers
only).

Four negative controls each fail at the edited line:

* one shadow `SetMaterialFlag 4` value flipped (`og157_negative_flag.trace`);
* one CarSounds maximum changed (`og157_negative_sound.trace`);
* one NPC shadow `@root` removed (`og157_negative_params.trace`);
* one OG-155 Item `itemType` changed (`og157_negative_kind.trace`).

The synthetic run covers the pool-255 Load tail (the first, retaining
bindAnimation) and the pooled Vehicle setup. It also covers the NULL
`s_timelineController` rejection, now reached after
`cleanTimelineController`.

### Limitations (OG-157)

* The native scenes in this test are the fixture, not the retail
  `car_*`/`char_*` scenes. Retail UID presence is established only by the byte
  scan above. CarFactory composition and retail scene content are not exercised
  here.
* `constructAnimator` (the Collada animator database), `getTimelineCtrl`,
  `getTexture` and the root record stay host methods on both sides. They are
  compared by call and argument only. Since OG-169, `constructAnimator`,
  `getTimelineCtrl` and the root record have native owners for a production host
  (see "OG-169"); the rig keeps its recording host.
* `grabSceneNode` (Vehicle 0x310499, NPC 0x2fd949), which copies the parameter
  words into the object, is unported.

## Session host (OG-159)

`retail_session.h/.cpp` adds `RetailSessionHost`, a `RetailWorldLoadHost` that
runs steps 7, 8 and 11..13 on the ported owners. Since OG-167 it also owns step 0's
`loadPerformanceProfile`, and since OG-168 step 0's `addMaterialRenderer`. Every other host method is
bound to its `frontier` host (steps 0..6, 9 and 10, including OG-158's Player
bindings, which the session does not reimplement). The callees inside the
owned steps that belong to the renderer or to unported owners are the required
`RetailSessionBoundary` methods. No host method is stubbed or throws.
`retail_world_resources.h/.cpp` ports the two loaders that had no native owner.

| Step | Original | Session owner |
| ---: | --- | --- |
| 0 | `GS3DStuff::loadPerformanceProfile` 0x2db549 (OG-167) | `retailLoadPerformanceProfile` over the session's `RetailPerformanceProfileState` (`s_perfConfig` 0) |
| 7 | `setOption(16, false)`, `getTexture`, `CustomSkyBoxSceneNode` ctor 0x2f96e9, `skyBoxTexture`, `setOption(16, true)`, root `addChild`, `setRotation`, `drop` | `RetailSkyBox` (retail_sky); the scene statements are `attachSkyBox` |
| 8 | `addBillboardSceneNode`, glow texture / type 13 / four flags, `setSize(2048)`, `normalize(sun) * 1000`, layer -1, visible, camera `addChild` | `retailCreateSunGlow`; `addSunGlowBillboard` / `attachSunGlow` |
| 11 | `ScriptManager::debugOn = false` | the session's ScriptManager field |
| 11 | `loadMissions` 0x33e91d: `new Race` 0x3387c9, `new Mission` 0x3360c1, `Mission::load` 0x335e61 | `RetailRace` (the ctor's words), `RetailMission::load(loadCityMissions)` |
| 11 | `loadScript` 0x33ef8d: scripts, `+0x5c` = 0, per script the opcode-4 `setState(State2, AnyContext)` and `addScript`, `loadGame(!continuing)` | `RetailScriptExecution` over `loadCityScriptProgram`, its `unlock(id, -1, context)`; `loadGame` is a boundary call |
| 11 | `LevelObject::loadHighlights` 0x316a85 | `retailLoadHighlights` (new): two `findOrCreatePool(name, 6, CGameFactory)`, the icon words |
| 11 | `Character::loadBloodObjects` 0x2f18b5 | `retailLoadBloodObjects` (new): `b_isBloodOn`, two pools of minimum 8 into `s_bloodpuddle` / `s_bloodsplash` |
| 12 | `new BulletTraceManager` 0x2f0d1d, root `addChild`, `drop` | `RetailBulletTraceManager`; its material and eight `./beretta_flash.bdae` impact scenes are `createBulletImpacts` |
| 12 | `new TrailMgr` 0x348f95, `Init(4, 60, 0, 600, 25, 0.15)` | `RetailTrailManager` + OG-161's `retailLoadGs3dTrailManager`; each Trail's `CreateMeshSceneNode` is `createTrailMesh` |
| 12 | `setFog(SColor(255, 255, 218, 160), true, w4 - 13000, w4 + 10000, 1e-5, false, false)`; `setOrientation3D(0)`, `setOrthoOrientation(0)` | `retailSessionFog(w4)` over the session's `s_phonePerformanceProfile` +4 (OG-167); `applyFog`, `applyOrientation(0, 0)` |
| 12 | `WantedLevelManager::getInstance` 0x2dba05 | `RetailWantedState`; the first `getInstance` (Item::Load at step 5 in retail) runs `construct`: `attach(22, 16, 19)` on the session's `RetailEventManager` |
| 13 | `SoundManager::allocBuffers` 0x353051 | the loop over `RetailAudio`'s classified table; a preload (`mem_`) entry would be `decodePreloadSound` (none in retail) |
| 13 | `isInCinematic` 0x33d04d, `setTouchScreenInputs` 0x331de5, `SetDrawAll` 0x2d3c95 | ScriptManager +0x10, `RetailCameraManager::setTouchScreenInputs`, Application +0x68 |
| 13 | `CControlManager::init` / `isLocked` / `unlock` | `RetailControlManager` (constructed with the session: CControlManager's application-start ctor) |
| 13 | `MenuManager::getPlaylist` 0x2e3ef1 | `Widgets::Volumes::s_playlist` (.data -2); `initIPod` / `useIPodRadio` / `setPlaylist` are the Android `bx lr` bodies |

### Host methods that still have no owner

* `cameraEnterPlayerMode` (`CameraManager::enterMode(0, player, 0, 0)`) has an
  owner since OG-173: the session's `RetailPlayerCameraHost` (CAMERA.md
  "OG-173"). The session test rig's Player has no context scene (its
  `switchPlayerContext0` runs only the binding's timeline statements), so there the
  native enterMode stops at `LevelObject::GetPosition`'s scene read, and the rig
  checks exactly that; `retail_player_camera_test` runs it over a Player with its
  context scene against original execution. OG-151 moved `mainMenuGameContinue`
  (`Menus::MainMenu::GameContinue`, the MainMenu +0x68 byte, now
  `RetailMainMenuState`) and `setScriptPlayer` (`ScriptManager::s_playerTest`)
  into the session.
* Boundary calls without a port: (OG-171: `ScriptManager::loadGame` and `resetGame` are
  ported and run in the session; their world callees are `RetailSessionBoundary::scriptGameWorld`
  and `missionHost`), `SoundManager::_getSoundData`, and
  the renderer statements (textures, scene insertion, trail mesh nodes, bullet
  impact scenes, fog, orientation) plus the WantedLevelManager's HUD / menu /
  Player / achievement callees.

### Original execution

`port/build/reviews/OG-159/og159_world.py` is a separable mixin `OG159`
(`install159()`), stacked as `World159(OG159, World158)` over the copied, unmodified
OG-158 (`og158_world.py`), OG-156 (`og156_world.py` of `OG-156/stack`), OG-157,
OG-155 and OG-145 layers. In addition to everything World158 runs, the whole of
ScriptManager.cpp, Script.cpp, Mission.cpp, Race.cpp, AnimObject.cpp,
EventManager.cpp, TrailMgr.cpp, Trail.cpp, WantedLevelManager.cpp,
SoundManager.cpp, CControlManager.cpp, the three control handler files,
CustomSkyBoxSceneNode.cpp and BulletTraceManager.cpp runs for real, plus
`Character::loadBloodObjects`, `MenuManager::getPlaylist`,
`MainMenu::GameContinue`, `CameraManager::setTouchScreenInputs`,
`Application::SetDrawAll`, `vector3d::normalize`, the `SMaterial` ctor /
copy / assignment / `setFlag`, and the `ISceneNode` ctor / `setMaterialTexture` /
`setMaterialType` / `setMaterialFlag` / `setAutomaticCulling` on the sky and
bullet nodes (recording endpoints on any other node). The calls GS3DStuff::load
makes directly keep their OG-145 `call` landmarks (an entry hook writes the
landmark, then the real body runs).

Configured endpoint state (stated in the script, mirrored natively):

* Application start: the real `EventManager` ctor (Application +0x38), the real
  `CControlManager` ctor (+0x48) and the real `SoundManager::getInstance` over
  the retail `Res.array` (FileManager endpoints, the OG-129 rule; the pool,
  decoder and RadioStationController ctors are endpoints).
* `__cxa_guard_acquire` / `release` / `__aeabi_atexit`, `memcpy`, `strcmp`,
  `strncmp` and `strrchr` have their libc / ABI semantics.
* `PlayerTest::GetPlayer` returns the real OG-158 Player (its ctor wrote the
  +428 context word that `Script::setState` reads).
* `MenuManager::getState("MainMenu")` returns a MainMenu whose `GameContinue`
  byte is 0 (a New Game load).
* `ScriptManager::loadGame`, `Trail::CreateMeshSceneNode`,
  `SoundManager::_getSoundData` and `CColladaDatabase::constructScene(path,
  bool, factory)` are recording endpoints (their arguments are `x159` lines).
* The step-4 sun node's `getPosition` returns the retail `santa_monica.bdae`
  `sun_dummy-node` translation (bits c789fc80 c7ad9fe6 45e0e400); the native
  test decodes the same node and checks the bits.

What the original then does differs from the OG-145 configuration in two
places: `CControlManager::isLocked` is 0 after its ctor, so `unlock` is not
called, and `s_playlist` is its .data -2, so the iPod branch is not taken.

### Comparison

`tests/retail_world_load.cpp` built with `RETAIL_WORLD_LOAD_SESSION` is
`retail_session_test` (CTest `retail_session`, `retail_session_assets`). Its rig
loads through a decorator that writes each GS3DStuff::load landmark and calls
the session, whose frontier is the existing test host. After the boot and
after steps 7, 8 and 11..13 both sides write the same state lines: the boot
EventManager / CControlManager / SoundManager words; the sky box, indices,
band colors, material, texture fields and 46 vertices; the glow arguments;
the Mission fields and its 66 records; the Race words; the 106 scripts (state,
context, mission id, index and every loaded opcode); the highlight pools and
icons; the blood pools; the 4 trails and the trail manager; the
BulletTraceManager vertices; the WantedLevelManager words; the ScriptManager,
Application, camera and playlist words; the control manager; the sound table;
and, after `EventManager::refresh` (the original's own), the seven listener
groups (7, 8, 13, 0 for the on-foot handler; 22, 16, 19 for the wanted level).

Projection additions: the colour word of sky vertices 44 and 45 is not
compared (the ctor writes vertices 0..43; `S3DVertex()` leaves those `SColor`s
uninitialized). The native script framing (`loadCityScriptProgram`) also
validates `ScriptChapterStartup.array`, a read the original loadScript does not
make; it is written as one `nativeread` line, counted and excluded.

Results: the combined original run (`og159_original.trace`) takes 34 updates
and writes 50,888 lines. The native session run matches the projection on all
**30,950 lines** (digest `0x8a37d611ccf50899`; tail 41 landmarks,
`0x1df4533a668806d7`, `tests/retail_session_original.inc`), in Release and Debug.
That is OG-158's 30,666 lines with steps 7, 8 and 11..13 now compared as state
(+289 state and argument lines, +2 ResStreams, -7 landmarks of the `unlock` and
iPod calls the original does not make). `retail_world_load_assets` still checks
OG-158's digest with the test host. Ten negative controls
(`negatives.py`: OG-158's seven carried to the same line, plus one sky band
colour, one script opcode and one EventManager group id) each fail at their line.

### Limitations (OG-159)

* The sun billboard inside the sky ctor and the glow billboard are recording
  objects in the oracle; their state is compared by argument only (SKY.md has
  the OG-132 billboard comparison). The glow's four `setMaterialFlag` calls are
  compared as landmarks, not by argument.
* `loadGame` / `resetGame` (until OG-171, below), the SoundManager pools, the trail mesh nodes and
  the bullet impact scenes are endpoints on both sides.
* The WantedLevelManager receiver rejects events (their producers carrying the
  EvPlayer / EvNPC fields are not ported); none is raised during the load.
* The session's `RetailControlManager` needs the Win32 `TouchScreenBase`. Since OG-151,
  `retail_session.cpp` is part of the `opengangstar_session` library, which gangstar-wch links;
  see "Production integration (OG-151)". No production caller constructs the session yet.

## Performance profile (OG-167)

`retail_performance_profile.h/.cpp` ports step 0's `GS3DStuff::loadPerformanceProfile`
0x2db549 (with `Structs::PhonePerformanceProfile::Read` 0x2db525) and the selector
`GS3DStuff::setPerformanceType` 0x2dbde5. `RetailSessionHost` owns step 0's
`loadPerformanceProfile` (no longer a frontier call) and keeps the GS3DStuff statics
`s_perfConfig` (0x4b69e0) and `s_phonePerformanceProfile` (0x4b69e4) as a
`RetailPerformanceProfileState`. Step 12's `setFog` reads its +4 word; the boundary method
`performanceProfileWord4` is removed.

Original behaviour (disassembly):

* `loadPerformanceProfile(path)`: `ResStream(path, 1)`, `DataStream(stream, BigEndian)`;
  `ReadInt` (record count, never compared); `s_perfConfig` times `Skip(ReadInt())`
  (`DataStream::Skip` 0x34e809 is `Seek(n, current)`); `ReadInt` (the selected record's size,
  unused); `Read`: `+0 = ReadInt`, `+4 = ReadInt`, `+8 = ReadAndAllocateString`; if the
  suffix's first byte is 0 it is `delete[]`d and `+8 = NULL`; then `Stream::Close`,
  `BufferStream::Close`, `~DataStream`, `~ResStream`.
* `setPerformanceType(type)` over `./PhonePerformanceSelector.array`: `s_perfConfig = 0`; for
  each group (`ReadInt` count) and each of its names (`ReadInt` count, `ReadAndAllocateString`),
  `strcmp(type, name) == 0` sets `s_perfConfig` to the group index and ends the search.
* Readers of the profile: only `GS3DStuff::load` step 12 (`+4`: fog start `w4 - 13000`, end
  `w4 + 10000`). `getTextureNameSuffix` 0x2dad31 returns `+8` but nothing calls it; `+0` has no
  reader.

**Which profile is selected, and why the PC build uses record 0.** `setPerformanceType` is the
only writer of `s_perfConfig` besides its .bss 0, and nothing in the Android binary reaches it:
no `bl` targets 0x2dbde4, and no GOT or data word holds 0x2dbde5 (only the `.symtab` entry). Its
selector file is an iOS device-model table: group 0 `iPhone1,1` and `iPod1,1iPhone1,2` (one
16-byte name in the shipped data, so `iPhone1,2` never matches and falls back to 0), group 1
`iPod2,1`, group 2 `iPhone2,1`. On the shipped Android device class `s_perfConfig` is therefore
0, and step 0 reads record 0 of `PhonePerformanceProfiles.gmap` (3 records): `+0 = 8000`,
`+4 = 18000`, suffix `"_low"` (records 1 and 2: 10000 / 20000 / `"_low"` and 10400 / 26000 /
NULL). The step-12 fog is `5000 .. 28000`. The PC port is the Android build, so the session
keeps `s_perfConfig` 0 and does not call `setPerformanceType`; no PC-specific selection is
invented. `retailSetPerformanceType` is available and tested but has no caller, as in the
original.

Checked domains (the original is unchecked): a missing or empty file, a NULL path or type, and a
record outside the file (`s_perfConfig` past the data: the original performs a short read) throw.
A suffix with an embedded NUL throws (the native string reader); the retail data has none.
`setFog` before step 0 throws in the session (the original would read the .bss 0); the step
machine always runs step 0 first.

Evidence:

* `port/build/reviews/OG-167/og167_oracle.py` runs the original 0x2db549 and 0x2dbde5 under
  unicorn (the OG-099 Oracle, with the real BufferStream / DataStream / Stream code and the OG-116
  ResStream rule) and writes `tests/retail_performance_profile_original.inc`:
  `retail_performance_profile_test` (CTest `retail_performance_profile`,
  `retail_performance_profile_assets`) checks 5 synthetic profile rows (non-empty, empty and
  `"\0"` suffixes, record sizes that cover trailing bytes, an unused selected-record size,
  a count word that disagrees), 4 synthetic selector rows, the 3 retail profile rows, 8 retail
  selector names, the checked domains, and the Android fog (5000 / 28000).
* `port/build/reviews/OG-167/stack/og167_world.py` is a mixin `OG167` stacked as
  `World167(OG167, World159)` over the copied, unmodified OG-159 stack: the real
  `loadPerformanceProfile` and `Read` run at step 0 (entry landmark kept), and a `profile` line
  records `s_perfConfig` and the three fields after step 0. Its trace (`og167_original.trace`,
  50,890 lines) differs from `og159_original.trace` by exactly three lines: the
  `PhonePerformanceProfiles.gmap` ResStream, the `profile perfConfig=0 8000 18000 s:5f6c6f77`
  line, and the step-12 fog (start/end `459c4000 46dac000` instead of the .bss-0
  `c64b2000 461c4000`).
* The native session run matches the projection on all **30,952 lines** (digest
  `0x8750f8a874749a89`; tail 41 landmarks unchanged, `0x1df4533a668806d7`,
  `tests/retail_session_original.inc`), in Release and Debug. Two negative controls (the profile
  +4 word, the fog start) each fail at their line. `retail_world_load_assets` (the test host
  without the session) is unchanged.

Limitations: the native profile has no `delete[]` accounting (the oracle's delete count is
checked only as the NULL-suffix branch). Production still does not construct the session
(OG-151 blockers), so the opening smoke is unchanged.

## Production integration (OG-151)

### Done

* **Win32 TouchScreenBase.** `opengangstar_session` (CMakeLists.txt) is one static library of
  `retail_controls.cpp`, `win32_touch.cpp`, the original `input/TouchScreenBase.cpp` and
  `retail_session.cpp`. gangstar-wch, `retail_controls_test` and `retail_session_test` link it
  instead of each compiling its own copy. Production therefore builds `retail_session.cpp`.
  `retail_controls.cpp` and `retail_session.cpp` keep `/fp:strict` (with `/bigobj /we4302 /we4311
  /we4312` for the session, as its test had). The touch sources are compiled as the game
  compiled them, so the tests now check the game's object code for them.
* **Two of the three frontier methods have their owner in the session:**
  * `mainMenuGameContinue` is `RetailMainMenuState::gameContinue` (`RetailSessionOwners::mainMenu`),
    the `Menus::MainMenu` +0x68 byte. From the disassembly: `GameContinue` 0x2e738d is
    `ldrb r0, [r0, #0x68]`. The ctor 0x2e7dd0 stores 0. `Notify` 0x2ea478 stores 1 only when
    `GetPressedButton` is 0 (Continue), just before it starts the load. New Game (button 1)
    leaves the byte unchanged, and nothing clears it. The session rig configures the og159 value
    (0, New Game). The decorator writes the three landmarks that the frontier wrote before.
  * `setScriptPlayer` is `ScriptManager::s_playerTest = GS3DStuff::playerTest`. It is a pointer
    store from `RetailSessionOwners::playerTest`, the slot that step 9's
    `retailWorldLoadCreatePlayer` fills, and it is visible as `RetailSessionHost::scriptPlayer()`.
    The retail session run requires it to be the step-9 Player after step 11.
  * Both comparisons are unchanged: `retail_session_assets` still matches all 30,950 lines and
    the 41 tail landmarks.

### Not done: precise blockers (OG-267 inventory, base 5e260dd)

The acceptance of the production integration ("a production build reaches
`RetailLoadingState::update() == true` over the retail data with no stubbed or throwing host
method", then runs `GS3DStuff::update`) is still not met. OG-267 re-took the inventory on 5e260dd from
the code (every `throw` in `world_host_*.cpp`, `world_session.cpp`, `retail_session.cpp`,
`retail_state_machine.cpp`, `retail_gs_*.cpp`, `menu_runtime.cpp` and the `retail_*.cpp` strict
stops), from the OG-184 inventory scripts re-run on 5e260dd, and from a `retail_world_session_assets`
run. The full per-method list, the vulkan.cpp / city_view duplicates and the proposed queue slices are
in `port/build/reviews/OG-267/notes.md`.

**Former rows of this table.** Every row of the OG-151 table is resolved on main: step 0
`addMaterialRenderer` (OG-168); step 5 `constructAnimator` / `animatorTimeline` / `rootRecord` /
`setupItemSceneNode` (OG-169); step 9 `targetWorld` (OG-187) and `switchPlayerContext0` (OG-190, with
the production K04 context part: SetMaterialFiltering 0x2dc4a9, SetCulling 0x2dc079, Box2DUserInfo
rebind); step 11 `scriptGameWorld` / `missionHost` (OG-192 K28, OG-217 K30, composed by OG-239) and
`cameraEnterPlayerMode` (OG-173, OG-202 K24). The application state machine (OG-249) and
`GS3DStuff::update` 0x2e078d (OG-250) are ported in the session.

**Where the session stops now.** `retail_world_session_assets` completes GSLoading steps 0..13 over the
retail data (34 updates; 9 city parts, 4,903 OctTreeAABB roots, 715 compiled batches, 80 scene pools,
92 Items, 10 context-0 weapons), switches to GS3DStuff at step 17 (OG-249), and stops in the first
`GS3DStuff::update`: `SpawnPoint::UpdateSpawnCenters` 0x307101 -> K22 `playerVehicle` ->
`PlayerTest::getVehicle` 0x301231 -> `ScriptManager::isInCinematic` 0x33d04d, the borrowed K07
`RetailPlayerScriptPart` (OG-205, in progress). The other-cluster methods the load reaches are rig
answers in the test and must be production in OG-151: K42 `RetailMenuHost::string` / `findText` (the
production `MenuRuntime` answers them), K17 `RetailNpcHost::animationScene` / `removeAI` /
`createWeapon` / `weaponCategory` and `RetailCharacterHost::inCinematic` (the production
`RetailWorldNpcHost`, OG-194, is not yet composed into the session).

#### A. Session construction: borrowed owners with no production implementation

`RetailWorldSessionOwners` cannot be filled in production while these interfaces have no production
class (the test passes strict or rig hosts):

| Owner / interface | Cluster | Production state | Covered by |
| --- | --- | --- | --- |
| `RetailVehicleHost` facade (90 rows) | K08 | no production facade class; the test's `RigVehicleHost` forwards 80 rows to the session's K08 / K09 / K10 / K12 / K13 / K45 parts; the other 10 are the K09 strict rows (table C) | new: production facade in the session |
| `RetailNpcHost` / `RetailCharacterHost`, `RetailWorldAiCharacterCallees` | K17 | `RetailWorldNpcHost` (OG-194) exists, not composed; no `RetailWorldAiCharacterCallees` adapter | new: session composition II |
| `RetailNpcSeatPart`, `RetailNpcScriptPart` (K17 parts) | K20, K29 | no adapter class | session composition II (after OG-259) |
| `RetailNpcCombatHost`, `RetailNpcCombatBindingHost` | K19 | not on main | OG-207 (in review) |
| `RetailSpawnSeatVehicles`, `RetailWorldAiSeats` | K20 | `RetailWorldNpcVehicles` (OG-208), not composed | session composition II |
| `RetailPlayerVehiclePart` | K06 | `RetailWorldPlayerVehicle` (OG-204), not composed | session composition II; its strict rows: OG-252 |
| `RetailPlayerScriptPart` | K07 | none | OG-205 (in progress) |
| `RetailPlayerCombatSource` | K05 | none (the Player's Character combat context) | new |
| `RetailPlayerRespawn` | K04 | none (`PlayerTest::Respawn` 0x3049e5 unported) | new |
| `RetailVehicleSceneTextureFiltering` | K04 | none (node-level `GS3DStuff::SetMaterialFiltering` 0x2dc4a9) | new |
| `RetailControlHost` (+ `RetailControlUiPart`) | K25 / K26 / K44 | `RetailWorldControlHost` exists; K44 part not on main | OG-215 (in progress), then composition II |
| `RetailWorldContactParts`, `RetailWorldVisibilityParts` | K05 / K17 / K20, K15 / K18 | none | new |
| `RetailWorldAiSight` (`LevelObject::canSeeLevelObject` 0x317381) | K10 / K21 | none: `PhysicAttributes::IntersectSegmentWithHeightMap` 0x31da29 is unported | new |
| `RetailWorldMissionTargets` | K33 | OG-280b: the session's `RetailWorldSessionMissionTargets` (GetGameObjectByName 0x315069 on s_gom; vt+0x30 / vt+0x54 / Vehicle +0x1a5 / vt+0x68 reads over the K33 / K34 parts) | done (OG-280b) |
| `RetailSaveSource` | K41 | `RetailWorldSave` (OG-228), composed by the session since OG-254 (`saveSource()`, the K30 host's and the K05 frame's) | done (OG-254) |
| `RetailRewardHost`, `RetailReviveHost`, `RetailMissionManagerHost`, `RetailScriptManagerHost` | K31, K29 | composed by the session since OG-254 in the OG-259 order (`RetailWorldScriptManagerSetupObjects`, `RetailWorldRewardHost` / `RetailWorldReviveHost` / `RetailWorldMissionManagerHost`, then `RetailWorldScriptManagerHost` with the K31 Revive slot); new owners `RetailWorldSessionMissionOwners::hudSprite` / `setDialogArrow` (MenuRuntime::setDialogArrow); vulkan.cpp `CityRewardHost` / `CityReviveHost` / `CityMissionHost` remain duplicates | GSFailure / GSBustedMenu: OG-266 |
| `RetailWorldWantedTutorial` | K38 / K42 | OG-280b: the session's `RetailWorldSessionTutorial`: `MenuManager::setTutorialIds` 0x2e3e8d (RetailMenuManager +0x48 / +0x4c); `pushState<GSBlockingTutorial>` 0x3391f1 throws (GSBlockingTutorial unported) | GSBlockingTutorial: new |
| `RetailScriptHost` (182 rows) | K33 facade | OG-280b: the session composes `RetailWorldScriptHost` (OG-270 / OG-292) over its K33..K38 parts (K37 bound through `RetailScriptFlowFacadeWorld`); `RetailWorldSession::updateScripts` binds it to the Script VM for each ScriptManager::update | done (OG-280b) |
| `RetailSideMissionHost` (66 rows) | K39 / K40 | not on main | OG-226 (verified), OG-227 (in progress) |
| `RetailLoadingScreen`, `RetailWorldAi`, `StateMachine`, `RetailHud`, `RetailMenuManager` host | application | vulkan.cpp builds none of them for a session (it has its own startup `StateMachine`, vulkan.cpp:6473) | new: vulkan.cpp construction |

#### B. `GS3DStuff::update` 0x2e078d, in original order

| Call (address) | Native state | Covered by |
| --- | --- | --- |
| `Vehicle::initializeDriver` 0x30a8bd (s_vehicle set) | native (OG-272, OG-649; STATE_MACHINE.md "OG-649") | - |
| `SceneNodeManager::update`, real time, `getCamera` | native | - |
| `SpawnPoint::UpdateSpawnCenters` 0x307101 | stops at K07 `isInCinematic` | OG-205 |
| GOM list-1 and list-0 `vt+0x6c Update` | native objects; NPC update reaches K19 (OG-207) and the K18 `castRay` stop (table C) | OG-207, new |
| `GS3DStuff::checkForDespawn` 0x2dd0c1 | throws, world_session.cpp:506; its `NPC::OnDespawn` 0x2fee69 / `NPC::disable` 0x2fec29 throw (retail_npc.cpp:272-273) | new |
| `PlayerTest::Update` 0x304ec9 | K05 part; strict at `Vehicle::isDoorClear` 0x30a731 (world_host_player_frame.cpp:206) and the K25 attack rows | OG-252 + new |
| physics leaf, `stopPlayerBody`, `updateSceneNode` | native (OG-196, OG-250) | - |
| `Vehicle::UpdatePhysic` 0x30c035 per eligible Vehicle | native K45 / K09; K09 door / texture rows strict (table C) | OG-252 + new |
| `GS3DStuff::checkVehicleProximity` 0x2dc715 | throws, world_session.cpp:559 | new |
| `GS3DStuff::checkPickableProximity` 0x2deba1 | throws, world_session.cpp:563 | new |
| `ScriptManager::update` 0x33f511 | routed (OG-254): `RetailSessionHost::updateScripts`, RetailScriptManager::update over the K29 host (K31 Revive slot, K30 Mission); OG-280b: the Script VM runs on the session's K33 facade; over the retail world script 94's opcode 17 (startup cinematic start 0x33b460) runs the K29 `ScriptManager::setState` 0x33f1ed (OG-327: `RetailWorldScriptManagerHost::setManagerState`, State4 over the session's HUD, skip button, Player, CameraManager, CControlManager, WantedLevelManager and `GS3DStuff::forceDespawn(int)` 0x2dc395; the State1 / State4 last-used Vehicle relocation 0x33f2c0..0x33f48e throws) and the update completes | OG-327 |
| `CameraManager::update` | native (K24, OG-202) | - |
| `WantedLevelManager::update` 0x342fc9 | native (OG-254): `RetailSessionHost::updateWantedLevel` over the K32 host; OG-278: the session's receiver is `RetailWantedEventReceiver` (retail_session.h), which runs `RetailWantedLevelManager::onEvent` 0x343141 with `retailWantedEventFields` of the producers' `RetailAiEvent` (EvPlayer 22 +8, EvNPCVehicle 19 +8, EvNPC 16 +8 and the +12 NPC's +428); default ids read no payload | — |
| `TrailMgr::Update` 0x3490f9 | native | - |
| `GS3DStuff::updateVisibility` 0x2dd7e1 | routed (OG-254): `RetailWorldSession::updateVisibility`, RetailVisibilityPass::update over the K23 host with the CameraManager node's view-frustum box (screen aspect; computed at the read, documented deviation); the `CreateStaticBodies` 0x2ddf79 CollisionBodyDefs are the session's `RetailGs3dCollisionBodies` (OG-279); over the retail world it stops at a CollisionBodyDef whose transform node composed a not-updated ancestor matrix (world_host_gs3d.cpp, VISIBILITY.md "OG-279"); OG-279b models the transform history and the pass completes (OG-327: the world session's first GS3DStuff::update completes through it, after ScriptManager::update). OG-327 + OG-335 (stepped device clock): in the retail session test's next direct row-16 pass a SpawnPoint timer has expired in the device-clock elapsed, and `SpawnPoint::spawn` 0x3067d5 first reuses a Vehicle that `ScriptManager::setState`'s `GS3DStuff::forceDespawn(int)` put in the spawn pool. OG-339: `GameObjectManager::despawn` 0x316579 runs a Vehicle's vt+0x1c `Vehicle::OnDespawn` 0x310e75 / vt+0x78 `Vehicle::disable` 0x310fa9 (`RetailVehicle::onDespawn` / `disable` over the session's `RetailVehicleDisableHost` bound at creation, OG-336; the pooled scene goes back to its pool), and spawn's vt+0x18 is `Vehicle::OnSpawn` 0x30bbbd (`RetailVehicle::onSpawn`: the pooled scene is grabbed again, Vehicle::init's CreateBody, ResetBodyPosition, the shadow, _resetLights). The Vehicle's PhysicAttributes is the one LevelObject +24 word, so AIManager::addAI's GetNextRandomPos reads it. The pass completes; it spawns exactly one Vehicle (one type-3 SpawnPoint expires, pooled metatype 113) and no Character, as the original: `SpawnPoint::spawn` 0x3067d5 calls no `GameObjectManager::spawnNPCInVehicle` 0x316330, `Vehicle::init` (vt+0x7c in OnSpawn) calls only `CreateBody`, and `AIManager::addAI(Vehicle)` 0x340305 only builds a VehicleController, or a CopVehicleController sent EvWantedLevelChanged 23 (its `spawnNPCInVehicle` branch 0x341bf8 needs EvNPCVehicle 19 with type 23 for its Vehicle, which `Vehicle::_processAIFlags` (0x3120fe, from Vehicle::Update) raises, not this pass). OG-375: the test counts the objects the pass newly spawned in GameObjectManager lists 0, 1 and 2 (a spawnNPCInVehicle driver stays hidden in list 2); the lists' one earlier spawned object is the OG-209 test's `spawnNPCInVehicle(48)` driver, moved from list 2 to list 0 by the OG-349 test step's `Character::show` 0x2f4659 (f19463b), which the OG-339 review's "1 Vehicle / 1 Character" count included | OG-339, OG-375 |
| `EventManager::attach(4)` | native | - |
| `GS3DStuff::draw` 0x2db999 -> `Lock::render` 0x2fd291 | native (OG-347): `RetailLockInstance::render` (LOCK.md "render") | - |

#### C. Other strict stops that gameplay reaches

| Original | Site | Covered by |
| --- | --- | --- |
| `Vehicle::immobilize` 0x30a231, `mobilize` 0x30a3e5, `openDoor` 0x313a7d, `openDoorFromInside` 0x3139f9 | world_host_player_vehicle.cpp:130-154 | OG-252 |
| `Vehicle::isLowVehicle` 0x308ef1, `getSeatedAnimation` 0x308f1d, `mobilize`, wheel ground height (`NPC::UpdateCarPosIfUnderWheel` 0x2fe785), LevelObject +4 bit 0x80 | world_host_npc_vehicle.cpp:91-198 | OG-252 |
| Vehicle +904, `isDoorOpened` 0x307e59, +1004/+1005, `closeDoor` 0x30a58d, repair texture layer, non-pooled `Vehicle::Load` 0x30ff41 block / tail / shadow, `notifyHitNPCofDespawn` 0x30a311 | world_host_vehicle_physics.cpp:330-376 | OG-252 (doors), new (texture layer, non-pooled load, hit records) |
| `LevelObject::CastRay` 0x3179d5; `switchCombatAnimation` 0x2f5542 Player clear | world_host_npc_combat.cpp:167, 196 | new |
| `PlayerTest::snipe` 0x30577d, `photo` 0x303079, `acquireTarget` 0x3035d1 (the no-door exit is native: OG-253 GetRandomDestination, `PhysicAttributes::Init` 0x3200f9 over the K09 RetailWorldVehiclePhysics / RetailHeightController::init, OG-197; oracle-checked on the exit fixture, OG-283b) | world_host_controls_foot.cpp:149-154 | OG-276 (snipe / photo / acquireTarget, world_host_player_attack.cpp) |
| CHudManager ToggleButton +0x68 / Radio +0x6c; `Vehicle::shoot` 0x310909 | world_host_controls_drive.cpp:37, 44, 80 | OG-276 (Vehicle::shoot); new |
| `CHudManager::sniping` 0x323abd; `Weapon::photo` 0x330ecd Background byte | world_session.cpp:838; world_host_weapon.cpp:200 | new |
| `Vehicle::enable` 0x30bb65 (ported by OG-329; OG-336: the RetailVehicle vt+0x74 override) and `disable` 0x310fa9 (ported by OG-308; OG-336: the vt+0x78 override over the RetailVehicleDisableHost RetailCanonicalGameObjectFactory::createVehicle binds); `LevelObject::showHighlight` 0x316d09 (icon >= 0) | world_host_script_objects.cpp:120, 128, 140; retail_level_object.cpp:74; world_host_targets.cpp:91 | new |
| `Character::goToVehicle` 0x2f2ed9 / `getOutOfVehicle` 0x2f4ead on the Player | world_host_script_npcs.cpp:118, 126 | OG-276 (goToVehicle; getOutOfVehicle on foot); new (positionInVehicle 0x2f4a79) |
| `MissionConditionSetUsUpTheBomb` 0x337bc9 | world_host_script_flow.cpp:419 | OG-265 |
| `MenuManager::getState` 0x2e4229, `CHudManager::blink` 0x323705 (`CHudManager::showSpyGauge` 0x323841 and the SpyGauge's `Gauge::setPercentage` 0x327f91 are native: OG-652, HUD.md) | world_host_script_ui.cpp | new |
| HUD steering / throttle words, ScriptManager +0x4e, orientation statics, `MenuManager::preloadGlyphs` 0x2e5e4d | world_host_save.cpp:161-234 | OG-254 (+0x4e); new |
| MenuFX state stack and MenuManager widgets | menu_runtime.cpp:203-310 | new |
| `pushState<GSInGameMenu / GSWeaponShopMenu / GSCarRepairMenu / GSCarRentalMenu>` | retail_state_machine.cpp:194-212 | new |
| `StateMachine::pushState<GSBustedMenu>`, GSFailure binding | vulkan.cpp CityReviveHost:3386 | OG-266 |

Data-dependent stops that the retail load does not reach (kept as documented strict stops):
`setOption(0x80, false)` (world_session.cpp:45), the CCarFactory `constructNode` (world_session.cpp:109),
`decodePreloadSound` (world_host_boundary.cpp:282), a particle emitter in a Player context scene
(world_host_player_context.cpp:94), `applyDamage` / `getHealth` of a LevelObject class without a body
(world_host_explosion.cpp:134, 155), a second `Rocket::launch` (world_host_rocket.cpp:179).

#### D. Duplicates production must retire

vulkan.cpp does not include `world_session.h`. Its parallel owners are listed with file:line in
`port/build/reviews/OG-267/notes.md` ("Duplicates"): `CityWantedHost` (3079), `CityMissionHost` (3184),
`CityRewardHost` (3318), `CityReviveHost` (3339), `CityCheckpointHost` (3402), `CityPlayerCarHost`
(3827, with empty bodies for controls, collisions and doors), the `missionUnboundCalls` counters (944),
the per-mission `RetailScriptExecution` fields of `CityRender`, the HUD fields drawn without
`RetailHud`, `CityStaticBatches`, sky, sun glow and fog, `batchClock` (841), and in city_view /
city_assets the district object decoding (city_assets.cpp:2610-2612), `CitySpawnPool` /
`CitySpawnScheduler` (city_view.cpp:921-990), `CityVisibilityHost` (3341) and `CityCameraHost` (3741).
These go only after the session drives production (notes.md, proposed slices).

## RetailActorScene renderer path (OG-172)

| Production piece | Original | Native owner | State |
| --- | --- | --- | --- |
| Drawing canonical NPC / vehicle / Player scenes | `CSceneManager::collectAllNodes` 0x219535 and `OnRegisterSceneNode` 0x219ac5, `CColladaMeshSceneNode::OnRegisterSceneNode` 0x2a2a09, `CColladaMeshSceneNode::render` 0x2a2f5d, `irr::collada::CSkinnedMeshSceneNode::render` 0x2b26c9, `CCustomSceneManager::drawAll` 0x2d87a9, material renderers by registry id (OG-168) | `retailActorSceneDrawList` (retail_actor_scene_draw.h) into vulkan.cpp `CityRender::retailActors` through the existing city material pipelines | **ported, not switched**. The draw inputs equal city_view's for both Players and all 21 vehicle models (ACTOR_RENDERING.md "Equivalence evidence"). Production adds no scene until a production world host owns the actors (this section's blockers). city_view draws every current actor. |

The production host must do three things for each canonical actor it owns. First, append
`{scene, deformation pipeline, driver registry}` to `CityRender::retailActors`. Second, remove
that actor's city_view surfaces. Third, perform the owner writes that the city path performs
itself: the shadow's first-child `setRenderingLayer(1)` (Character via
`RetailActorGraph::registerShadow`, Vehicle `setupSceneNode`), animation and damage weights.
Camera culling (`GS3DStuff::SetCulling`, step 9) is not applied by the actor path. Back-face culling is a material flag
(ACTOR_RENDERING.md).

## Collada animator, root record and Item glow setup (OG-169)

`retail_collada_animator.h/.cpp` and two additions to `retail_scene_pool.h/.cpp` port the three
step-5 rows of the table above. A production world host binds them as follows; no method is
stubbed and nothing throws for the retail data.

| Host method | Original | Native owner |
| --- | --- | --- |
| `RetailVehicleHost::constructAnimator` | `CColladaDatabase::constructAnimator(name, &DefaultFactory)` 0x298069 | `RetailVehicleSceneBindings::constructAnimator` -> `RetailColladaAnimatorDatabase::constructAnimator` |
| `RetailVehicleHost::animatorTimeline` | animator vt+0x44 `getTimelineCtrl` | `RetailVehicleSceneBindings::animatorTimeline` (`retailColladaAnimatorTimeline`) |
| `RetailVehicleHost::rootRecord` | `*(IRootSceneNode +0x28)` +8 | `RetailVehicleSceneBindings::rootRecord` (`retailRootSceneNodeRecord`) |
| `RetailLevelObjectKindsHost::setupItemSceneNode` | `Item::setupSceneNode` 0x2fc2e5 | `retailItemSetupSceneNode(scene, tables.minimum[item.cachedMetatype()], pools, billboards, count, parameters)` with one `RetailGameBillboardFactory` |

### What is ported

* **One CSceneNodeAnimator core, one reader (revision 2).** `RetailColladaAnimator` is the only
  native `irr::collada::CSceneNodeAnimator`. Both users run on it: the DefaultFactory explode and
  door animators use `RetailColladaAnimator::create`, and Character's `./anim_ingame.bdae` plain
  animator is `RetailActorPose`, now derived from it. `RetailActorPose` keeps only Character's
  composition: the weak scene owner and its lifetime checks, the `Bip01-node` root motion,
  `evaluate`, and `apply`, which is the detached `time % length` path Character uses after it
  clears the timeline. Its tracks, length, bind, unbind and apply loop are the shared ones. Both
  animators consume the one `readCityAnimationLibrary` (city_assets.cpp), which now carries the
  whole library that `constructAnimator() const` reads:
  * every SAnimation, through the class that `constructAnimation` 0x297495 picks from the SChannel
    property (jump table 0x40eed8): 1 CPosition, 4 PositionZ, 5 CQuaternion, 10 scale (the
    existing classes) and 20 `CVisibility` (new `CityAnimationTransform::visibility`, one float
    lane);
  * the NULL cases (0, 6..8, 17..19, 27, 62..256 and above 261) are skipped, as the original
    skips them. `animationCount` keeps root+16, and the track source indices stay;
  * every other class is rejected;
  * the clip records (root+28/+32);
  * a rejection of a non-NULL events track (root+24) and of an animated frame-list image
    (SImage+12 == 1).

  The clipped readers (`readAnimationChannel` users) are unchanged and never see `visibility`.
  `animation_library_test` changes in three places:
  * its root fixture grows to 60 bytes, so the image words +52/+56 are inside it;
  * its "unsupported property" rejection uses property 2, because the 999 it used before is an
    original NULL class and is now skipped;
  * it adds NULL-skip, visibility, clip, events and image checks.

  Non-finite keys are rejected in one place, `BresReader::scalar`, as before, and
  `validateLibraryTrack` rejects them too. The original copies key words unchecked, so this is a
  native domain limit, not original behaviour; the retail data has none.
* **0x298069.** `CResFileManager::load(name, false, NULL)`. A missing file gives NULL, and so does
  the function. `RetailColladaAnimatorDatabase` stands for the process-wide CResFileManager cache:
  it is one application-scoped owner that decodes each name once. `library(name)` hands the same
  immutable library to other users; OG-389: the name-keyed owner is its `CityAnimationLibraries`
  base, and the session's `RetailActorAnimationGlobals(*animators)` requires `./anim_ingame.bdae`
  from it. `RetailActorLoadedResource` is the per-model geometry
  load, not a name-keyed cache, so it does not hold the libraries. `RetailVehicleSceneBindings`
  borrows the database.

  The function then runs `constructAnimator() const` 0x297c51 on a temporary `{resource,
  factory}` database. The file manager's byte +0x18 is saved, cleared and restored around the
  call; it has no native counterpart. `constructAnimator() const` returns NULL when the root has no
  SAnimation (+16), no frame-list image and no events track (+24).
* **Construction.** `CColladaFactory::createAnimator` 0x29d395 builds the `CSceneNodeAnimator`
  (ctor 0x2af7c9). The ctor sets weight 1, mode 0 and byte +0x34 = (root+12 != 0). It creates a
  fresh `CTimelineController` with the library clips (`create`; Character attaches its own) and
  calls `setClip(0)`. `addAnimationTrack` 0x2af67d then runs per track. It float-compares the
  range start +0x38 against the minimum first key. Against the last key, the literal compare at
  0x2af6fa also keeps the smaller value (+0x3c). The length +0x14 is the maximum of
  `float(last) - float(first)`. Its tail calls `getTimelineCtrl()->setRange(+0x38, +0x3c)`
  (vt+0x44, vt+0x50). The native core makes that call whenever a timeline is attached. On a
  clip-backed `RetailTimeline`, setRange ignores its arguments and jumps to the clip start, so the
  state equals the one after `setClip(0)`.
* **Binding.** `onBind` 0x2b3bc1 and `forceBind` 0x2b3615 bind the targets with masks:
  * position and PositionZ get the local position with mask 4;
  * the quaternion gets the rotation with mask 2;
  * scale gets mask 1;
  * a visibility slot targets the node itself. It only retains the animator in the node's bound
    list (vt+0x88) and sets no mask.

  `onUnbind` is `forceUnbind` 0x2b3441: it matches target UIDs and leaves the root field
  unchanged. The root's vt+0xd4 call at the start of `forceBind` is a side-effect-free getter whose
  result is overwritten at 0x2b3636.
* **Apply.** `animateNode` 0x2af0a1 calls `applyAnimationValues` 0x2af335. When a timeline is
  attached, `updateTime` 0x2b3300 updates it (the events track is NULL) and the time is the
  timeline's integer time (+4). Without a timeline the time is the unsigned input modulo the
  length. Each bound slot then runs `applyValue(time, target, scratch, mode != 1)`:
  * a weight other than exactly 1 runs a key search only, because its `applyKeyBasedValue` slots
    0x28d6a5 / 0x28d6ad are empty;
  * `CVisibility` (0x296129 / 0x296141, `CVisibilityEx` 0x290a28 / 0x290a74) calls
    `setVisible(key[k] >= 1.0f)` for the selected key k, whether or not it interpolates.
* **The CRootSceneNode record.** IRootSceneNode +0x28 is the head of the root's morph list, which
  `constructMorph` 0x293f15 appends to and `getMorphingMesh` 0x2b341d walks. Record +8 is the first
  constructed morph. Native morph meshes are created in the same order (each skin's source morph),
  so the record is the composition's process of the scene's first morph mesh. For the 21
  CarFactory vehicles that is the `CCarMorphingMesh` (ACTOR_DEFORMATION.md). An empty list is the
  original NULL dereference and throws.
* **Item glow.** `Item::setupSceneNode` 0x2fc2e5 (disassembly and the matching decompilation):
  * it looks up `collectible_glow_dummy-node` and stores the result;
  * when that is found, it calls `findOrCreatePool("./collectible_glow.bdae",
    s_nodePoolMinimumSize[byte +0x24] * 2, &s_billboardFactory)`;
  * otherwise it looks up and stores `badge_glow_dummy-node` (even when that is NULL) and calls
    `findOrCreatePool("./badge_glow.bdae", minimum, &s_billboardFactory)`;
  * word 1 is the pool id.

  `RetailGameBillboardFactory` is `CGameBillboardFactory`. Only its `createScene` 0x2fc25d is
  overridden, and it builds a `CustomBillboardSceneNode(db, 0)` root. The native factory loads the
  resource once per name and builds a fresh scene per call. The billboard ctor's `setParent(NULL)`
  hides the root; `billboard(scene)` is the `RetailCustomBillboard` state.

### Original execution

`port/build/reviews/OG-169/og169_animator.py` loads each of the five retail DefaultFactory animator
files into the OG-080 unicorn database probe. The files are `anim_car_explode.bdae` and the four
`anim_cardoors_*.bdae`. The probe runs the actual animation section of
`CResFileManager::postLoadProcess` (0x2ae0a9..0x2ae1e2, as OG-087). It then executes, as original
ARM code, everything from `constructAnimator() const` through bind and apply:

* `constructAnimator() const` with `createAnimator`, the `CSceneNodeAnimator` and
  `CTimelineController` ctors, `constructAnimation` and `addAnimationTrack`;
* `ISceneNode::addAnimator` (vt+0x7c, onBind / forceBind) on a synthetic SceneProbe root that
  carries every target UID of the five files (14 nodes);
* `animateNode` over a fixed profile.

The profile is:

1. eight timeline-driven frames;
2. `setClip(min(4, last))` 0x2b29c1 plus `setLoop(true)`, then five frames;
3. mode 1 for two frames;
4. weight 0.5 for one frame;
5. a library-less controller (ctor 0x2b2a5d, `setRange(0, 5000)`, `jumpTo(1700)`, attached with
   `setTimelineCtrl` 0x288249) for three frames. Only these frames reach the 1666 ms visibility
   keys;
6. `setTimelineCtrl(NULL)`, then six detached frames, including 0xffffffff.

After each step the trace records the animator words, the track classes and source indices, the
timeline getters and every clip, the bound targets, the scratch words and every node's position,
rotation, scale, mask and visible byte. The visible byte is checked to be the one `setVisible`
(vt+0x50) writes. `fmodf` is the host C library.

`retail_collada_animator_test --assets <dir> --dump <file>` builds the same scene natively and
writes the same lines. `og169_compare.py` reports that all **2,062 lines** match (digest
`0xca45a7078b267d75`, `tests/retail_collada_animator_original.inc`, numbers only). CTest
`retail_collada_animator_assets` replays the digest. Five negative controls
(`og169_negatives.py`: a visibility byte, a track class, the length, a bound target and a scratch
word) each fail at their line.

Revision 2 (the shared core and reader) reproduces the same 2,062 lines and digest. The OG-087
legacy native dumps over the OG-080 reference assets are byte-identical to the logs OG-087
recorded: `retail_actor_pose_test` 48,761 lines, `retail_actor_graph_test` 47 and
`retail_actor_animation_test` 857 (`og169_legacy_pose.py`, Release and Debug). Those were the
dumps OG-087 matched against original execution.

The same asset run also covers the following:

* **Vehicles.** For all 21 CarFactory vehicle models it checks that `RetailVehicleSceneBindings::
  rootRecord` is the composition's body morph process (`Kind::morph`) and rejects a scene that has
  not been registered. It binds the explosion animator, which resolves 18/18 targets on 20 models
  and 17/18 on `car_plymouth_flames`, and the four door animators to the real vehicle scene, then
  advances the explosion timeline.
* **The DefaultFactory scene without a morph.** `badge_glow` rejects the root record.
* **Item glow.** It runs `retailItemSetupSceneNode` on the 11 retail models that carry a glow
  dummy (byte scan). That is 10 collectible items and `badge.bdae`, run through the real
  `RetailScenePoolManager` and `RetailGameBillboardFactory`. The check ends with every billboard
  scene's root hidden and without a parent.

The synthetic run checks the following:

* construction words and rejections (empty clip library, no bindings, a foreign animator's
  timeline);
* the masks and visibility retain, the same-root no-op and `forceUnbind`;
* interpolated, stepped, weighted and detached apply, the common-cache scratch and the
  zero-length division;
* a missing file gives NULL;
* both Item branches, pool growth and the count check.

### Limitations (OG-169)

* The static wrapper 0x298069 itself (CResFileManager load / cache and the +0x18 byte) is not
  executed in the oracle. The probe supplies the loaded resource, as OG-087 did.
* Track classes other than those listed above (1, 4, 5, 10, 20), a non-NULL events track and
  animated frame-list images are rejected; none occurs in the retail animator libraries. An empty clip library (ctor `setRange` with unwritten +0x38/+0x3c) and a
  binding-less animator (unwritten +0x58) are rejected.
* The Item path is checked natively and against the disassembly; the original
  `Item::setupSceneNode` is not executed under unicorn. The billboard scene's construction is
  the native `RetailActorScene` over the loaded resource; the `CustomBillboardSceneNode`
  OnAnimate / render remain the existing `RetailCustomBillboard` port and run only when an owner
  animates the billboard.
* The world-load comparison rigs (`retail_world_load_test`, `retail_session_test`) are unchanged:
  their og157/og159 oracles record these callees as endpoints, so the rigs keep their recording
  hosts. No production RetailVehicleHost / RetailLevelObjectKindsHost exists yet; the rows above
  are the bindings it uses.

## Factory animator tail (OG-235)

`CColladaDatabase::constructScene(name, factory)` 0x297ddc always calls `constructScene(true)`
0x297d8d (`movs r1, #1` at 0x297e18). After a non-NULL `constructScene() const` root, that tail runs
`constructAnimator() const` 0x297c51 over the same resource with the passed factory (its
`createAnimator`, vt+0xc at 0x297cb0) and, when an animator comes back, `root->addAnimator`
(vt+0x7c) and the construction reference's `drop`. CGameFactory, CCarFactory and
CGameBillboardFactory all inherit `CColladaFactory::createAnimator` 0x29d395 (vtables 0x4a8ae8,
0x4ab2e8, 0x4aad20), so the DefaultFactory animator construction is theirs too.

| Native piece | What it is |
| --- | --- |
| `RetailColladaAnimatorDatabase::attachSceneAnimator(scene, name)` | the tail: `constructAnimator(name)` (the database's one decoded library per name, a fresh animator and timeline per call), then `root().addAnimator` when non-NULL |
| `RetailGameBillboardFactory::constructScene` | runs the tail on the borrowed application database (`RetailGameBillboardFactory(files, animators)`) |
| `RetailColladaSceneFactory::constructScene` (CCarFactory) | runs the tail on the session's `animatorDatabase()` before the CarFactory composition |
| `RetailColladaSceneFactory::constructScene` (CGameFactory) | runs the tail on the session's `animatorDatabase()` (OG-246, below) |
| `RetailActorSceneNode::firstAnimator()` | `*getAnimators().begin()`: throws on an empty list (the no-size-test callers read the sentinel) |
| `retailFirstAnimatorTimeline(node)` | its `getTimelineCtrl` (vt+0x44): the `RetailColladaAnimator`'s timeline, NULL when detached |

`RetailLock` no longer has its own copy of the tail: its `setLength(1000)` reads the root through
`animatorCount()` and `retailFirstAnimatorTimeline` (LOCK.md).

With the retail data (`retail_collada_scene_tail_assets`): `sfx_lock.bdae` carries one animator,
`collectible_glow.bdae` and `badge_glow.bdae` none. Of the 21 CCarFactory vehicle models, 9 carry
one (`car_bmw`, `car_cop`, `car_delivery`, `car_hummer`, `car_hummer_red`, `car_lincoln`,
`car_plymouth`, `car_plymouth_flames`, `car_taxi`) and 12 none.

**CGameFactory (OG-246).** The CGameFactory construction runs the tail too. Eight animated pool
resources the load reaches (`p_smoke_00`, `p_fire_00`, `p_explosion_00`, `p_sand_00`,
`p_sand_01`, `p_blood_00`, `car_light_00`, `car_light_01`) carry the two classes OG-246 ports
in `RetailColladaAnimator` (retail_collada_animator.h):

| Class (constructAnimation 0x297495) | Properties | forceBind 0x2b3614 target | Value application |
| --- | --- | --- | --- |
| `CColorCommonVirtual<...CColorMaterialDiffuseApplyValueEx...>` (vtables 0x498438 whole SColor, 0x498560 alpha; red / green / blue components) | 21..25 | 0x2b3690: `IRootSceneNode::getLibraryEffect` 0x2b34a5 (root list +0x40 in insertion order, first CMaterial whose SEffect UID is the target), `CMaterial::get()` 0x2a2625: the `RetailActorMaterial::state()` | `sampleRetailColorTrack` (SColor bytes), `RetailMaterialState::setColor(color, 0)`: the current diffuse +0x54 |
| `CFloat` (vtable 0x4996b8) | 28..32, 34..38, 40..46 | `IRootSceneNode::getParticleSystem` 0x2b31a5 (root list +0x10, getUID = SEmitter name), then the IParticleContext parameter map entry (`BirthRate` 0x2b39ec, `TargetSize`, `SizeVariation`, `Speed`, `SpeedVariation`, `DirectionVariation`, `AnimOffset`(`Variation`), `AnimLength`(`Variation`), `AnimScaleMultiplier`(`Variation`)) | `CFloat::getKeyBasedValue` 0x29225d / 0x29223d into the emitter's `RetailParticleSettings` field, which the existing `RetailParticleSystem` reads on its next update |

Both take `CAnimationTrack::applyValue(int, void*, int&, bool)` 0x28da89 (vt+0x44; binary search,
key alone at an exact / last key or without the sampler selector or with mode 1, else the clamped
bracket) and the weighted 0x28d89d (vt+0x54) whose `applyKeyBasedValue` slots are the empty
0x28d6a5 / 0x28d6ad. Neither lookup retains in the target's bound list. Still unported and an explicit
throw at construction: the PSpin parameters 35..38 / 40 (no `RetailParticleSettings` storage;
`RetailColladaAnimator` names the CFloat class 0x4996b8 and the forceBind case), the CVector3d class
of 33 / 39, CTransparency (26) and the other material colour classes (47..61, 257..261)
(`readCityAnimationLibrary`: "Unported constructAnimation 0x297495 track class for SChannel
property N"). No retail resource carries them. `car_light_0x`'s alpha track copies a relocated word
(`*(SAnimation+0x20)` is a pointer) into the colour's red / green / blue bytes: the original's are the
load address plus 0x150, the native ones the address of the same record in the library's retained
BRES image (`CityAnimationLibrary::image`).

Every other CGameFactory resource (LevelObject::Load 0x317216 and the SceneNodeManager pools) now
carries its animator as in the original: the `checkpoint_*` models (properties 4, 5, 10), the
pickups (`money`, `health_crate`, `armor_vest`, `badge`, `gun_*`: 5; `gun_camera` 1 and 5),
`blood_puddle` (10), `target_car` / `target_thug` (4, 5) and `cop_lights` (20). K14
`RetailWorldWeaponHost::constructSecondary` no longer runs the tail itself (one animator), and
`firstTimeline` reads the list as Weapon::Load does (an empty list is no timeline). The K08 / K09
vehicle rows `timeline` / `jumpTimeline` / `setTimelineScale` / `setTimelineLoop` read the
pooled `repairGlass` (p_smoke_00) / `repairLight` (p_fire_00) roots' first animator
(VEHICLE.md).

`retail_collada_scene_tail_assets` constructs all 34 CGameFactory resources (each carries one
animator; the colour slot is the library effect's SMaterial, the CFloat slot the emitter's parameter)
and compares the native animator with `port/build/reviews/OG-246/tools/og246_tracks.py`, which runs
the original `constructAnimation` and `applyValue` 0x28da89 under unicorn over the eight resources
(`tests/retail_collada_animator_tracks_original.inc`): 17 tracks, 14,394 samples (every 3 ms of the
period, every key and its neighbours, interpolating and key-only) identical, including the shared
scratch key.

The relocated `car_light_0x` red / green / blue bytes reach no pixel, in the original or natively:
these materials keep word0 bit 0 (vertex colour control), so the 0x298f4d / 0x299079 colour-material
update and `RetailMaterialState::usesVertexColors` select the authored primary colour stream, and
city.frag takes the vertex colour, not SMaterial +0x54 (city_collision's retail light check, vulkan.cpp
"OG-132"). Their value is as nondeterministic natively as on the device (a heap address).

New stop in `retail_world_session_assets` (OG-246): steps 0..8 complete. At step 9,
`initWeaponManager` creates context 0's weapons 0..6 (the Fists and six guns, each `Weapon::Load`
reading its CGameFactory root's animator), then stops at weapon 7 (metatype 123), whose
`LevelObject::Load` calls `CColladaDatabase::constructNode("./gun_rpg.bdae", "gun_rpg-node",
factory)` 0x2971c9: the construction of one SNode subtree has no native owner (K01,
`RetailColladaSceneFactory::constructNode`; ported by OG-247 below). K17 `showBloodPuddle` over the retail
`./blood_puddle.bdae` pool now completes (setLoop(false), setPosition(0, 0, -13)); a pooled scene
without an animator reads the empty list's NULL head (`world_host_npc_assets`).

Original execution: `port/build/reviews/OG-235/og235_construct_scene.py` runs 0x297ddc / 0x297d8d /
0x297c51 under unicorn over fixture resources (animated, a NULL track, static, static images, a
frame-list image, an events track, a NULL scene, a missing file). It writes
`tests/retail_collada_scene_tail_original.inc` (65 lines). `retail_collada_scene_tail` checks its
shape: the passed factory's `createAnimator`, `addAnimator` then `drop` before
`~CColladaDatabase`, and the CResFileManager byte +0x18 cleared and restored. The asset test checks
that the native animated and plain billboard constructions equal its "animated" and "static" rows.
A missing resource returns NULL in the original and throws natively (the pools reject NULL).

## ScriptManager::loadGame / resetGame in the session (OG-171)

`RetailSessionHost::loadScript` now ends with the session's own `loadGame(!continuing)`:
`retailScriptManagerLoadGame` (SCRIPT_VM.md "resetGame and loadGame") over a
`RetailScriptGameManager` made of the session's ScriptManager (`RetailScriptExecution::reset`
runs the Script loop, `findScript` is `id < +8`, `completeScript` is `unlock(id, context)`, +0x5c
is `scriptUnknown92`), its Mission (`ScriptManager::missionIdle`: `Mission::idle` over
`boundary.missionHost()` when +0x3c is set) and its WantedLevelManager (`getInstance()->+8`,
`_processWantedLevel` over the session's wanted host). `RetailSessionHost::resetGame(flag, id)`
is public for other callers (only id -1, the value both original callers pass, or an id inside
the loaded scripts is accepted). `RetailSessionBoundary::loadGame(bool)` is gone; its
replacements `scriptGameWorld()` and `missionHost()` are required.

`RetailScriptExecution::reset` does not return the loop's +0x5c count, so the session counts the
loop's increments from the same `peekCommand(0)` reads (one per opcode-4 script, only when the
skip flag is false and the id is -1).

Original execution: `port/build/reviews/OG-171/stack170/og171_world.py` is `Session171(OG171,
Session170)` over the copied, unmodified combined OG-170 stack (OG-167 and OG-170 mixins over
OG-159). It only removes OG-159's `loadGame` entry endpoint, so the original `loadGame(true)` (the configured New Game) and `resetGame(false, -1)`
run; everything they reach outside the allowed code is an existing recording endpoint returning 0
(no new configuration). The run takes 34 updates and writes 51,012 lines (OG-170's session trace: 50,892): +121
`deep` lines (`Character::setAnimation`, the `SaveGame` ctor / dtor, `Mission::idle`'s two
`MenuManager::setText` and `Message::clearMessage`, `getMaxHealth`, `setCash`, `switchWeapon`,
`lockAllWeapons`, `resetNumMissionStat`, and one `MenuManager::getInstance` per Script of the
loop), and the `x159 11 loadGame 1` observation is no longer written. The retail list 0 holds no
category 6 or 13 object at step 11. No state line changes: after `resetGame(false, -1)` the 106
scripts, +0x5c and the WantedLevelManager words equal what loadScript left.

The native session matches the projection on all **30,953 lines** (digest
`0xa2adbb3fece2fdd0`; the 41 tail landmarks keep `0x1df4533a668806d7`), in Release and Debug:
OG-170's 30,954 lines less the `x159` line (`deep` lines are projected out).
`tests/retail_session_original.inc` is regenerated from `og171_session.trace`. The test-host world
variant of the same stack (`og170_world.py world`, World170 over World158, which never runs
ScriptManager code) was rerun from the copy: byte-identical to OG-170's trace, 30,668 lines
`0x07e706bddac8cef9`, so `retail_world_load_original.inc` is unchanged. Negative controls: the
og171 trace with the `x159 11 loadGame 1` line put back, with script 0's state after step 11
changed, and with +0x5c (`u92`) changed, each fail at that line (`OG-171/negatives_session.log`); six single native mutations of
resetGame / loadGame each fail `retail_script_game` (`OG-171/negatives_script_game.log`). The rig's
`ScriptWorld` walks the real native GOM list 0 and its categories and stores PlayerTest +0xe0 and
+0x1fc[context] on the real Player (the original stores); the endpoints record nothing. In this
configuration the step-9 `PlayerTest::switchContext` is an endpoint, so the context word is still the
ctor's -1 and resetGame's armor store lands on +0x1f8 (the `weaponSwitchLocked` word); the rig does
the same. With a real `switchContext(Context0)` it is +0x1fc[0]. A production
`RetailScriptGameWorld::setPlayerActiveContextArmor` must keep that indexing.

Limitations: a Continue load (`loadGame(false)`, `SaveGame::LoadAndApply` over a save) is not
part of the world-load comparison (the og159 configuration is a New Game);
`tests/retail_script_game.cpp` covers it against the original over the shipped save. vulkan.cpp
still does not construct the session, so production has no `RetailScriptGameWorld`.

## Production world session (OG-186, cluster K01)

`world_session.h/.cpp` (library `opengangstar_session`) adds `RetailWorldSession`, the
application-level session of "Production integration task specification" above. It is not yet
constructed by vulkan.cpp (OG-151 does that). The session owns, in declaration order:

1. the `RetailActorGraph`, the `RetailScenePoolManager` over `RetailDeviceTimer` (the device clock),
   the `RetailLevelObjectTables`, and the `RetailActorAnimationGlobals` (anim_ingame), which
   `RetailCharacterGlobals::animation` points at;
2. the Player's physics identity, `RetailContactListener` (over the K23 `RetailContactHost`),
   `RetailContactFilter` (live lookup of the Player's owner) and `RetailPhysicAttributesWorld`;
3. the class statics (Character, combat, NPC, kinds, explosion, Player, Factions), the PlayerTest
   +428 context word, `RetailWeaponAmmo` and the PhysicAttributes MATERIAL_TYPE_* table
   (`RetailPhysicMaterialTypes`, retail_physic_material_types.h);
4. `RetailColladaAnimatorDatabase`, `RetailVehicleSceneBindings` and the production CGameFactory /
   CCarFactory (`RetailColladaSceneFactory`), then `RetailCanonicalGameObjectFactory`;
5. the step-3/4 city (`CityAssets`, visibility world, batch stream and grid, OctTreeAABB, the step-6
   visibility pass) and the step-6 heightmap, navigation and `RetailHeightTerrain`;
6. the frontier host, the RetailLoadingHost, `RetailSessionHost` (OG-159) with that frontier, the
   `RetailWorldLoader` and `RetailLoadingState`;
7. after step 2, `RetailSpawnPointSystem` and `RetailWeaponGameObjects` over the manager (bound to the
   creators before step 3); at step 9 `RetailWeaponManager`, the Player's `RetailCharacterWorld` /
   `RetailPlayerWorld` and `GS3DStuff::playerTest` (released first); the MiniMap +0x44 followed
   object (`minimapFollowed()`: `RetailMiniMap` takes it as an update argument and has no field).

`RetailWorldSession::update()` is one GSLoading::update. The application owners (audio, camera,
MainMenu state, material renderers, MenuManager, touch screen, HUD minimap, the irr Randomizer, the
lrand48 stream, the video driver's option word `RetailVideoDriverOptions` and the Application +0x58
target frame rate) and the other clusters' hosts are borrowed through `RetailWorldSessionOwners`.

Lifetime deviations: WeaponManager is application-lifetime in the original (Application::Init
0x2d5676 creates it at Application +0x50; there is no getInstance). `RetailWeaponManager` borrows its
`RetailWeaponObjects` (the step-2 manager's `RetailWeaponGameObjects`), so the session builds it at
step 9 and it lives as long as the world. `RetailDeviceTimer` counts from its own steady_clock epoch,
whereas os::Timer::getRealTime 0x1e0910 is gettimeofday wall-clock milliseconds as a u32: only
differences of the values are comparable.

OG-151 consolidation targets (parallel owners of the same state in the application): city_view.cpp
`CityStaticBatches` (`retailBatchCityStream(city, world, windowWidth)`, city_view.cpp:3400) is the
step-4 build; city_view.cpp:3965 `world.manager.node.farValue = 9000.0f` is step 5's
`setCameraFarValue`; vulkan.cpp:831 `batchClock` is a second steady_clock next to `RetailDeviceTimer`.

### The K01 bindings

| Step | Host method | Native owner |
| ---: | --- | --- |
| 1, 7 | `setDriverOption` | the application `RetailVideoDriverOptions::setOption` (also step 7's setOption(16, false) and setOption(16, true) at 0x2e001e, which RetailSessionHost::createSkyBox sends through the frontier; the word is 0x92 after step 7), ported from CCommonGLDriver::setOption 0x2c5a51 and CNullDriver::setOption 0x2bf775 (value: a nonzero low nibble clears bits 0..3, then `|= option`; otherwise `&= ~option`). The CNullDriver ctor 0x2c19a5 stores 0x12 at +0x100 (0x2c1a86); the CCommonGLDriver ctors do not touch it. The GL branch for `(option & 0x80) && !value` (vt+0x1d8, +0x544) throws; the load passes (128, true), (16, false), (16, true). |
| 1 | `realTime` | `RetailDeviceTimer::getRealTime` (the scene pools' clock: steady_clock ms since the timer's epoch, u32) |
| 1 | `setTargetFrameRate` | the application's Application +0x58 word |
| 3 | `loadCityVisual` | the next part of `loadCityAssets` (city_assets: cityparts.array, each WorldDescriptor, its scene and xref libraries); the descriptor's flags / objects / scene / additional path must be that part's |
| 4 | `buildCity` | `retailVisibilityCityWorld`, `retailBatchCityStream(city, world, windowWidth)` + `RetailBatchGrid`, `RetailVisibilityOctTree(roots, 20)` |
| 5 | `createAllSpawnInstances` | `RetailSpawnPointSystem::createAllSpawnInstances` 0x3065e5 |
| 5 | `setCameraFarValue` | `RetailCameraManager::node.farValue` of the application camera |
| 6 | `createNeighborTris` | `loadCityScene` of `santa_monica_heightmap.bdae`; its one mesh is the global heightmap |
| 6 | `loadArrays` | `loadCityNavigation` (city_assets' `nav_mesh_arrays.bin` reader, exposed by OG-186), the session's MATERIAL_TYPE_* table (all eight words), `RetailHeightTerrain(mesh, navigation)` |
| 6 | `contactListener`, `contactFilter` | the session's `RetailContactListener` / `RetailContactFilter` |
| 6 | `allocateVisibilityArrays` | `RetailVisibilityPass` (its five arrays) over the step-4 tree |
| 9 | `createPlayer` | `RetailWeaponManager` (Application +0x50 in the original; see the lifetime deviations), then `retailWorldLoadCreatePlayer` (OG-158) |
| 9 | `initWeaponManager`, `setWeaponManagerPlayer` | `RetailWeaponManager::init` 0x3312cd / `setPlayer` 0x331141 |
| 9 | `hasMinimap`, `followPlayerOnMinimap` | the application `RetailMiniMap` (CHudManager +0x88); 0x2e026e..0x2e0276: `minimap->followedObject (+0x44) = player`, held in `RetailWorldSession::followed` |
| 9 | `switchPlayerContext0` | `RetailPlayerObject::switchContext(0, false)` 0x301a75 |
| 10 | `itemValue88`, `registerForMapTracking`, `addWeapon` | `RetailItem::itemType`; `RetailMiniMap::registerForMapTracking` 0x329679 (icon = LevelObject +44); `RetailWeaponManager::addWeapon` 0x3315c5 |
| GSLoading | `setLoadingText` | the application `RetailMenuManager::setText(8, text, NULL)` 0x2e51fd |
| GSLoading | `clearTouchScreen` | the application `TouchScreenBase::clear` 0x34c399 |
| - | `RetailScenePoolTimer::getRealTime` | `RetailDeviceTimer` |
| - | CGameFactory / CCarFactory `constructScene` | `RetailColladaSceneFactory`: one `RetailActorLoadedResource` per name, a fresh `RetailActorScene` per call; CCarFactory adds the scene's CarFactory `RetailActorDeformationPipeline`, registered with `RetailVehicleSceneBindings` (the returned reference shares the composition's ownership). OG-235 / OG-246: both constructions end with the constructScene(true) 0x297d8d animator tail, `RetailColladaAnimatorDatabase::attachSceneAnimator` over the session's database ("Factory animator tail (OG-235)") |

The frontier's session-owned methods (steps 0, 7, 8, CleanNode, 11..13) forward to RetailSessionHost,
which never calls them through the frontier.

Native details found while binding:

* LoadArrays 0x319ed5 freads the eight material words into the MATERIAL_TYPE_* statics (GOT
  0x16e4 ROAD, 0x970 SIDEWALK, 0x21a8 PARK, 0x118c BUILDING_BASE, 0x3bc4 INTERSECTION, 0x2058 CLIFF,
  0x1380 WATER, 0x1cdc DEATH_WATER). The retail `nav_mesh_arrays.bin` gives road 1, sidewalk 0, park
  5, building 2, intersection 4, cliff 3, water 6, deathWater 7; the .data / .bss image is 0..7. Every
  consumer reads the statics at its call site. The former native constants (Character / NPC /
  Player buffer words, `RetailVehiclePhysicAttributes::materialCliff` / `materialWater`, the
  vehicle's `materialDeathWater`, `RetailSideMission::sidewalk`) are replaced by ONE runtime table,
  `RetailPhysicMaterialTypes` (retail_physic_material_types.h), owned by the session and filled by
  `loadArrays`. Character, NPC and Player globals and every canonical Vehicle (through
  `RetailCanonicalCreatorOwners::materialTypes`) are bound to it by the session; the application's
  `RetailSideMissionManager::bindMaterialTypes` is OG-151's to call. An unbound consumer (the existing
  fixtures, all of which run before LoadArrays) reads the immutable .data image.
  `retail_random_position.cpp` already reads `CityNavigation::materialBuffers[1]` (the file word).
* GSLoading::update passes its sprintf stack buffer (0x2e2c44) to MenuManager::setText, which keeps
  it as texts[8]; the session keeps the text alive until the next update.
* `loadCityAssets` also decodes each part's `_low.bdae`, which the original never loads; nothing
  reads it.

### Blockers (they throw, naming the original)

* `RetailLoadingHost::enterGame`: StateMachine::switchState<GS3DStuff> 0x2e2be9 = `new GS3DStuff`
  (0x2dc6d9) and StateMachine::_switchState 0x2d6649, which runs GSLoading::dtor 0x2e2c99
  (MenuManager::setText(7, -1) / setText(8, NULL), a static byte = 1, TouchScreenBase clear /
  enable) and GS3DStuff::ctor 0x2dbef9 (SoundManager::playEx of PlayerTest::getAmbientSound, K12;
  CHudManager::show, K11; TouchScreenBase::clear). The application state machine is OG-151's.
* `RetailLevelObjectFactory::constructNode` (CCarFactory only): CColladaDatabase::constructNode
  0x2971c9 with the car factory would need the CarFactory composition of a partial scene; no caller
  passes it. The CGameFactory construction is ported (OG-247, "CColladaDatabase::constructNode").
* CGameFactory / CCarFactory `constructScene` passes `RetailActorNodeFactory::gameFactory` /
  `carFactory` (OG-231): emitter, force, light and `billboard` SNodes construct; their unported
  runtime parts (PForce application, CLightSceneNode) throw when animated or drawn (ACTOR_SCENE.md).
  The retail load then stops in step 5 at the strict K22 `RetailSpawnPointHost::releaseName`.
  OG-201: the session composes the production K22 host (`RetailWorldSpawnHost`, SPAWN_POINT.md
  "OG-201"); CreateAllSpawnInstances releases the names and now stops at the first non-Character
  pool object's vt+0x80 clean, the K09 dependency `Vehicle::clean` 0x310dcd.
* The ContactFilter's jump-surface branch calls the SetCurrentJumpShape 0x31ccf1 handler (not reached during the
  load). Every PhysicAttributes that can enter a ramp owns a `RetailJumpController`: Vehicles since OG-274, Characters
  and Rockets since OG-644 (see "Characters and Rockets on Jump surfaces").

### Evidence (`retail_world_session`, `retail_world_session_assets`)

`tests/world_session.cpp`. Without assets: the driver option word against the disassembly above, the
device clock, the factory contract and the blockers. With assets, `RetailWorldSession` is built over
the retail data with test-only hosts for every other cluster: `tests/world_session_strict_hosts.h`
(generated by `port/tools/gen_world_session_strict_hosts.py` from the interface headers and host_inventory.json)
records every reach and throws, and a few rig answers (the values tests/retail_world_load.cpp gives:
the menu finds no txtLoading field, the vehicle / NPC scene operations over the session's own
factories, Fists for NPC::init, the Player's StepNineHost answers, the Boundary's step-7 texture /
sun / sky statements) let the load continue. Result:

* GSLoading runs 22 updates: steps 0..4 complete (9 city parts, 4,903 OctTreeAABB roots, 2,193
  tree nodes, 715 compiled batches; driver options 0x92, Application +0x58 = 100), at 81 percent.
* The first other-cluster method reached is K42 `RetailMenuHost::findText` (GSLoading's
  MenuManager::setText, before step 0); then, in step 5, K27 `setupItemSceneNode` / `wantedLevel`,
  K17 `animationScene`, K08 `constructAnimator`, `animatorTimeline`, `carSoundCallbacks`,
  `sceneOperations`, `rootRecord`, `texture`, `gameFactory`.
* The load stops in step 5 at the CGameFactory particle-scene blocker: `./p_smoke_00.bdae` (SNode
  `IrrPCloud01-node`), the first vehicle's smoke pool in Vehicle::setupSceneNode.
* Called directly afterwards on the partly loaded world: `setCameraFarValue`, `createNeighborTris`,
  `loadArrays` (MATERIAL_TYPE_* = 1 0 5 2 4 3 6 7), `contactListener` / `contactFilter`,
  `allocateVisibilityArrays` complete; step 7 (`RetailSessionHost::createSkyBox`) completes and
  leaves the driver option word at 0x92;
  `createPlayer` (the real PlayerTest) completes; `initWeaponManager` stops at K13
  `RetailWeaponHost::recordWeapon`; `setWeaponManagerPlayer` and `followPlayerOnMinimap` complete;
  `switchPlayerContext0` stopped at K04 `RetailPlayerObjectHost::freezeRunningScripts` (since OG-190 it runs the production Player host and stops at K32 `RetailWantedHost::meterResetTimer` through the production K02 boundary, below); step 10 over the
  loaded objects reads 91 Items and registers the 52 of itemType 3 on the MiniMap; `enterGame` throws
  its blocker.

The world-load and session oracles (`retail_world_load_assets`, `retail_session_assets`) are
unchanged: neither uses RetailWorldSession.

## Production session boundary (OG-191, cluster K02)

`world_host_boundary.h/.cpp` (library `opengangstar_session`) adds `RetailWorldSessionBoundary`, the
production `RetailSessionBoundary` and the BulletTraceManager's `RetailBulletTraceHost`.
RetailWorldSession builds it before its RetailSessionHost and passes it as `RetailSessionOwners::boundary`.

Composition in world_session.*:

* `RetailWorldSessionOwners::boundary` is gone. In its place are the application video-driver state
  `driver` (`RetailVideoDriverState`) and the boundary's other-cluster callees: `scriptGameWorld`
  (K28), `missionHost` (K30) and `wantedWorld` (K32).
* The session member is `boundaryHost`, declared after the loading host and before the session host,
  so it outlives the session host. The accessor is `RetailWorldSession::boundary()`.

The boundary borrows the files, the driver state, the application camera and lrand48 stream, the
session's `RetailActorGraph` and `RetailColladaAnimatorDatabase`, the step-3 `CityAssets` slot, the
`GS3DStuff::playerTest` slot and the PlayerTest +428 context word.

### The K02 bindings

| Method | Native owner (original) |
| --- | --- |
| `texture` | `RetailVideoDriverTextures::getTexture`: CNullDriver::getTexture 0x2bf629, then CTextureManager::getTexture 0x2b8665. The name is getAbsolutePath, as retailOpenPath natively. findTexture of that name. If no file opens, NULL, nothing added and nothing cached. Otherwise loadTextureFromFile (native readTexture) and addTexture. The identity is the index + 1. OG-535: a stream the native decoder rejects is NULL ("Could not load texture", 0x2b8758), nothing added; a loaded name joins the process's texture load order (`recordCityTextureLoad`). |
| `sunPosition` | step 4's `city->getSceneNodeFromUID("sun_dummy-node")->getPosition()`: a depth-first search of the decoded city parts in loadCityPart order, then the SNode translation. NULL throws: the sky ctor dereferences it. |
| `attachSkyBox` | a root child with `retailSkyBoxRelative()` (setRotation(quaternion::set(-pi/2, 0, 0))). |
| `addSunGlowBillboard`, `attachSunGlow` | addBillboardSceneNode(NULL, ...) makes a root child. The active camera's addChild then moves it under the camera. The values are the session's `RetailSunGlow`. |
| `playerContext` | PlayerTest::GetPlayer 0x300dc9 reads `PlayerTest::s_player` (.bss 0x4b80e8, set by the ctor). The method returns +428, the session's context word, and throws before step 9. The retail Player's word is -1 after the ctor. |
| `createTrailMesh` | `retailTrailCreateMeshSceneNode`: Trail::CreateMeshSceneNode 0x348cfd. It makes a root child named "TrailMesh" with material type 25 and flags 256 off, 128 on, 16 off, 2 off. EAC_OFF; setVisible(false) is the trail's own state. Texture: getTexture("./trail.tga"). |
| `applyFog` | `RetailVideoDriverFog::setFog`: CCommonGLDriver::setFog 0x2c54d1, which runs CNullDriver::setFog 0x2bf7a5 (fields +0x104..+0x116). The GL calls follow. Linear: GL_LINEAR, start, end. Otherwise GL_EXP and density. Then the GL_FOG_HINT (pixel fog: NICEST, else FASTEST) and GL_FOG_COLOR, bytes 0..3 of the SColor times 0x3b808081. |
| `applyOrientation` | `RetailVideoDriverOrientation`: setOrientation3D 0x2c4625 (vt+0x1a4, +0x4c0) and setOrthoOrientation 0x2c460d (vt+0x19c, +0x4bc). Both are plain stores. |
| `scriptGameWorld`, `missionHost`, `wantedWorld` | the constructor dependencies (K28, K30, K32). |
| `decodePreloadSound` | blocker: SoundManager::_getSoundData 0x352f4d needs CSoundDataPool / CSoundDecoderMSWAV (unported). No retail Res.array entry has 0x100000, so allocBuffers never calls it (AUDIO.md). |
| `createBulletImpacts` | BulletTraceManager() 0x2f0f89. Its material `retailBulletTraceMaterial`: flags 2 / 256 off, type 13, flags 512 / 1024 off. Then eight `constructScene("./beretta_flash.bdae", true, &DefaultFactory)` 0x297e45 scenes. The GOT slot 0x4b4988 is DefaultFactory 0x4b6460, not CGameFactory. constructScene(bool) 0x297d8d adds constructAnimator() const to the scene root. Each scene gets setVisible(false) and goes to `RetailActorGraph::attachActor`. |
| `bulletTraceHost` | `BulletHost`. lrand48 is the application `RetailRandom48`. The impact statements go to the scene root nodes. impactRestartTimeline (0x2f07de) takes the first animator's timeline: setLoop(false), jumpTo(+0x10 startTime), then the callback `retailWepaonAnimCallback` (WepaonAnimCallback 0x330301: setVisible(false)) with the root as data. The list has no empty test; an empty list throws. The camera is CameraManager's node; it is parentless, so its absolute translation is its position. setMaterial / setTransform / drawVertexPrimitiveList become a `RetailBulletTraceDraw` for the renderer (`takeBulletTraceDraws`). |
| `attachBulletManager` | a root child. |

### Ported for K02

* **CPositionX / CPositionY.** `./beretta_flash.bdae`'s one animation animates
  `beretta_flash-node` translation X (SChannel property 2). Before OG-191 the library reader threw
  "Unsupported full animation track". constructAnimation 0x297495 cases 2 / 3 are
  animation_track::CPositionX / CPositionY (vtables 0x497600 / 0x4977b0). Their slots match
  CPositionZ's except getKeyBasedValue (0x2922d5 / 0x292319) and the Ex interpolation
  (0x28f54d / 0x28f5b9: v0 + t * (v1 - v0)), and those write lane +0 / +4 instead of +8. The changes:
  * `CityAnimationTransform::translationX / translationY` (city_assets.h), library tracks only;
  * `readCityAnimationLibrary`;
  * `components` / `applyRetailAnimationChannel` (retail_animation.cpp);
  * `RetailColladaAnimator` onBind / applyAt (retail_collada_animator.cpp).
* **`RetailTimeline::startTime()`.** It reads CTimelineController +0x10 for the restart.

### Evidence

* **Without assets** (`world_host_boundary`): setFog against its execution under Unicorn. The cases
  are retailSessionFog(0 / 20000 / -5000), an exp fog and a mixed one
  (`tests/world_host_boundary_oracle.inc`, generator `port/build/reviews/OG-191/fog_oracle.py`).
  Also checked: the texture-manager contract (cache, NULL, rejection), the
  depth-first sun search, the root / camera child statements, the trail nodes, the orientation
  stores, the bullet material and the blockers. The retail fog colour SColor(255, 255, 218, 160)
  reaches GL as (0.627, 0.855, 1, 1): GL reads byte 0 as red.
* **With assets** (`world_host_boundary_assets`):
  * backgroundTex.tga is 512x512, and sun_dummy-node is at (-70649, -88895.8, 7196.5);
  * ./trail.tga loads;
  * the eight beretta_flash scenes have 4 nodes and 1 animator each;
  * a BulletTraceManager frame ends with WepaonAnimCallback hiding impact 0 when its timeline ends.
* **`retail_world_session_assets`.** GSLoading still stops in step 5, at the strict K22
  `RetailSpawnPointHost::releaseName` (OG-231). Called directly on the partial world, these K02 steps complete on the production
  boundary:
  * steps 7 / 8 (sky over backgroundTex.tga / add-sun.tga, glow over add-glow.tga);
  * step 12 (bullet manager with 8 impacts, 4 trail meshes, fog, orientation);
  * a bullet frame;
  * step 13's allocBuffers.

  Step 11's loadScript runs on the boundary's playerContext and stops at its K28 dependency
  `RetailScriptGameWorld::playerSetAnimation`.

OG-151: vulkan.cpp `CityRender::sky` / `skyTextureState` / `sunGlow` / `sunAnchor` (prepareCitySky,
updateCitySky) duplicate the session's `RetailSkyBox` / `RetailSunGlow` and this boundary's nodes.
The renderer should read the following and delete its own copies:

* `RetailSessionHost::skyBox()` / `sunGlow()`;
* `RetailWorldSessionBoundary::skyBoxNode()` / `sunGlowNode()` / `trailMeshes()` / `bulletImpacts()` /
  `takeBulletTraceDraws()`;
* the driver state's textures (`RetailVideoDriverTextures::texture(identity)` gives the name and
  decoded image) and fog.

`RetailVideoDriverTextures` is the session's model of the one CTextureManager. vulkan.cpp
`CityRender::textures` (filled through city_assets `loadCityBresTexture`, the
updateExternalResources path) is a second, uncached texture path over the same files; both map a
decode failure to getTexture's NULL (OG-535). OG-151 merges the two into the driver's texture manager.
The session's SMaterial texture words (the ITexture pointers drawAll's sorts compare) have one owner,
`RetailTextureIdentities` (OG-535, HUD.md "OG-535"). It numbers names in the process's texture load order
(`cityTextureLoads`), which since OG-582 reports the city's BRES loads in the original's GS3DStuff::load step 3 order:
each part's image table, then its libraries, then the props_alpha requests, and never the `_low` scenes
(TEXTURES.md "OG-582"). Two diagnostic switches, unset in every normal run, restore earlier texture numbering:

* `OPENGANGSTAR_OG582_DECODE_ORDER_TEXTURE_LOADS=1` (`cityOg582DecodeOrderTextureLoads`, city_assets.h): the port's
  decode order for the city's texture loads, each district's scene then its low-detail scene, then every library
  (the OG-535 order, 47 city names instead of 45).
* `OPENGANGSTAR_OG535_FIRST_SORT_IDENTITIES=1` (`retailOg535FirstSortIdentities`, retail_batch_grid.h): OG-515's
  first-sort numbering, with no load order and an identity for every name (HUD.md "OG-535").

## Production Player host (OG-190, cluster K04)

`world_host_player.h` / `world_host_player_context.cpp`. `RetailWorldPlayerHost` is the single
production `RetailPlayerObjectHost` (HOST_INVENTORY.md: K04 is the facade owner of the Player host
interface). `RetailWorldSession` composes it at step 9 (`createPlayer`) before `RetailPlayerWorld`:

* `RetailWorldPlayerContext` (the K04 bodies) over the session's device timer, terrain, `s_world`,
  actor graph, anim_ingame globals, `RetailSessionHost` (ScriptManager, WantedLevelManager, the sky),
  the WeaponManager, the application `RetailMapState` and the Player's context word;
* the K03 `RetailWorldPlayerTargets` (the session's one `RetailLockInstance`, Lock::s_lock, built by the
  `RetailWorldSession` constructor and shared through `lock()` with every Lock consumer; the original
  frees it with Lock::clean 0x2fd055 at GS3DStuff::unload 0x2dea0c / tearDown 0x2df4c6, natively with the
  session; and a
  `RetailWorldTargetCamera` over the application camera and `RetailSessionHost::playerCameraHost`);
* the K13 `RetailWorldAchievements` part and the K05 / K06 / K07 / K11 / K12 part interfaces
  (`RetailWorldPlayerParts`, borrowed through `RetailWorldSessionOwners`).

What PlayerTest::switchContext 0x301a75 reaches, with its native body:

| Callee | Native body |
| --- | --- |
| ScriptManager::freezeRunningScripts(0, ctx) 0x33e9c1 / unlockFrozenScripts 0x33ecc1 | `RetailSessionHost` -> `RetailScriptExecution` (VM); the +8 loaded count is 0 before loadScript (ctor 0x33cfb9), so both loops run zero times at step 9 |
| WantedLevelManager::getInstance 0x2dba05 ()->resetWantedLevel 0x342f7d | `RetailSessionHost::resetWantedLevel` |
| constructScene(name, &DefaultFactory) 0x297ddd | one `RetailActorLoadedResource` per name, a fresh `RetailActorScene` (no billboard selection; emitters throw) |
| Character::bindAnimation 0x2f23fd | `RetailActorAnimationHost` + `RetailActorAnimationBinding` over the Player's clock / flags |
| GS3DStuff::SetMaterialFiltering 0x2dc4a9 | ported: per material, the layer-0 ITexture +0x24 / +0x25 / LOD bias +0x2c / dirty +0x38 (ITexture ctor 0x2b81a5 values 1 / 1 / 0.0 / 0xff), recursive |
| GS3DStuff::SetCulling 0x2dc079 | ported: ISceneNode::setAutomaticCulling 0x272a31 (+0x120), recursive, on `RetailActorSceneNode::setAutomaticCulling` |
| Box2DUserInfo(this, FindAMesh(scene)) | `RetailActorPhysics::rebindLiveMetadata` with a `RetailActorCollisionBinding` (root, `findMesh`) |
| CHudManager::switchWeapon(int) 0x323d19 | `retailHudSwitchWeapon` over the K11 weapon view |
| CHudManager::showCash 0x3237e1 / retroEffect 0x3235fd | the K11 `RetailPlayerHudPart` |
| the sky block (getSkyBoxTexture 0x2dad1d, getSkyBox 0x2dad09, setSkyColor 0x2dbac9, notifyMaterialChanged 0x217305 = `bx lr`) | `retailSwitchContextSky` (retail_sky.h) |
| Map::getInstance 0x2dbb59 ()->setMap 0x328b41 | the session video driver: `RetailVideoDriverTextures::removeTexture` (CNullDriver::removeTexture 0x2c071d, vt+0x7c) of the old Map +0, `getTexture` (vt+0x54), then `RetailMapState::setMap` |

The node culling word is `RetailActorSceneNode::automaticCulling` (+0x120; unset until a store, the
construction value is not modelled). The ITexture filter words belong to the texture object, whose
native owner is the video driver's `RetailVideoDriverTextures::Texture` (OG-191, world_host_boundary.h);
the K04 part keeps them by texture name (`textureFilter`). The draw path does not read them: they give a loaded
texture no other state (OG-758, TEXTURES.md "Texture parameters").

Evidence: `world_host_player_assets` runs the session to step 9 with rig answers for the other
clusters and checks the real switchContext 0 -> 1 -> 0: the original callee order, the constructed
scenes, culling 2 on all 34 nodes of each Player scene, the stored filter values, the rebound body user
data (FindAMesh `pthug-mesh-skin` / `pthug_jail-mesh-skin`), the sky texture and colors, the city /
prison Map. Context1 stops at `CHudManager::switchWeapon(0)`: WeaponManager::init stopped at the K01
`constructNode` blocker (`gun_rpg-node`) before the Context1 weapon list; the remaining Context1
bodies are called on the part directly. `retail_world_session_assets` (strict parts): `createPlayer`
completes with no other-cluster reach (Lock::getInstance and the target camera are production), and
`switchPlayerContext0` now stops at K32 `RetailWantedHost::meterResetTimer` (the K02 boundary is
production since OG-191; its wanted world is the K32 dependency).

## Production composition (OG-239)

`RetailWorldSession` now owns one instance of each finished production part of the other clusters and
feeds it to every part that takes it. Before OG-239 the session borrowed these parts (or rig instances
of them) through `RetailWorldSessionOwners`.

| Cluster | Session member / accessor | Built over | Fed to |
| --- | --- | --- | --- |
| K03 (OG-187) | `RetailWorldLevelObjectTargets` / `levelObjectTargets()` | the K17 facade's `player()`, `lock()` (Lock::s_lock) | the world loader's `targets` and `highlights` (RetailLevelObjectWorld) |
| K03 (OG-187) | `RetailLockExplosionTargets` / `lockExplosionTargets()` | `lock()` | the K15 facade's `lockTarget` / `lockClearTarget` rows |
| K11 (OG-189) | `RetailWorldHud` / `hud()`, `RetailWorldPlayerHud` / `playerHud()` | the application `RetailHud`, `hudInCutscene` (bIsInCutscene 0x4b67b0), `hudControls` (K25); a `RetailWorldHudSessionPlayer` over `GS3DStuff::playerTest` and the step-9 Player host | the K04 Player host's HUD part and `RetailWorldPlayerContext`; the WeaponManager is bound at step 9 (`bindWeaponManager`); the K14 facades' `toggleWeaponSelector` and `RetailPlayerWeaponHost::hudSwitchWeapon` rows |
| K11 | `RetailHud::minimap()` / `map()` | - | step 9 / 10 MiniMap calls (`hasMinimap` is true: RetailHud builds its MiniMap), the K28 world's `displayOnMinimap`, the K04 `Map::setMap` |
| K13 (OG-188) | `RetailAchievementState` / `achievementState()`, `RetailWorldAchievements` / `achievements()` | `readRetailAchievements(files)`, `RetailWorldLoader::gameLoadedWord()` | the K04 Player host (`recordDamage`), the K28 world (per call), the K08 / K14 / K17 / K27 facades' K13 rows |
| K09 (OG-197) | `RetailWorldVehiclePhysics` / `vehiclePhysics()` | `spawnAi` (K21), `spawnSeats` (K20), `vehicleAttributes` (K45), the session host's EventManager and TrailMgr, `playerTest`, the device clock, `random` | the K22 host's vehicle and physic callees; the K08 facade's 13 K09 rows |
| K22 (OG-201) | `RetailWorldSpawnHost` / `spawnHost()` | (unchanged) | `RetailSpawnPointSystem` |
| K28 (OG-192) | `RetailWorldScriptGame` / `scriptGame()` | a bound `RetailWorldSessionScriptGameOwners`, `files` (the save directory), the HUD MiniMap, `failureCutscenes`, `playerWeapons` (K14), `playerRespawn` (K04) | the K02 boundary's `scriptGameWorld()` |

### RetailWorldSessionOwners

Removed: `targets`, `highlights` (K03), `minimap`, `map`, `playerParts` (with its K11 `hud`),
`achievements` (K13), `spawnDependencies` (K09 / K20 / K21), `scriptGameWorld` (K28).

Added: `hud`, `hudInCutscene`, `hudControls` (the application's CHudManager), `failureCutscenes`
(GSFailure::s_bCutscene*), `spawnAi` (K21), `spawnSeats` (K20), `vehicleAttributes` (K45),
`playerFrame` / `playerVehicle` / `playerScript` / `playerSound` (K05 / K06 / K07 / K12, the former
`playerParts` without its HUD part), `playerWeapons` (K14) and `playerRespawn` (K04 Respawn). `files`
is a `ResourceFileSystem` (SaveGame::GetDefaultFilename reads its save directory).

What the owners still carry: the application owners, the facades whose other methods are unported
(K08 vehicle, K14 weapon / weapon manager, K15 explosion, K16 rocket, K17 character / NPC, K23 contact,
K25 control, K27 kinds, the weapon reload sound) and the unported dependencies of the session's parts
(K05 / K06 / K07 / K12 Player parts and combat view, K14 Player weapons, K20, K21, K30, K32, K45, K04
Respawn, the jump-shape handler). Each is a constructor dependency; nothing is defaulted.

### Order and lifetimes

* The K13 state reads the loader's `s_bGameLoaded` word, so it is built after (and declared after) the
  `RetailWorldLoader`. The K28 world is built before the K02 boundary, which is built before the session
  host and the loader. K28 therefore resolves AchievementManager per call:
  `RetailScriptGameOwners::achievements()` (production: `RetailWorldSession::achievements()`), and
  `RetailScriptGameWorldOwners::achievements` is gone.
* The HUD is built in the constructor, before the step-9 Player host borrows its K04 adapter. Its
  vehicle-metatype read (CDrivingHud::show) resolves the Player host at the read (a new
  `RetailWorldHudSessionPlayer` constructor that takes the host lookup).
* The K03 parts and the K09 part are built over `lock()` and before the K22 host / loader that borrow them.
* Native deviation (as before): the WeaponManager dies with the session; the application RetailHud's
  Ammo +0x38 keeps the last weapon `switchWeapon` stored, so the HUD must not draw a dead world's weapon.

### Header adjustments of the composed parts

* `world_host_script_game.h/.cpp`: `RetailScriptGameOwners::achievements()` (pure),
  `RetailWorldSessionScriptGameOwners::achievements()`, `RetailScriptGameWorldOwners::achievements`
  removed (the K28 bodies read `o.world.achievements()`).
* `world_host_hud.h/.cpp`: `RetailWorldHudSessionPlayer(player, std::function<RetailPlayerHost &()>)`;
  the reference constructor wraps it.

### Evidence (`retail_world_session_assets`, `world_host_player_assets`)

The world-session rig (tests/world_session.cpp) has no rig host for a method with a production body:
the K08 / K14 / K15 / K17 / K27 facades forward their K03 / K09 / K11 / K13 rows to the session's parts
(section "production rows of the facades"); the K03, K22 and K28 interfaces are no longer rig objects;
the application CHudManager is a real `RetailHud` over huds.bsprite and the save directory is a fresh
temporary one. The remaining rig answers are the K08 scene / texture / sound rows, the K17 NPC scene and
Fists weapon, K17 `inCinematic`, K27 `minimap` / `wantedLevel` / `setupItemSceneNode` (no production
facade), K42 `findText` and the null media backend (application seams).

* GSLoading: 22 updates, steps 0..4 complete, 81 percent; the load stops in step 5's
  CreateAllSpawnInstances at the first pool Vehicle's `Vehicle::clean` (the session's K09) at its first
  statement, the K21 `AIManager::getInstance` 0x2dbae9.
* Direct calls in original order: steps 5..8 complete; `createPlayer` completes; `createBulletManager`,
  `createTrailManager`, `setFog`, `setOrientation`, `loadMissions`, `allocSoundBuffers` complete;
  `loadScript` runs the production K28 `loadGame` (the Player's setAnimation("move_idle"), LoadAndApply
  of the empty save directory) and stops at resetGame's first statement, `ScriptManager::missionIdle`
  (Mission::idle), at K30 `RetailMissionHost::setText`; `initWeaponManager` passes Weapon::Load's
  AchievementManager row (K13, the session's) and stops at K14 `RetailWeaponHost::constructFlash`;
  `setWeaponManagerPlayer`, `followPlayerOnMinimap` complete; `switchPlayerContext0` passes
  resetWantedLevel on the session's K32 `RetailWorldWantedHost` (the application WantedMeter +80 / +76 = 0)
  and CHudManager::switchWeapon(0) on the session's K11 HUD, and stops at WeaponManager::swapWeapon's K14
  `RetailWeaponManagerHost::characterSceneNode`; step 10 registers 52 itemType-3 Items on the HUD MiniMap; the
  K28 world statements of resetGame after missionIdle run on the session's script game until
  `PlayerTest::switchWeapon(true)` reaches K14 `RetailWeaponManagerHost::characterSceneNode`, and the
  statements after it (context armor, the statics, lockAllWeapons, resetNumMissionStat) complete;
  `enterGame` throws its blocker.
* `world_host_player_assets`: switchContext 0 -> 1 -> 0 with the production CHudManager: the callee
  order loses the former K11 rig answers, and the HUD state (setWeaponAnim 15, Ammo +0x38 = the current
  weapon, showCash bit 15, RetroEffect) is checked on the application RetailHud.

Where it stops for OG-151: GSLoading (step 5, K21 AIManager), and the direct calls at K30
(Mission::idle), K14 (constructFlash, characterSceneNode) and the enterGame blocker.
K32 (OG-219) is composed by the session too: `RetailWorldWantedHost` over the session's K11 HUD and K13
achievements (built last, after the K13 state that reads the loader's word) is the boundary's
`wantedWorld` through a per-call forwarder; the session borrows only its K38 / K42 tutorial owners
(`RetailWorldSessionOwners::wantedTutorial`).

### K14 hosts (OG-210)

`RetailWorldSession` also composes the K14 hosts (world_host_weapon.h, WEAPON.md "OG-210"):
`RetailWorldWeaponHost` / `weaponHost()`, `RetailWorldWeaponManagerHost` / `weaponManagerHost()` and
`RetailWorldPlayerWeaponHost` / `playerWeaponHost()`.

* The hosts are built over `files`, the actor graph, the animator database, the CGameFactory, the
  device clock, `levelTables`, `weaponSound` (K12) and `playerCombat` (K05). The HUD, the
  achievements, `GS3DStuff::playerTest`, the Player's K03 targets and the session host's
  BulletTraceManager are resolved at each call.
* The Weapon host is fed to the canonical creators (the Weapon objects) and to the step-9
  WeaponManager. The manager host is fed to the WeaponManager, and the Player-weapons host to the
  K28 script game.
* The hosts are built before the creators and released after the loader's manager and the
  WeaponManager.
* `RetailWorldSessionOwners` loses `weaponHost`, `weaponManagerHost` and `playerWeapons`, and gains
  `weaponSound` (K12).

New stops in `retail_world_session_assets` and `world_host_player_assets`:

* `initWeaponManager` creates context 0's Fists. It then stops in the Beretta's Weapon::Load at
  `ISceneNode::addChild 0x273479` of the muzzle flash under `flash_dummy_gun-node`. That is a nested
  scene edge, which `RetailActorGraph` does not model. (Superseded by OG-244 below.)
* `switchPlayerContext0` completes. The Fists' swapWeapon resolves and empties the Player scene's
  childless hand nodes.
* K28 resetGame's `PlayerTest::switchWeapon(true)` completes, through Character::switchWeapon
  0x2f28ed on the Player (goToIdle), and so do the statements after it.
* `world_host_weapon_assets` also shows the K01 gap. The native CGameFactory scene has no
  `constructScene(bool)` 0x297d8d animator, so `./gun_camera.bdae`'s Weapon::Load stops at its
  `getAnimators` blocker.

### Nested scene edges (OG-244)

`RetailActorGraph` now models nested scene edges (SCENE_GRAPH.md). These are
`ISceneNode::addChild` 0x273479 / `removeChild` 0x2731f5 / `removeAll` 0x273b4d / `remove`
0x2728fd under any node. The edge's grab is held on the child, and transforms, visibility and
OnAnimate follow the parent chain. The K14 `RetailWorldWeaponHost` and the K17 blood puddle use
them.

New stop in `retail_world_session_assets`:

* Steps 0..8 still complete.
* At step 9, `initWeaponManager` creates context 0's Fists. In the Beretta's `Weapon::Load`, it
  constructs `./beretta_flash.bdae`, sets its flags, shows the gun, adds the flash under
  `flash_dummy_gun-node` (the nested edge), drops the construction reference and hides the flash.
* `Weapon::Load` then stops at `ISceneNode::getAnimators 0x272915 on the scene
  './gun_beretta.bdae'`. The original `CColladaDatabase::constructScene(name, CGameFactory)`
  0x297ddd adds the resource's animator to the gun scene's root through `constructScene(bool)`
  0x297d8d. The native CGameFactory construction (`RetailColladaSceneFactory::constructScene`)
  does not. This is cluster K01's (CGameFactory), not a scene-graph gap.
* The other direct step-9 rows are unchanged: `switchPlayerContext0`, K28 resetGame's
  switchWeapon, `loadScript` (K30) and `enterGame` (StateMachine).
* In `world_host_weapon_assets`, every retail gun's `Weapon::Load` passes its nested flash edge and
  stops at the same K01 `getAnimators`. The RPG still stops earlier, at `constructNode` 0x2971c9.
  The three `WeaponManager::swapWeapon` traces complete, through `setWeapon`'s `removeAll` and the
  gun's addChild under `r_h_weapon-node`.

### CColladaDatabase::constructNode (OG-247)

`LevelObject::Load` 0x317216 constructs a record that names an SNode (the RPG, metatype 123:
`./gun_rpg.bdae`, `gun_rpg-node`) with `CColladaDatabase::constructNode(scene, node, factory)`
0x2971c9. Its original path, verified from the disassembly:

| Address | What it does |
| --- | --- |
| 0x2971c9 | `CResFileManager::load(name, false, NULL)` 0x2aec78 (NULL: returns NULL). CResFileManager byte +0x18 saved and cleared, `CColladaDatabase(resource, factory)` on the stack (resource +4 refcount incremented when positive), `constructNode(const char*) const`, `~CColladaDatabase` 0x295fbc, byte +0x18 restored. No `constructScene(bool)` 0x297d8d: no `constructAnimator`, no root `addAnimator`. |
| 0x2970d0 | `constructNode(getNode(name))`. |
| 0x297084 | `getVisualScene(0)` 0x294e20 (library row 0 of SCollada +0x6c / +0x70, NULL when the count is not positive), then each top SNode (80-byte rows) through `getNode(name, SNode&)` 0x297030: `strcmp(SNode+0, name)`, then its children (+0x38 count, +0x3c rows). Depth-first, preorder, first match. |
| 0x296e6c | NULL SNode: NULL (no root is built). Otherwise factory `createScene` (vt+0x38, `CColladaFactory::createScene` 0x29d215: a CRootSceneNode), `constructNode(SNode, root)` 0x29692d (the per-node construction constructScene uses: createNode, TRS, instances, materials), root `addChild` (ISceneNode subobject +0x64, vt+0x6c = 0x273479), the node's `IReferenceCounted::drop` 0x1c5499, return the root's ISceneNode. |

Unlike `constructScene() const` 0x296dc0 there is no visual-scene container (constructVisualScene
0x296cf1) and no `CRootSceneNode::onPostLoad` 0x293da9: no `updateAbsolutePosition(true)`, no +0x1e0
box, no attachSkin / attachCameras / attachParticleSystems, and the root's +0x1d4 byte stays clear
(`addSkinnedMesh` 0x29e2e0 attaches a skin immediately only when it is set). The returned root
carries its construction reference (refcount 1); the subtree's top node's only reference is the
root's child edge.

| Native piece | What it is |
| --- | --- |
| `CityScene::visualSceneLibrary` | SCollada +0x6c / +0x70 row UIDs in library order (`readVisualScenes`) |
| `RetailActorScene::constructNode(resource, factory, uid)` | getNode over library row 0's decoded preorder range (nullptr when the library is empty or no SNode has that UID; an uninstanced row 0 throws), then the scene construction of that one subtree directly under a fresh root, without the onPostLoad statements |
| `RetailActorScene::postLoaded()` | the +0x1d4 byte: true after constructScene, false for a constructNode root |
| `RetailColladaSceneFactory::constructNode` | CGameFactory: the session's one load per name (shared with constructScene), `RetailActorScene::constructNode` with the gameFactory node factory, no animator tail; registered for `owner()`. CCarFactory throws (no caller) |

Still explicit throws: a skin controller inside the subtree (it would stay unattached without
attachSkin; that state is unported), CCarFactory's subtree composition, and a library visual scene
0 that no SInstanceVisualScene decodes. A missing resource is NULL in the original and throws
natively, as constructScene. No retail record reaches them.

Oracle: `port/build/reviews/OG-247/og247_construct_node.py` runs the original 0x2971c8 / 0x2970d0 /
0x297084 / 0x297030 / 0x294e20 / 0x296e6c and `drop` under unicorn over the relocated retail
`gun_rpg.bdae` and `gun_beretta.bdae` images (six SNodes at depths 0..2, a missing SNode, a missing
file) and writes `tests/retail_collada_construct_node_original.inc` (67 lines): the call trace, the
returned root and refcounts, and the authored subtree (UID, TRS bits, instances, bind_material
targets) of the SNode found. `retail_collada_construct_node_assets` constructs every case natively and
compares the tree, local TRS, mesh and material UIDs, the single child edge, the caller's sole
reference, no animator and no absolute update. `og247_weapon_oracle.py` (the OG-210 oracle with the
RPG's Load rows) regenerated `tests/world_host_weapon_original.inc`: the RPG's `Weapon::Load` (flash
dummy present, flash animator, no gun animator) matches its 10 original calls.

New stop in `retail_world_session_assets` (OG-247): steps 0..13 complete. Step 9's `initWeaponManager`
makes all ten context-0 weapons (the RPG over its constructNode root) and the Context1 list;
`switchPlayerContext0`, step 10 (Character init, 52 MiniMap registrations), step 11 (loadMissions,
loadScript, highlights, blood objects, setScriptPlayer, cameraEnterPlayerMode), step 12 and step 13
run with rig answers for the other clusters. GSLoading then counts 14..16 and, at 17,
`RetailLoadingHost::enterGame` stops at `StateMachine::switchState<GS3DStuff> 0x2e2be9: the
application state machine (_switchState 0x2d6649: GSLoading::dtor 0x2e2c99, GS3DStuff() 0x2dc6d9,
GS3DStuff::ctor 0x2dbef9) has no native owner.` `world_host_player_assets`: switchContext(1) now
completes (CHudManager::switchWeapon(0) over the Context1 weapon list).

### Application state machine (OG-249)

GSLoading and GS3DStuff are states of the application `StateMachine` (STATE_MACHINE.md). The decompiled
ai/StateMachine.cpp is compiled once, in `opengangstar_session`; the application owns the instance
(Application +0x40) and lends it as `RetailWorldSessionOwners::stateMachine`, with GSLoading's
application screen as `RetailWorldSessionOwners::loadingScreen` (`m_background`, `./splash.bsprite`, and
GSLoading::draw's three PaintFrame calls). `RetailWorldSessionOwners::kindsMenus` is gone: the K27 host's
shop menus push onto the same machine through `RetailApplicationStates` (each GS*Menu is unported and
throws naming its constructor).

| Session API | Original |
| --- | --- |
| `enterLoading()` | `switchState<GSLoading>` 0x2e7479: `RetailGSLoading` (ctor 0x2e2ce5: TouchScreenBase::disable, m_background, +4 = +8 = 0, setText(7, 0x5000)) |
| `update(double ms)` | one `StateMachine::update` 0x2d6369 (Application::_Update 0x2d4a38): GSLoading::update 0x2e2c09, then GS3DStuff::update |
| `RetailLoadingHost::enterGame` | `switchState<GS3DStuff>` 0x2e2be9: `RetailGS3DStuff` (GS3DStuff() 0x2dc6d9), GSLoading::dtor 0x2e2c99, ~GSLoading, GS3DStuff::ctor 0x2dbef9 over the session's owners |
| `~RetailWorldSession` | Application::Quit 0x2d4cd0's popState loop over the session's states, then GS3DStuff::tearDown 0x2df419's AIManager::getInstance / clean (0x2df424 / 0x2df426), GameObjectManager::Clear (0x2df432) and SpawnPoint::ClearAllSpawnInstances (0x2df4d4) before `delete playerTest` (OG-372); OG-380: every tearDown step in its order ("GS3DStuff::tearDown order") |

OG-372: a session that was never loaded tears down too, as Quit's tearDown does whatever the load reached:
the AIManager is built there if nothing built it (its attaches and the four detaches of clean stay within
the 200-entry pending queues), Clear skips a NULL s_gom (0x314fae..0x314fb2, 0x314fce), and
ClearAllSpawnInstances finds an empty pool. The K21 owner resolves Application +0x38 per call (AI.md), so a
later session's teardown never reaches an earlier session's released EventManager.

#### GS3DStuff::tearDown order (OG-380)

Application::Quit 0x2d4cd1: GSLoading::isGameLoaded (save), stopSoundThread, UnRegisterForUpdate(SoundManager),
AchievementManager::clear, `popState` while the StateMachine size is positive (0x2d4d0a..0x2d4d1a), then
GS3DStuff::tearDown (0x2d4d1c), then the Application owners (+0x3c, +0x34, accelerometer, TouchScreen, FileSystem,
CControlManager, CHudManager, WeaponManager, StringManager, EventManager...). `~RetailWorldSession` is the popState
loop and tearDown over the session's states and owners; the application owners outlive it.

GS3DStuff::tearDown 0x2df419 (492 bytes, llvm-objdump `--mcpu=arm1136jf-s` of the pinned libsanangeles.so), call by
call, and where `~RetailWorldSession` runs it:

| Call | Original | Native |
| --- | --- | --- |
| 0x2df424 / 0x2df426 | AIManager::getInstance / clean 0x3406a9 | explicit, `o.ai.clean()` (OG-372) |
| 0x2df432 | GameObjectManager::Clear 0x314fa0 (s_gom) | explicit, the loader manager's `clearLists()` |
| 0x2df436 / 0x2df43a | SceneNodeManager::getInstance / tearDown 0x3221ad | explicit, `scenePools->tearDown()` (OG-384). Each pool Node owns its scene's construction reference (Node D2 0x3215f1: remove, drop), as in the original. Only spawned, listed objects hold a pooled scene or highlight (LevelObject::disable 0x316e81, Character::OnDespawn 0x2f2a0d, Vehicle::OnDespawn 0x310f3a drop it), so Clear has deleted every holder; the s_spawnPool instances, playerTest and the WeaponManager's weapons (Load-constructed scenes) hold none, and a later SceneNodeManager::drop returns false (0x3219e6 bounds the id). GameObjectManager::Clear frees only the listed objects (GameObjectList::Clear deletes each, then `delete this`); the original has no GameObjectManager-owned object in no list. The native manager's objects in no list (rig states: an interrupted step-5 spawn) die with it, and its destructor aborts on one that still holds a pooled scene |
| 0x2df43e / 0x2df442 | ScriptManager::getInstance / tearDown 0x33fda9 (frees only) | member destruction: the K29 host's skip button, AnimObjects, ASprites; the session host's raceObject / missionObject / scriptExecution |
| 0x2df446 / 0x2df44a | MenuManager::getInstance / tearDown 0x2e6149 | not a session step: the application MenuManager (RetailWorldSessionOwners::menu) outlives the session; OG-385: vulkan.cpp's quit sequence releases the MenuRuntime after the session ("Application::Quit owner") |
| 0x2df44e..0x2df484 | lightsNodes: each `remove()` (vt+0x78), free the array | member destruction: `visibility` (light ids, no scene nodes) |
| 0x2df486..0x2df49a | freeGameData(root) 0x2dbfe5 (CollisionBodyDef game data) | member destruction: `collisionBodiesPart` |
| 0x2df49e..0x2df4b4 | sunNode->drop() | member destruction: the step-4 sun CityNode (cityScenePart / cityAssets) |
| 0x2df4b6 / 0x2df4ba | CameraManager::getInstance / clean 0x332011 | explicit and unconditional, `sessionHost->unloadCamera()` (OG-380; before, only while FollowCamera +0x24 was bound, after the Player) |
| 0x2df4be | PhysicAttributes::Clean 0x31e0c9 (heightmap arrays, s_heightmap->drop) | member destruction: worldNavigation, heightTerrain, heightmap |
| 0x2df4c2 | Character::cleanTimelineController 0x2f14c1 | explicit, `animationGlobals->clearSharedTimeline()` (OG-380) |
| 0x2df4c6 | Lock::clean 0x2fd055 | explicit, `lockInstance->clean()` (OG-380) |
| 0x2df4ca..0x2df4d2 | SafeDelete(sceneOcttree) | member destruction: `tree` (after the `pass` that borrows it) |
| 0x2df4d4 | SpawnPoint::ClearAllSpawnInstances 0x307029 | explicit (OG-372) |
| 0x2df4d8..0x2df4e8 | delete playerTest (vt+8), = NULL | explicit, `playerTest.reset()` |
| 0x2df4ea | PhysicAttributes::CleanWorld 0x319e51 | member destruction: listener, filter, physicsWorld (after every body owner) |
| 0x2df4ee..0x2df508 | s_TrailMgr->CleanUp 0x349149, delete, = NULL | explicit, `RetailSessionHost::deleteTrailManager()` (OG-380) |
| 0x2df50a | LevelObject::freeHighlights 0x316909 | member destruction: the session host's highlight tables |
| 0x2df50e..0x2df522 | Map::clean 0x328b11, CarSounds::Clean 0x35020d, SoundManager::clear 0x352751 | not session steps: application owners; OG-385: the ApplicationWorld's RetailHud (Map) and the application's RetailAudio (CarSounds, SoundManager; OG-679), released by the quit sequence after the MenuRuntime ("Application::Quit owner") |
| 0x2df526..0x2df590 | the five visibility arrays | member destruction: `pass` |

The test `retailNeverLoadedTeardown` (tests/world_session.cpp) pins the unconditional CameraManager::clean: the
application CameraManager is back in its ctor state after a never-loaded session is destroyed.

OG-384: the order of the camera clean, Lock::clean and the trail manager has no consequence the original makes
observable, so no test pins it (OG-380 review mutations M1, M2, M6):
- CameraManager::clean 0x332011 before `delete playerTest`: the camera D2s (FollowCamera 0x3332c1: its +0x24
  PhysicAttributes; Lock/Vehicle/FPS cameras: Camera D2 only) never read the Player, and PlayerTest D2 0x3015e5 only
  cleans its physics and removes its context nodes from the root; neither reaches the other.
- Lock::clean 0x2fd055 is `operator delete(s_lock)` with no destructor, and no D2 run after it in tearDown (spawn pool
  instances, PlayerTest, Character, LevelObject, Vehicle, NPC) calls Lock::getInstance, so nothing rebuilds s_lock.
- TrailMgr CleanUp / delete (0x2df4ee..0x2df508): the only later reader is ~Vehicle's FreeTrail loop (0x311636..
  0x311650), and every Vehicle is deleted before it (Clear, ClearAllSpawnInstances). A Vehicle with a live wheel trail
  dying later would reach FreeTrail 0x349054 `ldr r0, [r0, #0xc]` on the NULL s_TrailMgr; natively the NULL
  manager throws and ~RetailVehicle reports it with retailTeardownAbort.

tests/world_host_npc.cpp (OG-384) keeps the loaded world listed: its GameObjectManager::Clear check unlinks the world's
objects and links them back, and the NPCs it creates as a spawn does are listed before the teardown. The session's
Clear then deletes the world's Vehicles while playerTest lives (cleanupSounds stops nothing), so the teardown makes no
stopBig call; with ClearAllSpawnInstances after `delete playerTest` (M3) a pooled NULL-driver Vehicle would stop 123 /
106.

OG-380: tests/world_host_npc.cpp, world_host_player.cpp, world_host_side_mission_session.cpp and
retail_script_manager_draw.cpp destroy their sessions and applications. The main retail-run session of
tests/world_session.cpp stayed leaked (OG-385 destroys it, below): popState reaches GSBustedMenu::dtor 0x2e0f91 and GSBlockingTutorial::dtor
0x2e0cd1 (vt+0xc, before the vt+4 D0s 0x2e127d / 0x2e0edd, whose D2s 0x2e12a9 / 0x2e0f09 only store vtables), which
call MenuManager::showTexts 0x2e4161 (RenderFX::SetVisible("Texts", true) on MenuManager +0xbc, 0x2e4162..0x2e4172)
and ScriptManager::resume 0x33cffd (strb 0 at +0x4c). The original's +0xbc is the MyMenuFX MenuManager::setup
0x2e574d builds at Application::Init, so the original always has it. The production MenuFX is MenuRuntime's
(newmenu.swf), which a test can build (tests/world_host_menu.cpp), but that run's session takes the rig's
RigMenuHost RetailMenuManager as owners.menu from construction, and its K29 / K31 ScriptManager is a local of
retailFailureStates, unbound before it returns. Binding the MenuRuntime MenuManager changes every K42 row of the
run and the hideTexts stops retailFailureStates pins; that is a rig change of its own (follow-up).

#### The retail-run session destroyed; Application::Quit owner (OG-385)

tests/world_session.cpp's application MenuManager is the production one: `MenuRuntime` over newmenu.swf (the
Application rig builds it from the retail data, binds its TouchScreenBase / StateMachine and the application
SoundManager, `enterGame()`, and the main session's GSLoading::s_bGameLoaded word, as vulkan.cpp's ApplicationWorld
does). The K42 `RigMenuHost` rig answers are gone, and the expectations follow what the original does with a MenuFX:

| Check | Before (rig MenuFX) | OG-385 (production MenuFX) |
| --- | --- | --- |
| first other-cluster reach of the load | GSLoading::ctor's setText(7, 0x5000) StringManager::getString (K42 rig) | none before GS3DStuff::ctor's playBig (step 16), the only reach of the load |
| step 11 loadScript | 2 K42 findText (Mission::idle's setText(10 / 9, -1)) | no other-cluster reach; slots 10 / 9 hidden |
| s_failure block (K31 enterFailure) | stops at setText(2, -1) (no txtCutsceneDialog); the test pushes GSFailure | runs to its last statement, pushState<GSFailure>; hideDialogArrow on the MenuRuntime |
| GSBustedMenu::ctor | stops at hideTexts 0x2e4185 | hideTexts ("Texts" hidden), the CopBribe dialog, then push("CopBribe") stops at Menus::Confirm::GotFocus 0x2e8899 (Menus:: overrides not ported); OG-388: completes (below) |
| GSBlockingTutorial::ctor | stops at hideTexts | clear, pause, CHudManager::lock, then popAll(false) pops CopBribe and stops at Menus::Dialog::LostFocus 0x2e92b1; OG-388: completes (below) |

OG-388 ports the overrides those two stops named, and every MenuFX callee the two ctors then reach, in
menu_runtime_fx.cpp over the existing RetailMenuFX / RetailRenderFX owners: Menus::Confirm::GotFocus 0x2e8899
(Menus::Dialog::GotFocus 0x2e8879, MenuManager::clearFocus 0x2e44ed), Menus::Dialog::LostFocus 0x2e92b1,
Menus::Confirm::Notify 0x2e7591 (reached from LostFocus' SetListener(NULL) with message 0),
Widgets::Confirm / Widgets::ConfirmPayment::UpdateLocalization 0x2edec1 / 0x2edfbd (MenuManager::push's
UpdateLocalization), and Menus::BlockingTutorial::GotFocus 0x2e9229 / LostFocus 0x2e94b9 / Notify 0x2ea3b9 with
Widgets::BlockingTutorial::UpdateLocalization 0x2ef8c5. retailFailureStates now pins both ctors without a stop:

| After | MenuFX stack | Fields |
| --- | --- | --- |
| GSBustedMenu::ctor | depth 1, CopBribe (+0x64 = 1, shown, +0x50 = 1) | GSBustedMenu +8 = 0, +4 cost = 0; widget 0x1c shown, enabled, listener CopBribe, +0x14 = 0x305f, +0x1c = 0, +0x18 = -1; CopBribe +0x6c = 0 (not confirmed); controller 0 unfocused; "Texts" hidden |
| GSBlockingTutorial::ctor | depth 1, BlockingTutorial (+0x64 = 1, +0x50 = 1); CopBribe popped (+0x64 = 0, +0x50 = 2) | GSBlockingTutorial +4 = 0; widget 0x1c hidden, no listener; widget 0x18 shown, enabled, listener BlockingTutorial; HUD locked; "Texts" hidden |

The edit-text contents SetText writes (the CopBribe message with its formatAmount price, the tutorial texts) are
not read back by the test: MenuRuntime has no text-value reader. tests/menu_runtime_fx.cpp checks those writes
over its fake RenderFX.

The GSBlockingTutorial push runs Widgets::Tutorial::UpdateLocalization 0x2ef6f5 over the MenuManager tutorial ids, so retailFailureStates sets them first as every original push does (Script::execute's blocking ShowTutorial 0x339dbc, _processWantedLevel 0x342e05's (0x3080, 0x3081)); with the ctor's -1 pair the original StringManager::getString 0x34bb5d indexes past its sheets. A NULL getString stops only where the original reads it: RenderFX::SetText 0x3eebd0 on a found edit text (tu_string 0x2e41f1 strlen()s it); a missing field skips it, and Widgets::ConfirmPayment's sprintf formats it as bionic's "(null)". Widgets::Confirm's "%s.<part>" paths past its 0x80-byte buffer and Widgets::ConfirmPayment's message past its 0x400-byte buffer stop (the original overruns the stack guard).

The K29 / K31 ScriptManager binding (`FailureScriptManager`) is the application's singleton: retailFailureStates
returns it and it stays bound (also after the unbound-ScriptManager check, which restores it) until the session is
gone. `retailRunTeardown` then deletes the session: Application::Quit's popState loop pops GSFailure,
GSBlockingTutorial (dtor 0x2e0cd1), GSBustedMenu (dtor 0x2e0f91) and GS3DStuff; afterwards ScriptManager +0x4c is 0
(resume), "Texts" is visible (showTexts), the HUD is shown and unlocked. The application is deleted next, before the
second application of retailLoadedTeardown builds its MenuRuntime. That construction is the first GameSWF player after
the last one died, which faulted (SIGSEGV / heap corruption 0xc0000374, Release and Debug) in the fetched GameSWF:
`~player` at `s_player_count == 0` deletes the builtin method maps without clearing their pointers (the next
`standard_method_map_init` added into a freed map) and empties the tag loader table while
`ensure_loaders_registered`'s `s_registered` stays set. cmake/GameSWF.cmake patches both (OG-385 review); the test
order pins it.

Application::Quit 0x2d4cd0 owner (vulkan.cpp `quitApplication`, after the Win32 message loop; the retail-session
opening smoke also runs it after its recorded frames, "Retail session quit: ..."), in Quit's order:

| Original | Native |
| --- | --- |
| 0x2d4cda isGameLoaded, SaveGame::SampleAndSave unless Mission state 4 (0x2d4dfc..0x2d4e26) | OG-739: `RetailApplication::saveOnQuit`, when the window is closed (after `Application::Pause`, as on Android) or Windows ends the session |
| 0x2d4ce6 stopSoundThread 0x2d4440, 0x2d4cf4 UnRegisterForUpdate(SoundManager) | OG-679: `RetailAudio::stopSoundThread` on the application's RetailAudio; its update is a call of ApplicationWorld::update |
| 0x2d4cfe AchievementManager::clear 0x345e54 | documented gap: RetailAchievementState is the session's, released with it |
| 0x2d4d0a..0x2d4d1c popState loop, GS3DStuff::tearDown | `ApplicationWorld::quit()` (~RetailWorldSession); the legacy CityRender is released here |
| tearDown 0x2df44a MenuManager::tearDown 0x2e6148 | `RetailApplication::bindMenu(nullptr)`, then the MenuRuntime's destructor (after the session's remaining steps, which natively run with the MenuRuntime alive) |
| tearDown 0x2df514 Map::clean, 0x2df518 CarSounds::Clean, 0x2df522 SoundManager::clear | `applicationWorld.reset()`: RetailHud (its RetailMapState; OG-407: its +0 `texture` holds the driver texture the switch-on Map::setMap loaded, and Map::clean's removeTexture(+0) is not modelled: the texture ends with the application driver), then `stopAll` (appDeinit's nativeStopAllSounds) on the application's RetailAudio, which ends with presentImages' locals (OG-679) |
| 0x2d4d20.. the Application owners, Vehicle::UnRegisterCarSoundsCallbacks, the device, FileManager::Destroy | presentImages' remaining locals as it returns |

The MenuRuntime is now declared before the ApplicationWorld that borrows it, so an exception out of presentImages
also destroys the world first (before, ~ApplicationWorld reached a destroyed MenuRuntime).

`RetailWorldSession::update()` became `update(double ms)`: callers call `enterLoading()` once first.
GSLoading's +4 / +8 words stay in the session's `RetailLoadingState` (documented deviation, they outlive
the 12-byte state).

New stop in `retail_world_session_assets` (OG-249): steps 0..13 complete as before; the first
other-cluster method is now GSLoading::ctor's `MenuManager::setText(7, 0x5000)` (K42
`RetailMenuHost::string`, StringManager::getString, rig answer). At 17 the update switches to GS3DStuff
(returns true): `s_bGameLoaded` = 1, GSLoading is deleted, GS3DStuff::ctor plays the Player's ambient
sound (looping, the K12 part's bracketed playEx down to the rig media backend's `playBig`), shows the
HUD and clears the touch screen; the application machine's top is GS3DStuff (not drawable: +0x15 = 0).
The next update runs `GS3DStuff::update 0x2e078d` (OG-250, STATE_MACHINE.md): s_vehicle NULL,
SceneNodeManager::update, the clock and CameraManager::getCamera run; SpawnPoint::UpdateSpawnCenters
0x307101 asks the K22 spawn host's `playerVehicle`, PlayerTest::getVehicle 0x301231 asks
ScriptManager::isInCinematic 0x33d04d (OG-205: the session's K07 RetailWorldPlayerScript), and the stop
is the GameObjectManager pass's `GS3DStuff::checkForDespawn(LevelObject*)` 0x2dd0c1. GS3DStuff::draw (Lock::render 0x2fd291) was also
unported (native since OG-347).

## CityRender's Vehicle::Load scene block (OG-610)

`CityVehiclePhysics::loadScene` (city_vehicle_physics.cpp) is the CityRender stand-in for Vehicle::Load 0x30ff41's
non-pooled scene block (0x31016a..0x310394). The world session's host runs the whole block
(`RetailVehicle::loadUnpooledScene`, OG-273).

OG-610 adds the door statements to the stand-in. `v.loadDoorNodes(scene)` (OG-606) now runs at their Load position:
after the door animators, before +324.
- 0x3101de `getSceneNodeFromUID("dummy_door_front_left-node")`, `str` +316 at 0x3101e8.
- 0x3101ee `getSceneNodeFromUID("dummy_door_front_right-node")`, `str` +320 at 0x3101f8.
- A missing dummy stores NULL. There is no NULL test in the original.

The +316 / +320 words are now the one source of the doors:
- `retailDrivingDoorNode` (world_host_controls_drive.h) returns the word. Its UID lookup fallback is gone.
- `CityVehiclePhysics::seatFrame` (Character::positionInVehicle's door) reads the word. Its UID lookup fallback is
  gone.

No output moved. Before OG-610 both readers fell back to `root.findUid` of the same UID on the same scene (+16), so
they returned the same node the word now holds. No other reader of +316 / +320 reaches a CityRender car:
- the default path's `Vehicle::isDoorClear` hosts (city_view.cpp, vulkan.cpp) are proximity only and do not call
  `RetailVehicle::isDoorClear`;
- the K20 NPC door rows (`RetailWorldNpcVehicle::leftDoor` / `rightDoor`), the K04 player frame door, the NPC
  combat binding, the player script's positionInVehicle and the player vehicle's moveToDoor / nearestDoor
  (world_host_player_script.cpp, world_host_player_vehicle.cpp) read world-session Vehicles, whose Load is
  `loadUnpooledScene` or the pool grab.

### Tracked gaps: the block statements the stand-in still skips

Addresses are from `llvm-objdump --triple=thumbv6 --mcpu=arm1136jf-s` of libsanangeles.so (sha256 b322b642...6ea8a).
String literals resolve through the GOT base 0x4b0048 (0x30ff4c `ldr r2, =0x1a00f0`, `add r11, pc` at 0x30ff54).

| Statement | ARM | Original effect | CityRender today |
| --- | --- | --- | --- |
| +908 rootRecord | 0x310164..0x310178 | ((+16 - 0x64) +0x28) +8, stored at +908 (the CarFactory morph) | not stored (+908 stays NULL); `rootRecord` is unreachable in this host |
| +760 / +764 door animators | 0x310188 / 0x310196 constructAnimator(+768 / +772), str 0x310190 / 0x31019e; addAnimator (+16 vt+0x7c) 0x3101a8 / 0x3101c4; drop 0x3101ba / 0x3101d4 | the door open / close animators on the scene root | not built (both words stay NULL) |
| +328 interior-node | 0x31020e, str 0x310216 | interior node for toggleInterior | not stored |
| +408 / +412 textures | 0x310224 / 0x310238 (getVideoDriver vt+0x54 getTexture "./car_texture.tga" / "./car_texture_damage.tga"), str 0x31022c / 0x31023e | repair / damage textures | not loaded (`texture` is unreachable in this host) |
| +416 repairMaterial | 0x310244 getSceneNodeFromUID("car_body-mesh-morpher-skin"), str 0x31024e | the skin again, as the repair material node | not stored |
| +672 shadow block | 0x310254 "shadow-node", str 0x310258; getChildren 0x31025a and vt+0xec setRenderingLayer(1) 0x31026e; SetColor 0x310282 / 0x310296 / 0x3102aa / 0x3102be; SetMaterialFlag 0x3102ca / 0x3102d6 / 0x3102e0 | the shadow node and its layer, colours and flags | not stored; `setVisible(shadow)` returns and `hasNode` answers false |
| finishLoadScene tail | enableSkinning(false) 0x31039a, enableBackfaceCulling(true) 0x3103a2, toggleInterior(false) 0x3103aa, getSceneManager vt+0x24 0x3103b6, getRootSceneNode vt+0x94 0x3103be, addChild(+672) vt+0x6c 0x3103c6 | scene state and the shadow under the scene root | `finishLoadScene` is empty (its comment: the car draws from its actor, vehicleTransform). |

The stand-in already runs +316 / +320 (OG-610), +324 (0x3101fe, str 0x310208), +676..+688 (0x3102ea..0x310376,
str through 0x310380) and +692 (0x310386, str 0x31038e). The flags4 bit 0 CreateBody (0x310390..0x310394,
0x31046e) is RetailVehicle::load's.

## The player's b2Body and Character::CheckDestination on CityCharacterBody (OG-612)

Addresses are from `llvm-objdump -d --mcpu=arm1136jf-s --triple=thumbv6-none-eabi` of libsanangeles.so; dumps in
`port/build/reviews/OG-612/arm/`.

PlayerTest::Update calls `Character::CheckDestination` 0x2f2135 at 0x304f5a with `r0 = PlayerTest + 4` (the
Character sub-object), outside a cinematic or with flags240 0x1000 (0x304f46..0x304f56); the cinematic branch
0x305050..0x30505a copies the destination (+0x60..+0x68) to adjustedDestination (+0x6c..+0x74) and leaves +0x78.
CheckDestination zeroes its hit / adjusted temporaries (0x2f2136..0x2f2146, the literal 0 at 0x2f2180) and calls the
three-output `LevelObject::canGoToPoint` 0x317fb5 (`bl` at 0x2f2150), not the point overload 0x318be5 (that one is
the car button's door test, `RetailVehicle::canGoToPoint`). Clear: +0x74 = 1 and adjusted = destination
(0x2f2158..0x2f2168); else +0x74 = 0 and adjusted = the call's adjusted output (0x2f216e..0x2f217c). Character
offsets: destination +0x5c, adjusted +0x68, reachable +0x74. `Vehicle::CheckDestination` 0x309429 is a separate
function (destination +0xf8) over the same canGoToPoint.

canGoToPoint 0x317fb5 is one LevelObject body. It reads the object's s_type through the +0x24 byte (0x317fdc..0x317fe4:
category 3 margin 1.5 m, 5 or 8 margin 0.5 m, else 0), GetPosition (vt+0x30, read at each use), the PhysicAttributes
index through +0x18 ->[0] (0x31821a..0x31821e, for a category-0 shape's group test only) and compares each shape's
Box2DUserInfo owner with `this` (0x318246..0x318252). A Character, the player included (s_type 8), takes the same body
as a Vehicle. The native body is `retailCanGoToPoint` (retail_steering, OG-017), already shared by
`RetailCharacter::checkDestination`, `RetailVehicle::checkDestination` and the actor controller; no second copy.

OG-612 adds:
- `retailCheckDestination` (retail_steering): CheckDestination 0x2f2135 over that body (zeroed outputs, the reachable
  / adjusted selection).
- `CityCharacterBody::collisionBody()`: the Character's b2Body (PlayerTest +184 for the player), NULL once the world
  went. It replaces OG-602's owner search in `CityPlayback::playerDoorClear` (follow-up, city_view.cpp).
- `CityCharacterBody::checkDestination(position, destination, adjusted)`: the body's owner as the LevelObject (its
  category, the identity the filter skips), `position` = GetPosition (its Z stored as the owner's positionZCm, as
  RetailVehicle's steering actor does), the PhysicAttributes index = the shape group - 1. A body with group 0 has no
  PhysicAttributes index bound yet and throws (port-side guard: retail initPhysic always allocates PhysicAttributes,
  0x2f45ea..0x2f45fa, and its group is the index + 1 for the player and NPCs alike, 0x2f4580..0x2f458a; a NULL +0x18
  would fault at 0x31821c on the first category-0 shape).

CityRender does not call `checkDestination` yet: `feedCityPlayerDoorAnimation` (vulkan.cpp) still stores
adjustedDestination = destination in both branches (OG-602 deviation 1). The call-site wiring is a follow-up for the
vulkan.cpp / city_view.cpp owner (`port/build/reviews/OG-612/notes.md`). No output moved.

## OG-615 shared: one body for Character::CheckDestination

`RetailCharacter::checkDestination` (retail_character.cpp) and `RetailDirectPlayerController::checkDestination`
(retail_actor_controller.cpp) now call `retailCheckDestination` (retail_steering, OG-612) instead of each carrying a
copy of Character::CheckDestination 0x2f2135. With `CityCharacterBody::checkDestination` that is one body for 0x2f2135.
`RetailVehicle::checkDestination` keeps its own: Vehicle::CheckDestination 0x309429 is a separate ARM function.

GetPosition's Z: CheckDestination itself stores nothing before the call (0x2f2136..0x2f2150: zeroed temporaries,
r1 = this+0x5c, `bl 0x317fb4`). canGoToPoint 0x317fb5 calls GetPosition (vt+0x30) itself and uses its Z as the start
height: `destination.z - GetPosition.z` for the direction it normalizes (0x3180c8..0x3180d0, normalize 0x3180f0) and
`(destination.z - GetPosition.z) * fraction + GetPosition.z` for the hit output (0x318406..0x31846e). The native query
reads that Z from the owner's `positionZCm`, so both callers now store GetPosition's Z there first, as RetailVehicle's
steering actor and CityCharacterBody already do. Before, they left `positionZCm` stale, and the query started at the
wrong height. The live contact filter does not read `positionZCm` (it calls the owner's live GetPosition), so the store
has no other effect.

Tests: `destinationHeight` (tests/retail_actor_controller.cpp) and `checkDestinationUsesGetPositionZ`
(tests/retail_character.cpp) put a wall 500..600 cm high in the Character's own PhysicAttributes group. From
GetPosition Z 550 the wall blocks, and adjusted is canGoToPoint's adjusted output. From Z 0 the segment passes under
the wall, so the destination is reachable. Dropping either Z store fails its test. No runtime output moved: all
run220.sh smokes match the a7cf11f references apart from frame timing lines.

## OG-614 shared: Character::updateAnimation has one body

Character::updateAnimation(float) 0x2f3489 now has one body, `retailCharacterUpdateAnimation(RetailCharacterAnimationHost &,
float)` in retail_character.cpp. `RetailCharacterAnimationHost` (retail_character.h) names the Character words the
function reads and writes: the clock, AnimationInfo +168 (bound or not), the bound root's translation channel, the +164
animator, +180 (the body is present or not), sceneNode +16's absolute transformation (read only on the velocity path),
the body's WakeUp and linear velocity, +156, and the root's setPosition.

The world session's copy in world_host_npc.cpp is now only a host. `retailCharacterUpdateAnimation(RetailCharacter &,
RetailActorAnimationBinding &, float, RetailAnimationPoseEvaluator *, b2Body *)` checks that the binding drives the
Character's clock. Then `RetailCharacterBoundAnimation` runs the shared body. Both callers, RetailWorldNpcHost::updateAnimation
and RetailWorldPlayerFrame::updateAnimation, are unchanged. The clock arithmetic and the velocity arithmetic stay in
advanceRetailAnimation (ROOT_MOTION.md, which the 560-case ARM oracle covers). The shared body adds the steps around it.
Every step was checked against `llvm-objdump --mcpu=arm1136jf-s` (port/build/reviews/OG-614/arm/):

- 0x2f349a: +168 is NULL, so it returns true and reads nothing else.
- 0x2f34a6: the animation is -1, so it returns true.
- The velocity path needs all of these: advance > 0 (0x2f357a), +149 (0x2f3584), not +150 (0x2f359a) and +180
  (0x2f35b4). Only on that path does it read sceneNode vt+0x38 (0x2f35de).
- WakeUp (0x2f35b6..0x2f35dc) runs when the local dX or dY is not zero. The check comes before the matrix.
- The velocity goes into +0x40 / +0x44 (0x2f3656 / 0x2f3658).
- +156 is set to the root's Z (0x2f3678).
- root->setPosition(0, 0, 0) (0x2f368a).

The +150 directional branch (0x2f374c) reads the stored direction at +56 / +60. Nothing in the port owns that
direction, so advanceRetailAnimation still rejects the branch.

Tests:

- `updateAnimationSharedBody` (tests/retail_character.cpp) runs the shared body over a recording host. The expected
  values were worked out by hand from the listing:
  - A NULL +168 and animation -1 both return early.
  - A 90-degree yaw over a linear root returns -20 / 10 m/s, +156 = 5, and the root goes back to 0, 0, 0. It checks the
    host call order.
  - A Z-only root through a matrix that maps Z onto X gives 0.5 m/s without WakeUp.
  - Four cases off the path (no body, +149 clear, elapsed 0, rate 0) never read the scene node and write no velocity.
  - The NULL scene node on the path is a dereference.
  - A nonlooping clip's last frame samples end - 1.
  - +150 is rejected.
  - Mutation check: with an unconditional WakeUp, the test fails.
- `orientTowards` (tests/world_host_player_frame.cpp) also runs retailPlayerOrientTurn on each of its 9 ARM oracle
  cases. The rotation and the return value match the original bit for bit. This is the OG-602 review F5.

CityRender does not call the shared body yet. Its player still moves with the OG-602 / OG-608 stand-ins. The wiring is
listed in port/build/reviews/OG-614/notes.md.

## OG-618: the +150 directional branch of Character::updateAnimation

Character::updateAnimation 0x2f3489 jumps to 0x2f374c when byte +150 is set. That branch reads the stored direction,
the words at Character +0x38 / +0x3c (+56 / +60). Before OG-618 nothing in the port owned those words, so the shared
body threw there. Every writer and reader was found with `llvm-objdump --mcpu=arm1136jf-s` on libsanangeles.so (listings
in port/build/reviews/OG-618/arm/).

The words are `RetailCharacter::facing` (+0x38 / +0x3c / +0x40), one owner for every Character. RetailPlayerObject
used to hold its own copy; that copy is gone, and every existing Player writer now writes the Character's word.

Writers of +0x38 / +0x3c:

- Character(int) 0x2f3231 stores 0.0f into +0x38, +0x3c and +0x40 (0x2f3250, 0x2f3294, 0x2f3296).
- PlayerTest, through its Character base at PlayerTest +4 (so PlayerTest +0x3c..+0x44). All of these were already
  ported:
  - ResetPlayerTest 0x3013d4, switchContext 0x301b9a, orientTowards 0x302308 and moveTo(Vehicle) 0x302508: GetFront.
  - move 0x30298a / 0x3029be / 0x302e38 / 0x302f08: the move direction built from GetFront and GetRight.
  - updateCarInteraction 0x30440a / 0x304526: -GetRight of the car.
- Nothing else. No NPC, controller, script or AI code writes them, so an NPC's stored direction is always 0, 0.

The only reader is the +150 branch itself (0x2f3784 / 0x2f378c).

Byte +150 has one writer, Character::setAnimation 0x2f1d91. It stores the `directional` argument at 0x2f1e32, or 0 for
animation -1 at 0x2f1e98. The callers that pass true:

- PlayerTest::move, through PlayerTest::setAnim's `mirror` argument (0x3018d1 passes it as `directional`), for the
  on-foot move clips (188, 148, 149, 150, 154, 155, 180, 200, 202).
- The Character vehicle bodies (retail_character_vehicle.cpp) when the door is on the left, or the driver is the
  Player: the door, enter, eject, throw and exit clips.

The shared body (retailCharacterUpdateAnimation) now runs the branch. RetailCharacterAnimationHost has a new method,
`animationStoredDirection`, and RetailCharacterBoundAnimation answers it from `character.facing`. The arithmetic is
advanceRetailAnimation's, now given the direction:

- 0x2f374c..0x2f3782: length = (float)sqrt((double)((dX * dX + dY * dY) + dZ * dZ)).
- 0x2f3788..0x2f37a0: vx = (length * +0x38) * (1.0f / (elapsed * 0.0001f)).
- 0x2f37a6: with +180 NULL, nothing is written. The direction is read before this test.
- 0x2f37b0..0x2f37ba: vy = (length * +0x3c) * inverse.
- 0x2f37c4 / 0x2f37e8: if vx or vy is not zero, WakeUp runs inline (0x2f37cc..0x2f37d6). This tests the result,
  where the ordinary path tests the local dX / dY.
- 0x2f37dc / 0x2f37e0: +0x44 = vy, +0x40 = vx. Then the shared tail runs: the cache, +156 and the root reset.
- The scene node is not read on this branch.

Tests:

- `updateAnimationSharedBody` (tests/retail_character.cpp) has these hand-checked cases:
  - The fixture's 100 ms along (0.6, -0.8) gives 13.41976 / -17.89302 m/s, with WakeUp and no scene read. It checks
    the host call order.
  - A Z-only root along (1, 0) gives 0.5 m/s and wakes the body.
  - A zero direction writes +0 / +0 without WakeUp.
  - With +180 NULL, the direction is read and no velocity is written.
  - With rate 0, or +149 clear, the branch is not reached.
  - A nonlooping last frame gives 10.9595 m/s.
- `constructorDefaults` checks the ctor's 0, 0, 0.
- tests/world_host_npc.cpp runs the branch over a real NPC (asset run). Its body velocity is length times the NPC's
  `facing`.
- Mutation check: swapping X and Y in `animationStoredDirection` makes world_host_npc_assets fail.

No current runtime path reaches the branch. A probe build printed every RetailCharacter::setAnimation with
`directional` set, and every arrival at the branch. Across all run226 smokes and the 18-case matrix it printed nothing.
On-foot `move` in the world session needs held movement keys, which no automated run sends. The left-door vehicle clips
are not played by any world-session Character in these runs. CityRender has its own player host
(port/build/reviews/OG-614/notes.md). Once it implements RetailCharacterAnimationHost, it must answer
`animationStoredDirection` from the player's facing (playerFacing in city_view.h).

## OG-625: Player animation comments, one orientTowards body

Stale comments. retail_player_object.h still described Character::updateAnimation 0x2f3489 as unported. Since OG-614 it
is ported, with one body: `retailCharacterUpdateAnimation(RetailCharacterAnimationHost &, float)` in
retail_character.h. RetailPlayerObjectHost::updateAnimation now says who runs it:

- The world session: RetailWorldPlayerFrame::updateAnimation calls world_host_npc.h's
  `retailCharacterUpdateAnimation(RetailCharacter &, ...)`, the RetailCharacterBoundAnimation host.
- CityRender: CityPlayerAnimationHost.

world_host_player_frame.h and .cpp now name the same host. No other comment in these files called 0x2f3489 unported.

One body for PlayerTest::orientTowards 0x302241. Before this change, production `retailPlayerOrientTowards`
(world_host_player_frame.cpp) kept its own copy of the turn arithmetic. That arithmetic is the dot product, the angle
and the aligned test. It now calls `retailPlayerOrientTurn` (retail_player.cpp), the body CityRender already used.
llvm-objdump --mcpu=arm1136jf-s shows both copies come from the same original function
(port/build/reviews/OG-625/arm/):

- 0x302262: GetRight (vt+0x38 of the Character at PlayerTest +4).
- 0x30226e: vector3d::normalize.
- 0x302276..0x30229a: fmul, fmul, fadd, fmul, fadd.
- 0x3022a6 / 0x3022b0: 700.0f (0x442f0000) * +336, then dot * rate.
- 0x3022d2: * -DEGTORAD (0xbc8efa35).
- 0x3022c6..0x3022f6: getRotation (vt+0xa8), quaternion set, operator*, then setRotation (vt+0xac).
- 0x302300..0x302310: GetFront (vt+0x3c), stored to PlayerTest +0x3c / +0x40 / +0x44 (RetailCharacter::facing,
  Character +0x38).
- 0x302312..0x302338: the return value, dot < 0.01f && dot > -0.01f.

The calls around the shared arithmetic did not change, in the same order: the scene-node NULL dereference, getRotation
and setRotation, the facing store, and the return.

Tests: world_host_player_frame_test still matches all 9 orientTowards oracle cases bit for bit, both through the
production `orientTowards` and through `retailPlayerOrientTurn` directly. Mutation check: changing 700.0f to 701.0f
in `retailPlayerOrientTurn` makes the production oracle check fail (port/build/reviews/OG-625/logs/mutation-run.log).
Runtime output does not change: every run228 smoke matches the OG-614c reference logs, ignoring frame timing lines.

## OG-641: car / Character contacts belong to RetailWorldContactHost, not CharacterBodyHost

host_inventory lists the 17 methods of `CityCharacterBody::CharacterBodyHost` (city_vehicle_physics.h) as `adapter`
(before OG-641: `unbound`). The session does not lack them. The interface is a port-side adapter for CityRender, whose Characters are playback
words and not RetailCharacter objects. The session must not bind it: it would be a second route to calls that the
session's own objects already answer.

What the original does:

- Vehicle::CreateBody 0x30fac9, Character::initPhysic 0x2f4465 (0x2f45c4 / 0x2f45d6) and PlayerTest(b2World*) 0x303701
  set b2Body +0x90 to a new Box2DUserInfo whose +0 is the object.
- PhysicAttributes::InitWorld 0x31a951 gives s_world its ContactListener and ContactFilter.
- ContactListener::Add 0x320351 and Persist 0x31d7a1 read Box2DUserInfo +0 and call the object. No Character callback
  interface exists.

What the session does:

- RetailVehicle::createBody, RetailWorldNpcHost::initPhysic (from NPC::init) and the RetailPlayerObject constructor
  create the bodies in the session's s_world. Their user data names the object's owner identity.
- `RetailPhysicAttributesWorld::initWorld` sets the session's listener and filter.
- `GameStateHost::stepWorld` steps that world in every GS3DStuff::update.
- `RetailWorldContactHost` (OG-200, OG-274) finds the object of an identity and calls the object.

| CharacterBodyHost | Original call | Session (RetailWorldContactHost) |
| --- | --- | --- |
| `front`, `right` | vt+0x3c 0x320a54 / 0x320b00, vt+0x38 0x320aaa / 0x320b4e | `front`, `right`: getFront / getRight |
| `dying`, `dead` | Character::isDying through the GOT 0x3209f0, vt+0x54 0x320a00 | `dying`, `dead`: isDying / isDead |
| `health` | vt+0x50 0x320bd2 | `health`: getHealth |
| `setTarget` | vt+0xdc 0x320ba2, not the player | `setTarget`: RetailNpc::setTarget |
| `lockPlayerControls` | CControlManager::lock 0x320c64, the player | `lockPlayerControls` |
| `hitByCar` | +196 store 0x320baa, then Character::hitByCar 0x320bb4 | `hitByCar`: storeLastHitVehicle, RetailCharacter::hitByCar |
| `killedByPlayerVehicle` | PlayerTest::onObjectKilled 0x320be0 | `playerOnObjectKilled` |
| `playerCarState372` | PlayerTest +372, 0x32076e / 0x32090a | `character`: RetailPlayer::carState |
| `npcCategory428` | NPC +428, 0x320514 / 0x320806 and 0x31d7f6 | `npc`: RetailNpc::contactState |
| `npcHasPathToFollow` | NPC::getPathToFollow 0x320524 / 0x320818 | `npc` |
| `npcFlags356` | NPC +356 bit 2, 0x3205c4 | `npc` |
| `position` | vt+0x30 0x320582, 0x31d860 | `position`: getPosition |
| `destination` | Character +0x5c..+0x64, 0x3205ca | `destination`: movementState().destinationCm |
| `setDestination` | Character::setDestination(point, 100) 0x3205bc | `setDestination` |
| `runToLocation` | Character::runToLocation 0x3205da | `runToLocationBase`: characterRunToLocation |

The addresses are the call or load in Add; Persist's are 0x31d7a1..0x31d9fc.

Test: `retailCarHitsCharacters` (tests/world_session.cpp, asset run). A loaded retail Vehicle drives into spawned NPCs
(metatype 54) and into the Player, all with the bodies they created. The test calls no listener method; it steps the
session's s_world. It checks:

- An NPC hit at 18 to 50 km/h: +196, the target, 30% damage, the clip, +356 bit 0x400 and the achievement count.
- A second push while +196 is set: no second hit.
- An NPC killed by the car the player drives: EvPlayer(22, 0).
- The Player with +372 set (no hit) and clear (+196, the control lock, damage).
- An NPC against a body without an owner: the new destination and the reissued run.

The ContactFilter compares the Vehicle's skin node box. That box follows the car only after a scene pass has updated
the node transforms, so the test does that pass after each step.

A Character or Rocket that enters a Jump surface goes through `RetailWorldContactHost::setCurrentJumpShape`
(SetCurrentJumpShape 0x31ccf1). This is ContactFilter code and none of the 17 methods; OG-644 ported it (next section).

## Characters and Rockets on Jump surfaces (OG-644)

ContactFilter::ShouldCollide 0x31dc7d hands a Jump surface to SetCurrentJumpShape 0x31ccf1 of the entering owner's
PhysicAttributes and refuses the contact. It does so when the entering body's velocity along the surface body's second
axis is positive. A Character or a Rocket that did this used to throw. Now each PhysicAttributes has its jump state
(+0x34..+0x74), one `RetailJumpController` per owner. Its functions are the ones Vehicles already used: no body is copied.

| PhysicAttributes | Owner of the `RetailJumpController` | Height query |
| --- | --- | --- |
| Player, NPC (Character::initPhysic, PlayerTest(b2World*)) | `RetailActorPhysics` | PlayerTest::Update 0x3053bc, NPC::Update 0x2ffe0d |
| Rocket (Rocket::Load) | `RetailWorldRocketPhysics` | Rocket::Update 0x32fde9 |
| Vehicle | `RetailWorldVehicleAttributes` (OG-274) | unchanged |

`RetailWorldContactHost::setCurrentJumpShape` picks the controller. A NULL Character PhysicAttributes still throws, as
does a Vehicle that the K45 host did not build.

What the ARM does with the stored shape:

- GetHeight 0x31ff49 runs its ordinary query first. If that succeeds and +0x70 is set, slot 0 zeroes the counter +0x74
  (0x31ffe6), GetJumpHeight 0x31a6fd runs, and its height is used when it is above the ordinary one and is not 999999.
- GetJumpHeight is the only function that clears +0x70 and +0x74 (0x31a926). It does so when the queried point is 1500 cm
  or more from the ramp's centre. Off the ramp but nearer than that, it answers 999999 and keeps the shape.
  The distance is 3D and exactly 1500 cm clears (`__aeabi_fcmplt` of the squared distance and 2250000 must be true to
  keep the shape). A point on an edge of the quad is on the ramp: only a negative cross product is outside.
- Entering a second ramp while a shape is held replaces the corners, the centre and +0x71. Nothing is merged or queued.
- Init 0x3200f9, ResetPhysicInfo 0x319d65 and SetPhysicInfo leave the shape alone, so a teleport keeps it until the next
  height query and a pooled Rocket can be launched again with a held shape. A despawned Character loses it:
  Character::OnDespawn's clean (vt+0x80) runs cleanPhysic 0x2f2fe1, which deletes the PhysicAttributes (0x2f301c), and
  the next initPhysic makes new ones. A launched Rocket copies its owner's PhysicInfo only, not the jump state.
- For a Character or a Rocket, GetHeight is the only reader. IsPositionOnJump 0x31a67d has one caller,
  Vehicle::UpdatePhysic (0x30e290), and ShouldCollide reads +0x74 only for category 3 (0x31dea4, 0x31deba).
- Rocket::Update explodes the Rocket when its Z is not above GetHeight, so a ramp stops a low Rocket.

A body that is placed at rest inside a ramp's broad-phase box makes its pair with no velocity along the ramp. The filter
then keeps the contact and the ramp's edge blocks the body. The original's filter has the same rule.

Test: `retailCharactersOnRamps` (tests/world_session.cpp, asset run). On each of the 11 retail Jump markers, in the
session's s_world, the Player and an NPC walk up and off the ramp and a Rocket is fired at it. The test calls no filter
method. It checks:

- the copied corners and marker ID;
- the height at each step against the ramp's plane and the ordinary ground;
- that leaving the ramp keeps the shape, and that a query 1600 cm away clears it;
- that entering against the ramp's direction stores nothing;
- that the Rocket explodes on the ramp's surface, above the ground.

CityRender: `CityCharacterBody::bindJump` names the jump state of a Character's PhysicAttributes and `composeHeight`
composes it with CityRender's own ground height. Until a body is bound, entering a Jump surface still throws there,
because a stored ramp that no height query reads would leave the Character under it.

CityRender binds every Character body: the player's to the jump state of his PhysicAttributes, an NPC's or a
pedestrian's to the one initPhysic made, which ends with the body as in the original. `Entry::readBack` and
`updatePlayerFloor` compose the ramp, and `CityPlayerPose::ramp` keeps the ordinary ground's height under it for the
ground search, which looks 80 cm down. Test: `retailDoorJumpRamps` (tests/city_collision_assets.cpp, asset run).

CityRender limits:

- The ordinary height of an NPC is `CityTerrain::groundContact`, not its own PhysicInfo.
- The jump-out clips 7 / 8 without a body (`cityPlayerJumpOutRootMotion`: `OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1` or a
  Player model without a node) place the pose on the ordinary ground, also over a ramp.
