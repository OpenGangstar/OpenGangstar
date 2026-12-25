# Original GameObjectManager loading (OG-116)

Status: **implemented** in `retail_game_object_manager.h/.cpp`, with
`tests/retail_game_object_manager.cpp`. Every retail level object file and every
valid metatype payload loads natively. The resulting creation sequence matches
original ARM execution line by line. The derived object kinds (Vehicle, NPC,
Weapon, SceneCamera and the others) are **not ported**. They are reached through
a required creator interface. See "Boundaries".

| Original (Thumb) | Native |
| --- | --- |
| `LoadGameObject(DataStream&)` 0x315675 | `RetailGameObjectManager::loadGameObject(CityDataStream&)` |
| `CreateGameObjectFromMetatype(int)` 0x315969 | `createGameObjectFromMetatype(index)` |
| `LoadSpawnPoints(const char*)` 0x315c61 | `loadSpawnPoints(path, bytes)` |
| `Load(char*)` 0x315d41 | `load(path, bytes)` |
| `Structs::*::Read` 0x3150b1..0x315674 | `Retail*Record` readers, over `CityDataStream` |
| `DataStream` ReadInt, ReadAndAllocateString, ReadBoolean, Peek4, Tell, Seek | `CityDataStream` (in `metatype_loader`) |

`SpawnGameObject` 0x315a15 is ported by OG-136 as `spawnGameObject(index)`
(WORLD_LOAD.md): the wrapper, `Add(object, selector)`, then the name delete.

## Composition

`RetailGameObjectManager` is the canonical game-object owner. It holds:

* the three intrusive `RetailGameObjectManagerLists`. The manager is their
  required `RetailGameObjectLifetime`.
* the one `RetailLevelObjectWorld` that every object borrows. Its owners are the
  tables, the metatype catalogue, the OG-103 `RetailScenePoolManager`, the graph
  and the target and highlight hosts.
* the sole `shared_ptr` of every object it created. This replaces the original
  raw `new`.

The ownership map is not an order, name or type registry. List order, names and
categories live only in the objects and the intrusive lists. Every destroy path
first calls `preflightDestroy`, which rejects an object the manager does not
own and every object with another strong owner (OG-106). `destroy` then
releases the sole owner, so the destructors run synchronously at that call.

The lists are destroyed first. Their embedded destruction runs the original
`Clear`, which destroys linked objects while the ownership map and the world
still exist. Objects that are owned but not linked are released next, in an
unspecified order. The original never frees them.

`RetailGameObjectManagerOwners` borrows:

* `gameFactory`, the `CGameFactory::getInstance` boundary used by the basic
  LevelObject Load.
* `creators`, a `RetailGameObjectFactory`. It is required and has no default.

## LoadGameObject dispatch

`loadGameObject` peeks the tag, runs the original typed reader for that tag, and
dispatches:

| Tag | Reader | Creator (constructor; Load) |
| ---: | --- | --- |
| 3 | `Structs::Car` = Vehicle::Read 0x315165 | `createVehicle` (0x30a955; 0x30ff41) |
| 4 | Weapon::Read 0x315485 | `createWeapon` (0x330549; 0x330665) |
| 5 | NPC::Read 0x3153a5 | `createNpc` (0x2fe3c9; 0x2fdcfd) |
| 6 | Checkpoint::Read 0x315585 | `createCheckpoint` (0x2f76bd; 0x2f7601) |
| 13 | `CheckpointShop` = Checkpoint::Read | `createShop` (0x305d55; 0x305d81) |
| 7 | SceneCamera::Read 0x315501 | `createSceneCamera` (0x334fa1; 0x334fe9) |
| 10 | Marker::Read 0x31541d | `createTransformation` (0x3079ed; 0x30785d) |
| 12 | Rocket::Read 0x315355 | `createRocket` (0x32fd91; 0x32fb19) |
| 14 | Path::Read 0x315629 | `createPath` (0x300c8d; 0x300bc5) |
| 15 | Item::Read 0x31544d | `createItem` (0x2fc3e5; 0x2fc6bd) |
| 9 | SpawnPoint::Read 0x3155c5 | `createSpawnPoint` (0x306df1; 0x306b11), returns nothing |
| 0 and every other signed tag | GameObjectBasic::Read 0x3150f1 | native `RetailLevelObject` + `load` with `gameFactory` |

Each creator constructs its genuine object, runs its genuine Load with the
decoded record, and returns the LevelObject base. The manager then adopts the
object and calls virtual `warmUp()` on that base.

`adopt` rejects these returns, which break the contract:

* a null pointer;
* a pointer that another strong owner also holds;
* an object that is already linked to a list.

SceneCamera uses multiple inheritance, with Camera as the first base. Its
creator returns its upcast `RetailLevelObject` base, which is the native form of
the original `complete+28`. WarmUp runs on that base. A test object with a
`CameraPart` first base checks that the returned pointer differs from the
complete object.

SpawnPoint: `createSpawnPoint` runs the side effect (the SpawnPoint keeps itself
in its own registry through `add(this)`). `loadGameObject` then returns nullptr
without calling WarmUp, and the manager never owns that object.

The typed readers keep the original field order and offset names. Fixed-point
words are read as `float(int) * (1.0f/65536.0f)`. Booleans are one byte, and
any nonzero byte is true. Count-prefixed values (Path, SpawnPoint) reject a
negative or oversized count before allocating. The original would call
`new int[count]` unchecked.

## Metatype wrapper

`createGameObjectFromMetatype(index)` runs `loadGameObject` over a stream of
the indexed catalogue payload. After it returns, including WarmUp, the wrapper
stores `index` into byte 36 (`overwriteMetatype`). The value stored before that
point is LevelObject Load's own name lookup, and the two can differ.

Two cases throw as checked domains:

* an index outside the catalogue. The original indexes unchecked.
* a SpawnPoint payload. The original stores through NULL+36 after the
  SpawnPoint side effect, which harness execution confirmed. Native code
  throws after that same side effect.

Invalid type -1 slots take the original basic-fallback path. The three retail
slots (52, 53 and 127) are truncated or carry an invalid string length, so the
native reads throw. That original path was not executed for them. The list respawn path's
`RetailGameObjectLifetime::createFromMetatype` uses this wrapper.

## Load and LoadSpawnPoints

`load(path, bytes)` reads the original framing:

1. Read the signed count. The loop runs only while i < count.
2. For each record, read the signed size and compute end = Tell + size.
3. Peek the tag.
   * In `load`, a SpawnPoint record (tag 9) is skipped. Every other record runs
     `loadGameObject`.
   * In `loadSpawnPoints`, only tag 9 records run `loadGameObject`.
4. If Tell is not at end, seek to end. This allows the original partial reads
   that leave authored tails.
5. In `load` only, add the returned object:
   * if `flags` bit 0 or bit 1 is set, `Add(object, listSelector())`;
   * otherwise `Add(object, 2)`.

   Flags and the selector are read after WarmUp. Add keeps its own mapping:
   selector 0 goes to list 0, 1 to list 1, and anything else to list 2.

`bytes` is the ResStream image of the file. Callers supply it, for example from
`CityDistrict::objects`. Reads and seeks outside that image throw. The original
does a short read there.

## Changes outside this module (minimal)

* `metatype_loader.h/.cpp`: new `CityDataStream`, the original DataStream cursor
  over one whole stream image. It reuses the private bounded `CityDataReader` and
  the one `readBasicObject` (`readGameObjectBasic`). The result is a single
  GameObjectBasic decoder, not a second raw parser. Existing functions are
  unchanged.
* `retail_level_object.h`: `friend class RetailGameObjectManager` and private
  `overwriteMetatype`. These perform the wrapper's byte-36 store, which has no
  other legitimate writer.

## Evidence (original execution)

Ignored, reproducible artifacts are in `port/build/reviews/OG-116/`.
`og116_gom.py` builds on the OG-099 oracle (copied) and runs the original ARM
code for:

* GOM `Load`, `LoadSpawnPoints`, `LoadGameObject` and
  `CreateGameObjectFromMetatype`;
* every typed `Structs::*::Read` and `GetMetatypeFromName` (with a bounded
  `strncasecmp` import);
* BufferStream, DataStream and Stream;
* the real GOM `Add`, `getObjectList`, and `GameObjectList` Add/InsertAfter on an
  in-memory GOM with three embedded lists (OG-106);
* the real LevelObject constructor 0x3167a5, Load 0x316fed and WarmUp 0x3167dd.

Its inputs are every `*_gameplay.gmap` (ten files: nine districts plus
`empty_gameplay.gmap`) and `metatypes.gmap`. `ResStream(filename)` is captured.
Execution continues in the real `BufferStream(1, size, bytes)`.

Captured derived creators work as follows:

* The constructor capture runs the real LevelObject constructor on the base
  (+28 for SceneCamera).
* The Load capture runs the real `LevelObject::Load` on the base and skips the
  derived tail. `derived_calls.py` lists the first call of every derived Load in
  the disassembly. Each one begins with LevelObject::Load, directly or through
  Transformation, Checkpoint or Shop. The exception is SpawnPoint, which never
  calls it, so its capture only records.
* WarmUp of a derived object is a recording proxy at vtable slot 0x14.
* Scene construction, `findOrCreatePool` and the scene-node methods are
  recording endpoints.

The native test supplies the same creators. Each constructs a
`RetailLevelObject` subclass and runs the base `load`.

Native and original produce the same 33,429 trace lines, in both Release and
Debug:

* 6,490 creations: 3,164 Load objects, 3,133 SpawnPoints and 193 metatype
  wrappers, including 4 basic LevelObjects;
* 6,486 full typed-record dumps of the basic prefix and the typed tail. Floats
  are compared as bit patterns and strings as hex bytes;
* WarmUp order;
* 12,594 framed records, with typed-read end versus frame end;
* scene construction calls;
* the final object name, flags, selector and byte 36;
* exact list 0/1/2 order, from 3,164 original Add calls;
* all 17 type counts (all zero; Load never counts);
* the s_type, s_nodePoolID and s_nodePoolMinimumSize tables;
* the pool summary, which is the native OG-103 pool state against the
  original's 738 captured pool requests.

These lines are projected out of the comparison, and the reason is stated next
to each:

* Add entries. Placement is compared by the final lists.
* The internal markers for the 4 basic LevelObjects' constructor and WarmUp.
  The manager creates those objects itself.
* Individual pool requests. The comparison covers their tables and pool state
  instead.

A swapped list entry makes the comparison fail (negative control).

Per-file object counts in Load:

| File | Objects created and added |
| --- | ---: |
| beverly_hills | 389 |
| downtown | 310 |
| harbor | 812 |
| hollywood | 2 |
| prison | 315 |
| santa_monica | 374 |
| shared | 196 |
| sidemission | 12 |
| suburbs | 754 |
| empty | 0 |

SpawnPoints created by LoadSpawnPoints: beverly_hills 428, downtown 693,
harbor 277, hollywood 639, prison 26, santa_monica 491, suburbs 579, and 0 for
the other three files.

Run it with:

```
python port/build/reviews/OG-116/og116_gom.py <extracted gangstar dir>
retail_game_object_manager_test <extracted gangstar dir> port/build/reviews/OG-116/og116_original.trace
```

CTest runs the synthetic checks without retail data. They cover:

* dispatch, signed fallback, SceneCamera base and WarmUp-before-byte-36;
* SpawnPoint NULL rejection after its side effect;
* invalid slot, bad index and negative count;
* Load placement by bit 0 and bit 1, and the SpawnPoint skip;
* LoadSpawnPoints only loading SpawnPoints;
* tail-byte seek;
* genuine destruction through the lists.

## Boundaries (not claimed)

* **Derived kinds are not ported.** Their constructors, derived Load tails,
  WarmUp overrides and destructors are required creator implementations.
  Examples:
  * Item::Load and Rocket::Load delete the name after the base Load.
  * NPC, Item and Vehicle WarmUp call `SceneNodeManager::manage`.
  * Shop registers minimap tracking.
  * In the disassembly, Checkpoint::Load also reaches
    Transformation::grabSceneNode.
  * Vehicle::Load uses CCarFactory.
  * SpawnPoint has spawn-group tables.

  The proof covers the GOM dispatch, framing and placement with the genuine
  base Load state. Derived tails are not executed on either side, so any change
  they make to flags or the selector before Add is *unverified*. In retail data,
  no Item has flag 0x100 or bit 1. That rules out the Item::lock RemoveAndDestroy
  and hide branches in the source.
* Pool ids in the original probe are captured values (first-request order).
  Native ids come from the real OG-103 pool, and they agree.
* OG-136 (WORLD_LOAD.md) adds `SpawnGameObject`, the GS3DStuff::load /
  World::AddFromDescriptor driver with `LevelObject::setup` sequencing, and the
  canonical Vehicle/NPC creators (`RetailCanonicalGameObjectFactory`). Tag-3
  records now also carry their record image (`RetailVehicleRecord::encoded`)
  for the existing Structs::Car decoder. The remaining creators stay required.
  No production caller constructs the manager yet.
