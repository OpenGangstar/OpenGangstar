# Original world-load driver (OG-136)

Status: **implemented** in `retail_world_load.h/.cpp`, with
`tests/retail_world_load.cpp`. The native driver runs the original
`GSLoading::update` / `GS3DStuff::load` step machine. It is checked against
original ARM execution of the same step machine over the retail data.
`city_view.cpp` and `vulkan.cpp` are **not** changed. See "Production
integration plan".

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
| 0 | `loadPerformanceProfile("./PhonePerformanceProfiles.gmap")`, `SceneNodeManager::setup`, `addMaterialRenderer` | host, `pools.setup()`, host |
| 1 | `setOption(128, true)`, `lastTime = getRealTime()`, `targetFrameRate = 100` | host; `lastTime()` |
| 2 | `GameObjectManager::Setup` (LoadMetatypes), `LevelObject::setup`, `loadCityDesc("./cityparts.array")`, part/step = 0 | native |
| 3 | Read the `WorldDescriptor` of the current part. Pass 0 runs `loadCityVisual`; every other pass runs `AddFromDescriptor(spawnPointsOnly=true)` (LoadSpawnPoints). Advance the part; after the last part, reset the part and advance the pass. Return 3 while part < count and pass <= 1, else 4. | host `loadCityVisual`; native LoadSpawnPoints |
| 4 | City build: sun node, lights to the root, `OctTreeAABB(city, 20)`, batch (VISIBILITY.md) | host `buildCity` |
| 5 | For every part: descriptor, `AddFromDescriptor(false)` (Load), `delete[]`. Then `delete[] s_cityParts`, `SpawnPoint::CreateAllSpawnInstances`, camera far value 9000 | native Load; host for the rest |
| 6 | Heightmap `constructScene` + `CreateNeighborTris` + drop, `LoadArrays("./nav_mesh_arrays.bin")`, `InitWorld`, five visibility arrays | host, host, native `initWorld`, host |
| 7 | Sky box | host |
| 8 | Sun glow billboard | host |
| 9 | `new PlayerTest(s_world)`, `AddGameObjectOfType(s_type[player+40])`, WeaponManager init/setPlayer, minimap follow, `switchContext(0, false)` | host, native `addGameObjectOfType`, host |
| 10 | For lists 0, 1, 2: category 5 `init()`, category 15 with `Item+88 == 3` minimap tracking, category 4 `addWeapon`; then `CleanNode(sceneNode)` | native traversal and `RetailCharacter::init`; host for the rest |
| 11 | `setGameLoaded(true)`, scripts (missions, `GameContinue`, `loadScript`), highlights, blood objects, Player script/camera mode | native flag; host |
| 12 | Bullet manager, `TrailMgr` (4, 60, 0, 600, 25, 0.15), fog, orientation, WantedLevelManager | host |
| 13 | Sound buffers, touch inputs `!isInCinematic`, `SetDrawAll(true)`, controls init/unlock, iPod playlist when > -2 | host with the original branches natively |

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

The base LevelObject (tag 0 and every unknown tag) stays the GOM's own
`RetailLevelObject` path from OG-116.

The following creators remain explicit pure virtual methods with **no
default**:

* `createWeapon` (Weapon 0x330549 / 0x330665)
* `createCheckpoint` (0x2f76bd / 0x2f7601)
* `createShop` (0x305d55 / 0x305d81)
* `createSceneCamera` (0x334fa1 / 0x334fe9)
* `createTransformation` (0x3079ed / 0x30785d)
* `createRocket` (0x32fd91 / 0x32fb19)
* `createPath` (0x300c8d / 0x300bc5)
* `createItem` (0x2fc3e5 / 0x2fc6bd)
* `createSpawnPoint` (0x306df1 / 0x306b11)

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
  * `setupSceneNode` forwards the pool setup that `manage` reaches to the new
    required `RetailVehicleHost::setupSceneNode` (`Vehicle::setupSceneNode`
    0x309a4d is unported). Otherwise the empty LevelObject body would run.
  * The only other implementer, `tests/retail_vehicle.cpp`'s Host, gets that
    method and throws "not reached".
* No change to `retail_npc.*`, `retail_character.*` or `retail_level_object.*`.
  SpawnGameObject's name delete uses the existing `friend` access.

## Evidence (original execution)

Ignored and reproducible: `port/build/reviews/OG-136/`. `og136_world.py`
builds on the copied OG-116 harness (`og116_gom.py`, `og099_*.py`). It
executes the original `GSLoading::update` in a loop until `switchState<GS3DStuff>`.
Every step of the original `GS3DStuff::load` runs, with the real code of the
following:

* GOM `Setup`, ctor, `LoadMetatypes` and the GameObjectList ctor;
* `LevelObject::setup`, `loadCityDesc` and `loadCityGameObjects`;
* the WorldDescriptor ctor, Read and dtor, and `World::AddFromDescriptor`;
* GOM `Load`, `LoadSpawnPoints`, `LoadGameObject`, `GetFirst`, `Add` and
  `AddGameObjectOfType`;
* every typed reader, and BufferStream, DataStream and Stream;
* the LevelObject ctor, Load and WarmUp;
* **the real Vehicle ctor, `Vehicle::Load` and `Vehicle::WarmUp`, and the real
  NPC ctor (with the Character ctor), `NPC::Load` and `NPC::WarmUp`.**

The other derived kinds stay OG-116 captures: a real base ctor, a real base
Load and a proxy WarmUp. Every other callee is a recording endpoint. That is
either a symbol entry with a configured return value (constructors receive a
recording vtable and return `this`), or a vtable slot of a recording fake
engine object. Any other PC fails the run.

Configured endpoint state, stated in the script:

* `PlayerTest(b2World*)` writes its two effects that step 9 reads:
  `objectType = 254` and `s_type[254] = 8` (PlayerTest.cpp).
* The one retail Item has `+88 = 3`.
* `isLocked` returns 1, `getPlaylist` returns 3, and `isInCinematic` and
  `GameContinue` return 0.

The native test configures the same values.

`NPC::init` (vtable 0x7c at step 10) is recorded and returns. Natively it is
the real `RetailNpc::init`, which stops at the OG-111 boundary (see
Limitations).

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
* The first `init n` becomes the native `weapon 0` (NPC SetWeapon's
  `createWeapon(0)`), and the comparison of the retail run stops there.
* Steps 11..13 and the state switch: their landmark sequence is compared with
  a complete native run of the synthetic world. It is independent of the
  data.

### Results

The original run finished `GSLoading` in 34 updates at 101 percent and wrote
40,781 trace lines, including:

* 6,297 creations: 3,133 SpawnPoints, plus 3,164 Load objects;
* 139 real Vehicle/NPC objects: 21 Vehicles and 118 NPCs, each with its real
  ctor, Load and WarmUp;
* 3,164 original Add calls and 12,594 framed records;
* 745 calls inside the real Vehicle/NPC ctor and Load, and 139 `manage` calls
  that expand to 65 pool node setups;
* 3,587 landmark calls of the driver.

The native driver (`retail_world_load_test --assets <dir>
og136_original.trace`, Release and Debug) matches the original projection on
all **19,551 lines**, up to the first `NPC::init`. These lines cover:

* every percent text and every step 0..9 landmark, in order;
* the 18 step-3 calls in two passes (9 `loadCityVisual`, then 9
  `LoadSpawnPoints`);
* every ResStream, in order, with its size (48 resources);
* all 6,297 creation and typed-record dumps;
* the Vehicle Load tails (`loadExplosion`, `CarSounds`,
  `CarSoundParameters`, `Init*Sounds` by type) and every Vehicle/NPC pool
  setup;
* the state after step 5: the World words, 3,164 object lines (name, flags,
  selector, byte 36), the exact order of lists 0, 1 and 2, the 17 type counts,
  95 table entries and 65 pool summaries;
* the step-9 type counts after the PlayerTest add;
* step 10 up to its first category-5 object: the Item minimap registration
  and the `CleanNode` of every preceding object of list 0 and list 1.

The 48 landmarks of steps 11..13 and the state switch also match. CTest
`retail_world_load_assets` replays the FNV-1a digests of both sequences
(`tests/retail_world_load_original.inc`). A negative control, with two list-2
entries swapped in the original trace, fails the comparison.

## Production integration plan (city_view.cpp / vulkan.cpp, not done here)

1. **Ownership.** One application-level `RetailWorldSession` constructed
   before the GSLoading state. It holds, in declaration order (destroyed in
   reverse):
   1. the shared `RetailActorGraph`, `RetailScenePoolManager` (with the
      device timer) and `RetailLevelObjectTables`;
   2. `RetailPhysicAttributesWorld`, which replaces the current
      city_view/test-built `b2World`s, and the `RetailContactFilter` and
      `RetailContactListener` (retail_contacts) bound to it;
   3. the CGameFactory and CCarFactory implementations over the existing
      CityAssets/DefaultFactory scene construction (`RetailLevelObjectFactory`);
   4. the canonical NPC/Character owners (globals, host, `RetailRandom48`
      stream, `RetailWeaponAmmo`) and the vehicle host;
   5. a production subclass of `RetailCanonicalGameObjectFactory`. Until a
      kind is ported, its remaining creators must be real implementations or
      throw. They must not return placeholders.
   6. `RetailWorldLoader` and `RetailLoadingState`.

   The manager is owned by the loader. Its objects borrow the catalogue the
   loader keeps.
2. **Frame loop (vulkan.cpp).** While loading, call
   `RetailLoadingState::update` once per frame (the original one step per
   GSLoading update). Draw the existing loading splash with `percent()` (the
   original GSLoading::draw frame `percent / 5 + 2`). When it returns true,
   enter the existing gameplay state.
3. **Host bindings, step by step.**
   * Step 0/1: the performance-profile loader, the material renderer and the
     device clock. `realTime` must be the same integer millisecond clock that
     `RetailWorldUpdate` uses (WORLD_UPDATE.md).
   * Step 3 `loadCityVisual` and step 4 `buildCity`: the
     `retailVisibilityCityWorld` / `RetailVisibilityOctTree` construction
     from VISIBILITY.md, over the descriptor's `scenePath`. The renderer keeps
     the CityAssets district scenes. `_low.bdae` (`unknown12`) is not loaded,
     as in the original.
   * Step 5 `createAllSpawnInstances`: the SpawnPoint registry (unported;
     today `CitySpawnScheduler`) over `spawnGameObject` /
     `createGameObjectFromMetatype`.
   * Step 6: `createNeighborTris` / `loadArrays` are the existing
     `RetailHeightController` / navigation (`city_assets` CityNavigation)
     construction. `contactListener` / `contactFilter` are the session's
     retail_contacts objects.
   * Step 9: the Player construction, which must perform PlayerTest's
     `objectType = 254` and `s_type[254] = 8`. Steps 7, 8 and 11..13 go to
     their existing or future owners (sky box, sun glow, ScriptManager,
     HUD/minimap, sound, controls).
4. **Remove duplicates after integration.** city_view's direct
   `CityDistrict::objects` decoding for vehicles, spawn points and scripts
   becomes reads of the manager's objects. The tests' private `b2World`
   constructions are replaced by `RetailPhysicAttributesWorld`.
5. **Prerequisite.** Step 10 calls `NPC::init` on every loaded NPC (118 in
   retail), and `RetailCharacter::setAnimation` currently requires a
   `bindAnimation` binding that pooled NPCs do not have at that point. The
   original uses the global `s_timelineController`. Production cannot
   complete GSLoading over the retail data until that Character boundary is
   ported (OG-111 owner). Do not catch and skip it.

## Limitations (not claimed)

* The native retail run stops, by design, at the first `NPC::init` of step
  10 (see the prerequisite above). Steps 10..13 are compared over the
  synthetic world, and their landmarks are compared with the original.
* Unported callees are host methods. Their own behaviour (scene build, sky,
  player, scripts, sound) is not ported or claimed. Only their call order is
  compared, through the landmark expansions in the test host.
* `Vehicle::setupSceneNode`, the Vehicle Load sound/explosion tail and the NPC
  pool-255 tail are host calls. The derived Load *fields* of Vehicle (OG-108)
  and NPC (OG-112) are covered by those tasks' fixtures. Here they run
  natively, and their object, list, pool and host-call effects are compared.
* The `NPC::init` body and Character animation state at step 10 are not
  executed in the oracle.
* No production caller constructs the loader yet.
