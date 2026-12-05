# SpawnPoint (OG-117)

`retail_spawn_point.h/.cpp` port the original `SpawnPoint.cpp`: loading the
3,133 retail spawn records, building the spawn pool, moving the spawn centers
with the camera, deciding when a point can spawn, and spawning or despawning
pooled NPCs and vehicles. `tests/retail_spawn_point.cpp` checks it against
original ARM execution.

## Ported functions

| Original | Address | Native |
| --- | --- | --- |
| `SpawnPoint(int)` | 0x306df1 | `RetailSpawnPoint(system)` |
| `Load(const Structs::SpawnPoint&)` | 0x306b11 | `RetailSpawnPoint::load` (through `RetailSpawnPointSystem::create`) |
| `add` | 0x3063a1 | the last step of `load` (appends to `spawnPointList()`) |
| `SetRotation(vector3d)` | 0x306475 | `setRotation` (`retailSceneEulerQuaternion`, the 0x2185c9 port) |
| `resetSpawnTime` | 0x306421 | private `resetSpawnTime` |
| `GetInnerSpawnCenter` / `GetOutterSpawnCenter` | 0x306525 / 0x3064e1 | `innerSpawnCenter` / `outerSpawnCenter` |
| `CreateAllSpawnInstances` | 0x3065e5 | `RetailSpawnPointSystem::createAllSpawnInstances` |
| `getSpawnObject` | 0x306735 | `getSpawnObject` |
| `spawn()` | 0x3067d5 | `RetailSpawnPoint::spawn` |
| `releaseSpawnObject` | 0x306569 | `releaseSpawnObject` |
| `hasCloseNeighbors` | 0x306d2d | `hasCloseNeighbors` |
| `ClearAllSpawnInstances` | 0x307029 | `clearAllSpawnInstances` |
| `UpdateSpawnCenters` | 0x307101 | `updateSpawnCenters` |
| `canSpawn` | 0x307451 | `canSpawn` |
| `Update(int)` | 0x307781 | `RetailSpawnPoint::update` |
| `irr::os::Randomizer::rand` / `reset` | 0x1e07ed / 0x1e0841 | `RetailIrrlichtRandomizer` |

Not ported: `SpawnPoint::spawn(int)` 0x3069f9, the cheat spawn at the
player's position used only by `COnFootControlHandler`.

## Random stream

`resetSpawnTime` and `spawn()` call `irr::os::Randomizer::rand` (0x1e07ed), the
Irrlicht Park-Miller generator. They do not call libc `lrand48`, so
`RetailRandom48` is the wrong stream for SpawnPoint. The task brief asked for
random48, but the disassembly shows the Randomizer call at 0x30642a and
0x3067f4. `RetailIrrlichtRandomizer` is that stream:

`seed = 40692 * (seed % 52774) - 3791 * (seed / 52774)`, plus `0x7fffff07` when
the result is negative.

The seed word is `.data` 0x4b4ddc = 0x0f0f0f0f, which is also what `reset`
stores. Original execution from that seed gives 632802407, 1669591634,
1237959964, 1548764745 and 139693087. The synthetic test checks these values.

There must be one instance per application, shared by every Randomizer
consumer. The single implementation is `retail_randomizer.h`. The radio draws
from `retailApplicationRandomizer()` (retail_radio.cpp), the same instance the
production SpawnPoint system must borrow once it is constructed (OG-151).

## Statics and ownership

`RetailSpawnPointSystem` holds what the original keeps in statics:

* `s_spawnPoints`: `spawnPointList()`;
* `s_spawnPool[256]`: `spawnPool()`;
* `s_spawnedCops`: `spawnedCops()`, a byte;
* `s_metatypesCount`, `s_spawnMetatypes` and `s_metatypesSpawnCst`: allocated by the
  first Load, as in the original;
* the six centers `s_innerCenterCiv` .. `s_outterCenterParkedCar`: `centers()`.

The four `SpawnConstants` tables are `retailSpawn*Constants`. Original execution
confirms their `.data` values.

The system owns every SpawnPoint it loads (`points`). In the original they
outlive `CreateAllSpawnInstances`, which deletes only the list nodes. The octree
spawn roots also keep pointing at them. `point(i)` is the i-th point in
add(this) order. That index is the spawn root id that
`retailVisibilityBuildRoots` gives the i-th `s_spawnPoints` entry. The test
checks that all 3,133 positions match `RetailVisibilityWorld::spawnPositions`
bit for bit.

Pool objects are the canonical `RetailLevelObject`s that
`RetailGameObjectManager::createGameObjectFromMetatype` creates. The manager
owns them, and the pool only refers to them. The production factory makes them
`RetailNpc` / `RetailVehicle`. `clearAllSpawnInstances` destroys them through
the manager (`preflightDestroy`, then `destroy`), which is the original
`delete *slot`.

## Behaviour (from the disassembly)

**Load**

1. Position is the record's `(float)int` words.
2. Rotation is `quaternion(deg * 0.017453292f)`.
3. `materialId = (u16)unknown72` and `triangleId = (u16)unknown88`. Both are
   cleared when the u16 material is above 59999.
4. On the first Load, the three tables are allocated. Counts and metatype
   pointers are zeroed; constants pointers are not.
5. The constants are chosen from `unknown84`: 11 is parked, 16 prisoner, 3 car,
   anything else civilian.
6. `group = (u8)GetMetatypeFromName(name)`.
7. Only the first Load of a group stores the group: count `(u8)values.size()`,
   the byte-truncated values and the constants.
8. `resetSpawnTime(retryMin, retryMax)` reads the group's constants, which may
   come from an earlier record.
9. `add(this)`.

No retail record selects the prisoner constants. The groups use only types 3, 5
and 11, so prison points use the civilian constants.

**CreateAllSpawnInstances**

1. For every listed point, every metatype of its group needs 1 instance; cop
   metatypes 48, 161 and 38 need 3.
2. `needed[161] = 3` always.
3. Instances are created in metatype order through
   `CreateGameObjectFromMetatype`. For each one: `GetMetatype`, then
   `delete[] name; name = NULL`, then virtual `clean` (slot 0x80).
4. The list is emptied.

More than 256 instances would overflow the pool. The original writes past it;
native throws.

**UpdateSpawnCenters**

1. `dir = normalize(camera.getTarget() - camera.getPosition())`, using
   `vector3d::normalize` 0x20a2d1.
2. The offset is `dir * 1000` when the player has a vehicle whose `GetSpeed()`
   is at least 100. Otherwise it is 0.
3. The car centers are `(pos + dir*k) + offset` with k = 3039 and 3900. The
   parked-car centers use k = 1500 and 3000. The civilian centers are
   `pos + dir*k`, with k = 1000 and 1700 and no offset.
4. Every center's z becomes the current vehicle's (or the player's)
   `GetPosition().z`.

**canSpawn**

1. False if `typeCounts[type] >= unknown4`.
2. False if `counts[3] + counts[11] + counts[5] + counts[16] > 5`.
3. False if `|inner.z - z| >= 300`.
4. False unless `innerDist2 >= (float)unknown24` and
   `outerDist2 <= (float)unknown32`.
5. Types other than 3 and 11 return true here.
6. Types 3 and 11 then return false if `hasCloseNeighbors`: a list-0 object
   that is not category 6, has flags bit 0 set, and lies within 1000 in the
   plane.
7. Type 3 continues:
   * `lanes = (s_neighborsWrongWay[materialId][triangleId/3] >> 6) & 3`;
   * `d = lanes ? lanes*20 : 20`;
   * the target is the player's vehicle, or else the Player's position interface;
   * it returns
     `dot(normalize(rot*(0,-1,0))*d - normalize(front)*speed, pos - targetPos) <= 0`.

   Every float operation is in the original order.
   `s_neighborsWrongWay[b][t]` is `CityNavigation::buffers[b].roadFlags[t]`.

**Update**

1. A positive timer is decremented with a 16-bit store, and Update returns.
2. Otherwise, a refused `canSpawn` resets the timer with the retry range.
3. A successful one runs `spawn()` and resets the timer with the respawn range.

**spawn()**

1. `r = rand()` and `m = metatypes[group][r % count]`.
2. If `s_spawnedCops < WantedLevelManager+8` and `r & 1`:
   * civilian groups take cop 48, or 161 when `PlayerTest+428 != 0`;
   * car groups take 38.
3. If the cop limit has been reached, a cop metatype aborts the spawn.
4. `getSpawnObject(m)` takes the first pooled instance with that metatype,
   increments the cop byte for cops, and calls `GOM::Add(object, +40)`.
5. On the object:
   1. `AddGameObjectOfType(type)`;
   2. `setSpawnType(type)`, then `OnSpawn`;
   3. `SetRotation(quat)`, then `SetPosition(pos)`;
   4. `PhysicAttributes::Init(mat, tri, GetPosition())`;
   5. `pos.z = GetHeight(pos, 0, false)`, then `SetPosition(pos)`.
6. Category 3 (`s_type[byte36]`):
   * node+672 `setRotation(quat)` and `setPosition(GetPosition())`;
   * unless the group is type 11: `Vehicle::setSpeed` and `AIManager::addAI(vehicle, 0)`.
7. Category 5: `AIManager::addAI(npc, 0)`.
8. Finally `GetMetatype`, then `delete[] name; name = NULL`.

**releaseSpawnObject** (the pool branch of `GameObjectManager::despawn`)

1. `RemoveGameObjectOfType(getSpawnType())`.
2. The object is stored in the first free slot. If there is none, nothing is
   stored.
3. If the object is a cop and the cop byte is non-zero, the byte is decremented.

Native throws where the original reads uninitialized or out-of-range data:

* a group without constants;
* a road flag outside the table;
* an empty group in `spawn()`;
* an empty timer range.

## Integration contract

**createSpawnPoint** (OG-136 GameObjectManager factory). Construct one
`RetailSpawnPointSystem` per world, with:

* the canonical `RetailGameObjectManager`;
* a `RetailSpawnPointHost`;
* the application's one `RetailIrrlichtRandomizer`;
* the world `CityNavigation`.

Then implement:

```cpp
void createSpawnPoint(RetailLevelObjectWorld &, RetailSpawnPointRecord record) override {
    spawnPoints.create(record); // new SpawnPoint(9) + Load; nothing is returned
}
```

The system must exist before `loadSpawnPoints` runs. The manager's
`RetailGameObjectFactory` reference outlives the system, so bind the creator to
the system after both are built, as the test does. Districts load in
`CityAssets::districts` order. That is GS3DStuff part order, and it makes
`point(i)` the visibility spawn root `i`.

**GS3DStuff::load** (0x2dfb15): call `createAllSpawnInstances()` in step 5,
after `loadCityGameObjects` has run for every part. By then every part's spawn
points are loaded (step 3) and the octree spawn roots are built (step 4).
`GS3DStuff::unload` (0x2de919) and `tearDown` (0x2df419) call
`clearAllSpawnInstances()`.

**Per frame** (GS3DStuff::update 0x2e078d): call `updateSpawnCenters()` first.
Then, in `RetailVisibilityHost::updateSpawnPoint(spawn, elapsed)`, call
`system.point(spawn).update(int(elapsed))`. That applies to every entry of the
query, duplicates included.

**Despawn** (GameObjectManager::despawn 0x316579, not ported here; GOM-owned):
for an unnamed category 3 or 5 object, the GOM calls:

1. `object.onDespawn()`;
2. `system.releaseSpawnObject(object)`;
3. `lists().remove(object)`.

**RetailSpawnPointHost** binds these, each to its original owner:

* `cameraPosition`, `cameraTarget`: `CameraManager` camera vt+0xb0 and vt+0x11c.
* `playerVehicle`, `player`, `playerWord428`: `PlayerTest`.
* `wantedCopLimit`: `WantedLevelManager+8`.
* `physicInit`, `physicHeight`: the spawned object's PhysicAttributes.
  * `RetailVehiclePhysicAttributes::height(point, 0, false)` for a vehicle;
  * the character's height controller for an NPC.
* `vehicleNodeRotation`, `vehicleNodePosition`: `RetailVehicle`'s +672 skin node.
* `vehicleSetSpeed`: `Vehicle::setSpeed` 0x30bccd (unported).
* `addVehicleAI`, `addNpcAI`: `AIManager::addAI` 0x340305 / 0x340455 (OG-113).
* `clean`: `Vehicle::clean` 0x310dcd for `RetailVehicle`; `LevelObject::clean`
  0x3168b1 is empty. A `RetailCharacter` gets `RetailCharacter::clean` (NPC
  0x2fd869) directly.
* `releaseName`: needs a `RetailLevelObject` API that stores NULL into the name.
  `setName` can only store a string.

The production host downcasts to `RetailVehicle` / `RetailNpc` where it needs to.
OG-201 implements this host as `RetailWorldSpawnHost`; see "OG-201" below, which
corrects two points of this list (the +672 node and the PhysicAttributes split).

## OG-201: the production host (HOST_INVENTORY.md K22)

`world_host_spawn.h` / `world_host_spawn.cpp`. `RetailWorldSession` owns one
`RetailWorldSpawnHost` (built in its constructor, after the session host) and binds
the step-2 `RetailSpawnPointSystem` to it. The session's owners pass only the
other-cluster callees (`RetailWorldSessionOwners::spawnDependencies`).

| K22 method | Implementation | Original |
| --- | --- | --- |
| `RetailSpawnPointActor::getPosition` / `getFront` | `RetailLevelObject::getPosition` / `getFront` (qualified) of the Player or the Vehicle | vt+0x30 0x31684d, vt+0x3c 0x31782d on PlayerTest +4 and on Vehicle |
| `RetailSpawnPointActor::getSpeed` | Player: 0.0f; Vehicle: `RetailVehicle::getSpeedKmh` | PlayerTest +4 vt+0x58 is `LevelObject::GetSpeed` 0x2f1431 (`ldr r0, =0`); Vehicle vt+0x58 is `Vehicle::GetSpeed` 0x307ba5 |
| `cameraPosition` / `cameraTarget` | `RetailCameraManager::node.position` / `.target` | `CameraManager::getCamera` 0x331dd5 returns +8; vt+0xb0 / vt+0x11c |
| `playerVehicle` | `RetailPlayerObject::getVehicle` (0x301231), then the seat's Vehicle (K20 `RetailSpawnSeatVehicles`) | `PlayerTest::GetPlayer()` vt+0x1c |
| `player` | the session's `GS3DStuff::playerTest` (PlayerTest +4 actor) | `PlayerTest::GetPlayer` 0x300dc9 |
| `playerWord428` | the session's PlayerTest +428 context word | `GetPlayer()` +428 |
| `wantedCopLimit` | `RetailSessionHost::wantedInstance().copLimit()` | `WantedLevelManager::getInstance` 0x2dba05 +8 |
| `physicInit` / `physicHeight` | K09 `RetailSpawnPhysicCallees` | `PhysicAttributes::Init` 0x3200f9, `GetHeight(p, 0, false)` 0x31ff49 |
| `vehicleNodeRotation` / `vehicleNodePosition` | `RetailVehiclePooledScene::shadow` `setRotation` / `setPosition` (NULL throws) | Vehicle +672 vt+0xac `ISceneNode::setRotation(quaternion)` 0x272a05, vt+0xb4 `setPosition` 0x2736b9 |
| `vehicleSetSpeed` | K09 `RetailSpawnVehicleCallees::setSpeed` | `Vehicle::setSpeed` 0x30bccd |
| `addVehicleAI` / `addNpcAI` | `RetailAiManager::addAI(view, 0)` over the K21 `RetailSpawnAiBindings` (manager, NPC / Vehicle view) | `AIManager::getInstance` 0x2dbae9, `addAI` 0x340305 / 0x340455 |
| `clean` | Vehicle: K09 `RetailSpawnVehicleCallees::clean`; plain `RetailLevelObject`: nothing; anything else throws | vt+0x80: `Vehicle::clean` 0x310dcd; `LevelObject::clean` 0x3168b1 is `bx lr` |
| `releaseName` | `RetailLevelObject::releaseName` (the public +28 owner; OG-201 review moved it from protected) | inline `if (name) delete[] name; name = NULL` at 0x3066a8 and 0x30690a |

Corrections to the list above:

* The +672 node is `enabledSceneNode`, the shadow node that
  `Vehicle::grabSceneNode` stores from setupSceneNode word 10
  (`RetailVehiclePooledScene::shadow`), not the skin. `Vehicle::clean` hides the same node.
* `physicHeight` is not split into a vehicle / NPC height read:
  `PhysicAttributes::GetHeight` reads the PhysicInfo state that `PhysicAttributes::Init`
  writes one call earlier, and Init has no native owner. Both stay with one K09 owner.

The ISceneNode slots were read from the `CEmptySceneNode` vtable (0x48aa80;
the ISceneNode vptr is at +0x14 of that block): +0xac setRotation(quaternion), +0xb0
getPosition, +0xb4 setPosition. PlayerTest +4's slots are from the secondary
vtable of `_ZTV10PlayerTest` (0x4aaf30 + 0x34), Vehicle's from `_ZTV7Vehicle`.

**Dependencies (reported, not stubbed).** `RetailSpawnVehicleCallees` and
`RetailSpawnPhysicCallees` (K09: Vehicle::clean, Vehicle::setSpeed,
PhysicAttributes::Init / GetHeight read and write Vehicle / PhysicAttributes state that
the native RetailVehicle keeps private). `RetailSpawnAiBindings` (K21: no native owner
holds the AIManager singleton or the per-object `RetailAiNpc` / `RetailAiVehicle` views).
`RetailSpawnSeatVehicles` (K20: the native Player returns a `RetailCharacterVehicle` seat
view where the original returns the Vehicle*).

**Evidence.** `port/build/og201/og201_spawn_host.py` runs the original
`CreateAllSpawnInstances` over a synthetic pool (two groups, a cop metatype, metatype
161's forced three copies, named and unnamed objects): per object create,
GetMetatype, `delete[]` only for a named object, the NULL store, then vt+0x80 with
the name already NULL. It also runs `LevelObject::clean` (no write), `LevelObject::GetSpeed`
(0x00000000), `Vehicle::GetSpeed` (seven speeds, matching `(v / 1000.0f) * 3600.0f`),
the `PlayerTest::getVehicle` truth table (NULL only in a cinematic with +376 clear and
the blocking commands not skipped) and `CameraManager::getCamera`. It writes
`tests/world_host_spawn_original.inc`. `world_host_spawn_test` checks those facts and
every K22 method against its native owner or recorded dependency. The addAI calls use
a real `RetailAiManager` (an invalid AI type, so no controller is built).

**World load.** With the session's host, step 5's CreateAllSpawnInstances passes
`releaseName`. The load now stops at the first non-Character pool object's clean: K09
`Vehicle::clean` 0x310dcd (see WORLD_LOAD.md).

**CitySpawnScheduler (city_view, OG-151 consolidation).** `CitySpawnScheduler`
(city_view.h:70) is a second spawn implementation used by vulkan.cpp. It keeps its own
groups, timers and pool (`CitySpawnPool`) from `CityAssets::spawnGroups`, advances only
the points inside a point-in-box query, computes the centers per group
(`CitySpawnGroup::spawnCenters`), and spawns through a callback into city_view actors.
`RetailSpawnPointSystem` + `RetailWorldSpawnHost` replace all of it:

* the timers and `canSpawn` / `spawn` with `RetailSpawnPoint::update` from
  `RetailVisibilityHost::updateSpawnPoint` (the octree spawn roots, duplicates
  included);
* the pool with `s_spawnPool` (`createAllSpawnInstances` / `getSpawnObject` /
  `releaseSpawnObject`);
* the centers with one `updateSpawnCenters()` per frame;
* the spawn callback with real GOM objects.

Removing the scheduler needs the frame loop (OG-151) and the K09 / K21 owners above.
city_view is not edited here.

## Evidence (original execution)

The ignored artifacts are in `port/build/reviews/OG-117/`. `og117_spawn.py`
builds on the OG-116 GOM harness (copied there with OG-099), which already runs
the real GameObjectManager loading.

Original code executed:

* SpawnPoint ctor, Load, add, SetRotation and resetSpawnTime;
* CreateAllSpawnInstances, getSpawnObject and releaseSpawnObject;
* UpdateSpawnCenters, Update, canSpawn, hasCloseNeighbors and spawn();
* the center getters;
* `Randomizer::rand`, `quaternion::set` and `normalize`, `vector3d::normalize`
  and `quaternion*vector`;
* the GOM LoadSpawnPoints, LoadGameObject, Structs::SpawnPoint::Read,
  GetMetatypeFromName, CreateGameObjectFromMetatype, Add, Remove, GetFirst,
  type counts and GameObjectList code;
* the LevelObject ctor, Load, OnSpawn, OnDespawn and GetMetatype.

Captured endpoints:

* PlayerTest, the camera, WantedLevelManager+8 and AIManager::addAI;
* Vehicle::setSpeed and the vehicle node;
* PhysicAttributes::Init and GetHeight. The height is z - 12.5 on both sides.
* the spawn object's GetPosition, SetPosition, SetRotation(quat) and clean slots.
  These keep the position per object, as the native test object does.

The inputs come from `retail_spawn_point_test --assets <dir> --dump frames.json`:

* district order;
* road flags;
* per frame: camera and player state, despawn slots, and the SpawnPoint ids that
  the OG-118 visibility pass updates.

The visibility pass itself is proven by OG-118. The oracle writes
`og117_original.trace`, and the test embeds its FNV-1a digests and line counts
(numbers only).

Native and original traces match line for line, in Release and Debug:

* **Load: 3,153 lines.** These cover every one of the 3,133 SpawnPoints:
  * position, quaternion and timer bits;
  * material, triangle and group.

  They also cover the 19 allocated groups (count, constants type, byte
  metatypes) and the Randomizer state after loading. The 3,133 come from 491
  santa_monica, 428 beverly_hills, 579 suburbs, 277 harbor, 639 hollywood,
  693 downtown and 26 prison records. The other two gameplay files hold none.
* **CreateAllSpawnInstances: 205 lines.** There are 51 pool instances:
  * three each of cop metatypes 38, 48 and 161;
  * creation events: base Load SetPosition/setSpawnType, then `clean`;
  * per slot: metatype, selector, flags, category and the released (NULL) name.
* **Frames: 613 lines.** Six scenarios of seven frames each (42 frames):
  * on foot;
  * fast vehicle (speed 150 >= 100, the offset path);
  * slow vehicle;
  * cop limit 0;
  * parked-car anchor with `PlayerTest+428 = 1`;
  * prison.

  Per frame the trace has:
  * the despawns (OnDespawn, releaseSpawnObject, GOM Remove);
  * all 18 center words;
  * every spawn event: setSpawnType, OnSpawn, SetRotation, both SetPositions,
    PhysicAttributes::Init and GetHeight, the vehicle node calls, setSpeed and
    AI;
  * the timer of every updated point;
  * the 17 type counts, the cop byte, the Randomizer state, the pool contents
    and the three list orders.

  Totals:
  * 2,403 Update calls, as the visibility pass issues them, duplicates
    included;
  * 35 spawns: 17 moving vehicles with setSpeed and AI, 2 parked vehicles
    (node only) and 16 NPCs;
  * 35 despawns.

  The car cap (3) and the cop cap (3) are both reached.
* **Randomizer.** The first five values from 0x0f0f0f0f match.

Digests: load `f70f360252beecdc`, pool `0c342c6a9f18dd71`, frames
`9e6fb997ae0e020b`. A first run used test objects whose getSpawnType was the
base `s_type` lookup. It also matched the original line for line, but with a
different frames digest (`359e465c8f6fb623`) and negative type counts, because
the parked-car releases decremented category 3. The fixture therefore
distinguishes object semantics. The final objects keep the setSpawnType value,
as Vehicle and Character do.

Run with:

```
python port/build/reviews/OG-117/og117_spawn.py   # needs frames.json from the test --dump
port/build/x64/Release/retail_spawn_point_test.exe --assets <extracted gangstar> [--dump f.json] [--trace t.txt]
```

## Limitations

* The pool instances in the retail test are `RetailLevelObject` test objects
  built by the canonical GOM from the real metatype catalogue (base
  ctor/Load/OnSpawn/OnDespawn). Their setSpawnType/getSpawnType keep the stored
  value, as Vehicle and Character do. They are not full `RetailNpc` / `RetailVehicle`,
  which need complete scene, physics and AI hosts. The oracle uses the same
  base-LevelObject capture. Per-class `OnSpawn`/`clean`/`setPosition` behaviour
  belongs to those classes. OG-339: `RetailVehicle::onSpawn` is `Vehicle::OnSpawn`
  0x30bbbd and `RetailVehicle::despawnVehicle` is `Vehicle::OnDespawn` 0x310e75 (the vt+0x1c
  `onDespawn` runs it over the OG-336 `RetailVehicleDisableHost` bound at creation, so
  `GameObjectManager::despawn` reaches it; unbound it throws), both against the original execution
  (`port/build/reviews/OG-339/og339_oracle.py`, `tests/world_host_vehicle_spawn_original.inc`,
  checked by `retail_vehicle_test`). `RetailNpc::onDespawn` rejects as unported.
* `PhysicAttributes::Init/GetHeight`, `Vehicle::setSpeed`, `AIManager::addAI`
  and the vehicle node calls are host boundaries. Their effects were captured,
  not executed.
* `GameObjectManager::despawn` and `GS3DStuff::checkForDespawn` (the despawn
  decisions) are not ported here. The test despawns everything spawned two
  frames earlier, using the original pool-branch calls.
* `SpawnPoint::spawn(int)` 0x3069f9 is not ported.
