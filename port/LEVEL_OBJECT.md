# Canonical LevelObject lifecycle (OG-099 research, OG-106 implementation)

Status: **implemented** (OG-106) in `retail_level_object.h/.cpp` with
`tests/retail_level_object.cpp`. The boundaries are listed under "Native
implementation" and "Remaining boundaries" below. Behavior marked *executed*
was observed by running the original retail ARM functions under the
reference-only unicorn harness. Behavior marked *unverified* was not executed
and is not implemented from this document alone.

Evidence (ignored, reproducible, not native runtime dependencies):
`port/build/reviews/OG-099/` contains `og099_oracle.py` (harness),
`og099_lifecycle.py` (63 cases), `og099_lifecycle.json`/`.log` (per-case
ordered call/write timelines, changed bytes, `GameObjectBasic` reads) and
`lifecycle.asm` (disassembly of `0x3167a4..0x317830`). The harness executes
only the LevelObject text range and the weak LevelObject defaults reached
through the real vtable. Every other callee is an explicit captured endpoint
that records its arguments and returns a configured value. Any other PC
stops the run. All 63 cases completed with no unexpected PC. Object memory was
pre-filled with `0xAA`, so written bytes and untouched bytes can be told apart.

## Original base state (ARM offsets are evidence only)

These offsets identify fields in the evidence. Native code must use named
members, full-width pointers and real inheritance, not these offsets.

| ARM off | Meaning | Constructor `0x3167a5` (executed) |
| --- | --- | --- |
| 0 | vptr | `_ZTV11LevelObject+8` |
| 4 | flags4 (LevelObject word, distinct from Character flags240) | 0 |
| 8 / 12 | intrusive previous / next | 0 / 0 |
| 16 | main scene node | 0 |
| 20 | highlight scene node | 0 |
| 24 | PhysicAttributes* (owned) | 0 |
| 28 | owned name `char*` | 0 |
| 32 | objectList (preselected/current) | 0 |
| 36 (byte) | metatype cache, 255 = unresolved | 255 |
| 40 | list selector | -1 |
| 44 | highlight icon | -1 |
| 48 (byte) | highlight pool id, 255 = none | 255 |

The constructor writes exactly 13 stores and ignores its int argument. Bytes
37..39 and every byte from 49 on are **not written**, so they stayed `0xAA`.
This includes byte 50 (`collisionCategory` in some notes). Native code must
not assume the base constructor sets them; whoever really writes them is
*unverified*.

`setup` `0x3167e1` (executed) resets the single global table set: 256 x
`s_type=-1`, `s_nodePoolID=255`, `s_nodePoolMinimumSize=0`. It makes 768 writes
in interleaved index order and touches nothing else. Without `setup`, the
retail `.data` image has only `s_type[0]=-1` and `s_nodePoolID[0]=255`; other
entries are zero. Load's first-of-type check depends on `setup` running first.

## Per-function findings (all executed unless marked)

**SetName `0x316941`**: deletes[] the old name only if it is non-NULL, then
calls strlen, new[](len+1) and strcpy. The only object write is the name field.
Byte 36 is not touched, so a cached metatype survives a rename.

**GetMetatype `0x316a51`**: calls `GameObjectManager::GetMetatypeFromName(s_gom,
name)` only when byte 36 is 255. It stores and returns only the low byte (an
endpoint result of `0x1234` stores `0x34`). If byte 36 is anything else, there
is no call and no write.

**grabSceneNode `0x316c29`** (vtable slot 0): if `s_nodePoolID[type]==255` it
returns the current scene and makes no calls. If a scene already exists, it
returns it. Otherwise it runs `SNM::getInstance`, then `SNM::grab(pool, this,
id, params)` (params is the 5th stack argument). It stores the result in the
scene field, then calls node `setPosition(0,0,0)`, `updateAbsolutePosition(0)`,
`SetMaterialFlag` 2, 4 and 16 (each true) and `setVisible(true)`. It returns
the scene field. If grab returns NULL, the original faults on the vtable
dereference at `0x316c70` (executed).

**Update `0x316cc1`** (slot 0x6c): does nothing when the pool id is 255. With a
pool, a scene and flags bit1 clear, it calls virtual slot 4 (dropSceneNode).
With a pool, no scene and bit1 set, it calls virtual slot 0 (grabSceneNode)
with (0, NULL). In every other combination it does nothing. It never reads
bit0 and never writes the object directly.

**dropSceneNode `0x316e1d`** (slot 4): it does nothing unless there is a pool
and a scene. When both a highlight and a highlight pool (byte 48 != 255) are
present, it first runs real `showHighlight(-1)`: highlight `setVisible(false)`,
main `removeChild(highlight)` and `SNM::drop(byte48, highlight)`. The highlight
field is cleared only when that drop returns true. Then it calls main
`setVisible(false)` and `SNM::drop(pool, main)`. The scene field is cleared only
when that drop returns true. A highlight with byte 48 = 255 is ignored.

**disable `0x316e81`** (slot 0x78): returns at once if bit0 is clear. The
executed order is:
1. `GetPlayer`. If `Player+264` (the Character target at Character+260) equals
   this, it calls `GetPlayer` again and then virtual slot 0xdc on `Player+4`,
   which is the raw `Character::SetTarget(0)` `0x2f147d` (confirmed from the
   PlayerTest vtable, so none of the rich Player-target effects run). Then
   `Lock::getInstance` reads Lock+4 *fresh*. Only if that still equals this
   does it call `Lock::getInstance` and `Lock::setTarget(0)`. If the Player
   callback has already cleared Lock, `setTarget` is not called. Lock is never
   checked when this is not the Player target.
2. `flags &= ~0x403` (one store, after the target clearing). `s_gom` is loaded
   before this store.
3. If there is a scene: `setVisible(false)`, then virtual dropSceneNode if a
   pool exists.
4. GOM virtual `Remove(this)` (GOM slot 8), then `GOM::Add(this, 2)`.
5. Virtual `getSpawnType` (base: `s_type[type]`), then
   `RemoveGameObjectOfType(that)`. Then virtual `setSpawnType(s_type[type])`
   (base no-op) and virtual `clearPhotographed` (base no-op).

**enable `0x316f55`** (slot 0x74): always stores `flags &= ~0x400` first, even
when already enabled. If bit0 is still set, it returns. Otherwise:
`flags |= 3`. With a pool and no scene, it calls virtual grabSceneNode(0, NULL).
Then, if there is a scene, it calls `setVisible(true)`, so a freshly grabbed
node receives setVisible(true) twice. Then come GOM `Remove`, `GOM::Add(this,
0)` and `AddGameObjectOfType(s_type[type])`. That last call reads the table
directly, not virtual getSpawnType, unlike disable.

**Load `0x316fed`**: `GameObjectBasic` reads (executed): +4 name, +0xc list,
+8 flags, +0x14 highlight icon, +0 type, +0x20 pool minimum, +0x18 sceneName,
+0x1c nodeName, then +0x24/28/2c position, +0x30/34/38 rotation (degrees) and
+0x3c/40/44 scale (percent). Field +0x10 is never read by base Load. The order
is:
1. It takes the name pointer itself (no copy). The previous name pointer is
   overwritten **without delete[]**. It writes list +40 and flags +4, then calls
   GetMetatype (cached-byte rule applies) and stores byte 36 a second time.
   It writes icon +44.
2. If `s_type[type]==-1`, it sets `s_type=data.type` and
   `s_nodePoolMinimumSize=data.poolSize` (byte). An existing entry is kept,
   including its minimum.
3. If sceneName is nonempty: a nonempty nodeName gives `constructNode(scene,
   node, factory)`, chosen before the 0x200 test. Otherwise flag 0x200 gives
   `findOrCreatePool(scene, s_nodePoolMinimumSize[type], factory)`, which is
   stored to `s_nodePoolID[type]` on **every** such Load. Otherwise it calls
   `constructScene`. If sceneName is empty, nodeName contents are not read and
   the existing scene is kept.
4. It always calls delete[] on nodeName (when non-NULL), then virtual
   SetPosition(vec) and SetRotation(euler). These run even without a scene.
   With a scene they reach node setPosition and updateAbsolutePosition, then
   `quaternion::set(deg*0.017453292)` and setRotation.
5. If there is a scene: SetMaterialFlag 2, 4 and 16, SetColor type3=ff000000,
   types 0, 1 and 2=ffffffff, `setScale(scale*0.01f)`,
   `setVisible((flags&3)==3)`, updateAbsolutePosition, then
   `Application->device->getSceneManager()->getRootSceneNode()->addChild`.
   With empty sceneName and a prior scene, all of this is applied again to the
   **prior** scene, including a second root addChild. A pooled Load grabs no
   node.
6. `objectList = GOM::getObjectList(list)`. This preselects the list and does
   not link the object. Then virtual `setSpawnType(s_type[type])` and
   delete[] sceneName.

The data record itself is never written. A Load with nonempty sceneName over a
prior scene overwrites the scene pointer without releasing it (`0x31721a`).
OG-106 executed this: the prior node gets no setVisible, remove or drop.

**Destructor D2 `0x3172e5`** (D0 `0x317241` is the same plus operator delete):
1. Stores the base vptr.
2. Calls `Application::GetInstance()->device->getSceneManager()` and discards
   the result.
3. If byte 48 != 255 and a highlight exists: `SNM::drop(byte48, highlight)`.
   The highlight field is **not** cleared.
4. If there is a scene and a pool: direct dropSceneNode. With the highlight
   still set, this repeats the highlight return: setVisible(false),
   removeChild and a second `SNM::drop`. Without a pool: node `remove()`
   (slot 0x78) and then `IReferenceCounted::drop` on the virtual-base-adjusted
   pointer. The scene field is not cleared on that path.
5. delete[] name. The field is not cleared.
6. If physics exists: `~PhysicAttributes`, operator delete, then physics=0.

The destructor never touches flags, previous/next, objectList, the target or
Lock, and makes no GOM call or type-count change. So it does not unlink and
does not clear targets. If `SNM::drop` is modeled with the OG-100 policy
(returning an already-free node gives false), the second highlight drop returns
false and the highlight field keeps its stale pointer.

**OnDespawn `0x31780d`** clears bit0. **OnSpawn `0x317819`** sets bits
0x81. Each is a single word read-modify-write.

## Native implementation (OG-106)

`retail_level_object.h/.cpp` implement `RetailLevelObjectTables` and
`RetailLevelObject`. One physical object implements `RetailTargetEntity`,
`RetailGameObjectListEntity` and `RetailScenePoolOwner` (pool callback slot 8),
and derives from `std::enable_shared_from_this`. It owns the single list hook,
flags4, the scene and highlight identities, the construction reference of a
non-pooled scene, physics and the name. There is no proxy, snapshot, registry,
second table or alive flag. A canonical Character will derive from it and own
its one `RetailCharacterTarget` bound to `*this`.

| Original | Native |
| --- | --- |
| ctor `0x3167a5` | `RetailLevelObject(world)`; the ignored int has no parameter. Bytes 37..39 and 49+ stay unmodelled |
| s_type / s_nodePoolID / s_nodePoolMinimumSize | one world-owned `RetailLevelObjectTables` (default = retail `.data` image) |
| setup `0x3167e1` | `RetailLevelObjectTables::setup()`, once per world before any Load |
| SetName / GetMetatype | `setName` (rejects embedded NUL) / `metatype()` via `CityMetatypeCatalog::find` |
| Load `0x316fed` | `load(CityGameObjectBasic, RetailLevelObjectFactory&)`; the record comes from `readCityGameObjectBasic`, which runs the existing bounded `readBasicObject` over a catalogue payload |
| grab / drop / Update | `grabSceneNode` / `dropSceneNode` / `update`, through `RetailScenePoolManager` |
| showHighlight(-1) | `showHighlight(icon < 0)`; `icon >= 0` rejects as not ported |
| enable / disable | same names, exact executed order, using `RetailGameObjectManagerLists` |
| OnSpawn / OnDespawn | `onSpawn` / `onDespawn` |
| GetPosition / isDead | `getPosition` (cached absolute translation, original vt+0xb8 getAbsolutePosition) / `isDead` (base returns true) |
| WarmUp, setupSceneNode, setSpawnType, clearPhotographed | virtual, with the original empty bodies |
| D2 / D0 | `~RetailLevelObject`, run synchronously when the manager releases its one owner |

`levelCategory()` is `s_type[metatype]`, the table read that the original's
callers make. It is not the virtual `getSpawnType`, which a Vehicle and a
Character answer with their stored spawn type (OG-670). The metatype cache is the original byte, and 255
means unresolved. A lookup miss (-1) stores 255, as the original does.

### Bound owners and required interfaces

`RetailLevelObjectWorld` borrows the genuine owners. All are required, with no
defaults, and all must outlive every object:

* Tables, catalogue, GOM lists, the OG-103 scene pool and the global
  `RetailActorGraph` (the Application device scene manager and its root).
  Scene-node operations use the real `RetailActorSceneNode` (setPosition,
  setRotation, setScale, updateAbsolutePosition, setVisible),
  `setRetailActorMaterialFlag`, `setRetailActorColor` and
  `retailSceneEulerQuaternion`. The last is the existing Euler set `0x2185c9`,
  generalized from yaw.
* `RetailLevelObjectTargetHost`: `player()` resolves the Player's single
  common `RetailCharacterTarget` on each call (GetPlayer). Disable compares it
  through `RetailCharacterTarget::refersTo` and clears it through `setRaw`.
  `lock()` resolves the Lock owner on each call, and `RetailLevelObjectLock`
  adds the fresh Lock+4 identity read to `RetailPlayerTargetLock`.
* `RetailLevelObjectFactory` (CColladaDatabase): `constructScene`, the same
  boundary the pool uses, and `constructNode`. Load stores a NULL construction
  as "no scene", which is the original executed branch.
* `RetailLevelObjectHighlightHost::removeChild(main, highlight)`. The native
  graph owns only global-root children, so the nested highlight edge belongs to
  the unported showHighlight(icon >= 0) producer.
* `RetailLevelObjectPhysics`: the owned PhysicAttributes, whose genuine
  destructor is `~PhysicAttributes`. Producers hand over physics with
  protected `adoptPhysics`, and record a grabbed highlight with
  `attachHighlight`. These record a result. They create nothing.

### Settled blocker: GOM Remove on a preselected, unlinked object (executed)

`og106_blocker.py` executes the real `GameObjectManager::Remove` (GOM vtable
slot 8 = `0x314f15`, which dispatches `GameObjectList` vtable slot 0xc),
`GameObjectList::Remove 0x314b29`, `GOM::Add`, `GameObjectList::Add` and
`InsertAfter`, `getObjectList` and the type-count methods. It runs them with
the real LevelObject enable, disable and Load on an in-memory GOM that has three
real embedded lists. Results are in `og106_blocker.json`:

* enable or disable of a Load-preselected object that was never linked runs.
  Remove writes no list endpoint and no neighbour. It writes only the object's
  previous, next and objectList (all to 0) and returns NULL, even when the
  preselected list holds other entities. Add then links the object into list0
  (enable) or list2 (disable). Direct GOM Remove behaves the same way.
* With objectList NULL (constructed, never loaded), enable and disable fault
  at `0x314f1a`, the NULL list vtable read. This happens after their flag
  writes, and after GetPlayer in disable.
* Re-Loading a linked object overwrites objectList with the selected list,
  even a different list, while the object stays physically linked elsewhere.
  The later Remove would then corrupt both lists.
* A Load with a nonempty sceneName over a prior scene overwrites the pointer.
  The prior node gets no setVisible, remove or drop (now executed).

Native behaviour matches. `RetailGameObjectList::remove` accepts an unlinked
entity whose preselected list is this list, clears the hook and returns
nullptr. A NULL list still throws (checked) at the original faulting point,
after the same flag writes. A Load that would reselect a different list for a
linked object throws before any mutation (checked). A same-list re-Load is
allowed.

### Destruction

1. Every manager destroy path calls the new required
   `RetailGameObjectLifetime::preflightDestroy` before its first mutation:
   manager `removeAndDestroy` (before the category decrement), list
   `removeAndDestroy` (before the unlink), and list `clear` and `clearLists`
   (every entity in every list before the first destruction).
   `RetailLevelObject::preflightDestroy` throws unless the manager's
   `shared_ptr` is the only strong owner. An active serial target lease or any
   other owner is rejected.
2. `destroy(entity) noexcept` releases that sole owner, so C++ destruction runs
   at that call. Derived destructors run first, then the base runs the exact D2
   order. The scene-manager lookup has no native effect. Then come the highlight
   return (field kept); pooled direct `dropSceneNode`, which repeats the
   highlight return, or the non-pooled root `removeChild` plus release of the
   construction reference; the name; and physics. Destroy never unlinks, makes
   no GOM call or count change, and clears no Player or Lock target. A weak
   target that outlives its entity throws on resolution.
3. When a pooled drop returns false (for example, a constructed scene while
   the type has a pool), the original graph edge stays. The hidden scene stays
   in the root and only the native construction reference is released.

### Deviations (each checked or memory-only)

* **NULL pool grab** throws a checked error. The original faults at
  `0x316c70`. The OG-103 pool returns NULL only for an invalid pool id.
* **Double pool return** (the highlight return repeated by D2, or a wrong
  scene) is the OG-103 pool's defined `false`, which matches the modelled
  original. The field stays set.
* **Re-Load leaks are released natively (memory only).** The previous name is
  freed. An overwritten construction reference is dropped, but the prior
  scene keeps its original graph edge and visibility. An overwritten
  pool-owned scene stays used in its pool, as in the original.
* Checked domains, all at the original faulting or corrupting point: NULL
  objectList in enable or disable; a linked re-Load into another list; a
  metatype lookup without a name; GetPosition without a scene; a host with no
  Player; a pool id >= 255; showHighlight(icon >= 0) (not ported); an invalid
  manager category in the type counts.
* A pool-owned scene reached by the non-pooled D2 path happens only when tables
  `setup()` runs after a grab, which is outside the per-level order. Native
  reproduces only `remove()`, never a drop of the pool's reference.

### Verification

`tests/retail_level_object.cpp` replays all 63 OG-099 cases. The generated
table comes from `port/build/reviews/OG-106/og106_lifecycle.py`. That script
re-executes the unchanged OG-099 cases, asserts their timelines are identical to
`og099_lifecycle.json`, and records labeled field identities. For each case:

* The ordered native calls must equal the projection of the original timeline.
  The projection covers virtual self-calls, scene construction, GetPlayer,
  Lock lookup and Lock `setTarget`, the highlight `removeChild` and
  `~PhysicAttributes`. A captured `findOrCreatePool` becomes the real pool's
  `extend(min)` constructions.
* Every field the original call changed must have the labeled after-value, and
  every other field must stay unchanged.

Effects owned by real native components are checked by their resulting state:
node TRS, visibility, materials, colors, graph order, pool used/free state,
list membership and counts. The executed Euler conversion is compared exactly.

* Where the probe configured a false SNM drop, the native false is genuine (a
  non-pooled scene or an unused highlight).
* GetMetatype's `0x1234` endpoint becomes catalogue index 52.
* The category value 42 (out of the 17-entry count array) is replaced by 4.
* Player and Lock *after* values are native real effects, because the probe
  captured those setters.
* D2 and D0 field changes die with the object. Their calls, the
  derived-before-base order and the external pool and graph effects are
  checked instead.

Separate tests cover the blocker scenarios, lease rejection on all three
destroy paths with no mutation, the missing automatic target clearing,
`readCityGameObjectBasic` over an encoded payload, re-Load release, the GOM
`update` dispatch and the checked domains.

## Derived kinds (OG-155): Transformation, Checkpoint, Shop, Item, Path

Status: **implemented** in `retail_level_object_kinds.h/.cpp` (Shop::Update and
Shop::trigger in `retail_level_object_kinds_shop.cpp`; the menu's map state is
`RetailMenuMapState`, distinct from the minimap's `RetailMapState`), with `tests/retail_level_object_kinds.cpp`. The
creators are in `retail_world_load.*` (WORLD_LOAD.md, "Canonical creators").

Each object is ONE C++ object derived from `RetailLevelObject`. The verified
components are composed, not copied:

| Original | Native | Composed component |
| --- | --- | --- |
| Transformation ctor 0x3079ed, D2 0x30792d | `RetailTransformation` | |
| Transformation::Load 0x30785d | `RetailTransformation::load(RetailMarkerRecord)` | `RetailLevelObject::load` with CGameFactory |
| GetPosition 0x30783d, GetRotation 0x307805, SetPosition 0x30784d, SetRotation(euler) 0x307981, SetRotation(quat) 0x3077f1 | overrides of `getPosition`, `setPosition`, `setRotationEuler`, `setRotation`; `getRotation` | `retailSceneEulerQuaternion` (quaternion::set 0x2185c9) |
| grabSceneNode 0x3078b1, dropSceneNode 0x3078a5 | overrides | `RetailLevelObject` grab / drop |
| GetRight 0x307809, GetFront 0x30794d | overrides (OG-156): stored rotation times (-1, +0, +0) / (+0, -1, +0) | `retailVehicleRotate` (quaternion::operator*(vector3d) 0x251d99) |
| SceneCamera ctor 0x334fa1, Load 0x334fe9, D2 0x334f71 (OG-156) | `RetailSceneCameraObject` (Camera part first, Transformation base = the original +28) | `RetailSceneCamera::load` (OG-126); `RetailLevelObject::load` with CGameFactory |
| Checkpoint ctor 0x2f76bd, Load 0x2f7601 | `RetailCheckpointObject` | `retailCheckpointLoad` (OG-119) |
| Checkpoint::Update 0x2f76f1, show 0x2f7809, hide 0x2f77b9, enable 0x2f7569 | `update`, virtual `show` / `hide`, `enable` | `RetailCheckpoint` (OG-119) through `RetailCheckpointBridge` |
| Checkpoint::grabSceneNode 0x2f763d, SetPosition 0x2f7539 | overrides | host `loopCheckpointAnimation` |
| Shop ctor 0x305d55, Load 0x305d81, D2 0x305df1 | `RetailShopObject` | `RetailMiniMap::registerForMapTracking` / `deregisterForMapTracking` (MINIMAP.md) |
| Shop::Update 0x305f5d, trigger 0x305e29 | `update`, `trigger` | `retailShopUpdate` / `retailShopTrigger` (OG-130) through `RetailShopBridge` |
| Item ctor 0x2fc3e5, Load 0x2fc6bd, D2 0x2fc3c5 | `RetailItem` | |
| Item::WarmUp 0x2fc2b1, setupSceneNode 0x2fc2e5 | `warmUp`, `setupSceneNode` | `RetailScenePoolManager::manage(pool, this, 2)`; host `setupItemSceneNode` |
| Item::Update 0x2fc749, lock 0x2fc67d, unlock 0x2fc125, unlocked 0x2fc12d, hide 0x2fc519, show 0x2fc56d | same names | `retailDisplayOnMinimap` (ScriptManager::displayOnMinimap) |
| Item::grabSceneNode 0x2fcbdd, dropSceneNode 0x2fc371, SetPosition 0x2fc299 | overrides | pool grab / drop of the billboard; hosts `animateItem`, `placeItemBillboard`, `showItemBillboard` |
| Path ctor 0x300c8d, Load 0x300bc5, D2 0x300b99 | `RetailPath` | `RetailNpcPath` (its load host runs `LevelObject::Load`) |

The class statics (`s_numHealthCrate`, `s_numArmorVest`, `s_numShopWeapon`,
`s_numShopRental`, `s_bTutoCallContact`) are one
`RetailLevelObjectKindsGlobals`. Every unported callee is a required
`RetailLevelObjectKindsHost` method naming its original call; none has a
default.

### Executed facts (from the disassembly and the oracles)

* No kind overrides OnSpawn, OnDespawn or disable; only Checkpoint overrides
  enable (Shop inherits it); Item and Checkpoint override Update; only Item
  overrides WarmUp and setupSceneNode. Shop's `setAnimation(0, 1, true, false,
  false)` (vt+0x90) resolves to `LevelObject::setAnimation` 0x2f1445, `bx lr`.
* Transformation stores its own position and rotation. Its `SetRotation(euler)`
  never touches the scene, so a loaded Checkpoint scene keeps its pool pose;
  Transformation::grabSceneNode applies the stored transform to a grabbed node.
* Transformation::Load stores `unknown72` / `unknown76` as halfwords and clears
  both when the material id is above 59999. The ctor writes neither (native
  `std::optional`, unset). Path::Load calls `LevelObject::Load` directly, so a
  Path never writes them.
* Checkpoint::Load in the original is `Transformation::Load` plus four stores.
  It does not call grabSceneNode: the grab (with its animator loop) happens
  in show, enable or `LevelObject::Update`.
* Shop D2 deregisters from the MiniMap **before** the Checkpoint / Transformation
  / LevelObject D2 (which returns the pooled scene). Item D2 is only
  ~Transformation: the billboard is **not** returned (the case oracle keeps
  the billboard pool used). Path D2 deletes the waypoints first; natively the
  `RetailNpcPath` member is released before `~RetailTransformation`.
* Item::Load runs `lock()` for an itemType-3 Item at wanted level 0, then
  `+96 = +92 - 1`; `lock()` with flags 0x100 calls `dropSceneNode` and
  `GameObjectManager::RemoveAndDestroy(this)` (GOM vt+0xc).

### Checked native deviations

* Item `lock()` with flags 0x100 destroys the object; the original then still
  stores +96 into the freed object (Load and Update). That store is not
  reproduced.
* The original NULL dereferences reject: Transformation::grabSceneNode without
  a scene, Item::grabSceneNode without pool parameters or billboard, Item::show
  without a billboard.
* Reading an unset Shop id (metatype 31 / 33 before Load) and Path::getSize /
  getWaypoint before Load reject (the original reads unwritten words).
* The MiniMap identity of a LevelObject is its native address
  (`retailMinimapObjectId`).
* `RetailNpcPathSource::sourceIndex` is 0: no catalogue index reaches Path::Load.

### Verification

* World load (WORLD_LOAD.md, OG-155): every retail object of the four kinds
  (92 Items, 359 Checkpoints, 11 Shops, 84 Paths) is created by the real ctor
  and Load in the original world-load run and compared state line by state
  line.
* `og155_cases.py` executes 46 ORIGINAL lifecycle cases: Checkpoint::Update
  (shown bit x pool x the 1e8 distance boundary, hide of a scene), the
  Checkpoint::enable tutorial branches, base disable / OnSpawn / OnDespawn
  through the Checkpoint vtable, Checkpoint D0, Shop::Update's closest-shop
  branch (radius boundary) and Shop D0 with and without a MiniMap, and
  Item::Update (lock timer, wanted gate, lock with hide, show and hide at the
  25e6 boundary, billboard grab / drop) and Item D0. The fixture
  (`tests/retail_level_object_kinds_original.inc`, numeric only) holds each
  case's inputs, the projected host-call tokens and the after-state (flags,
  scene, list, pool use of the main and billboard pools, MiniMap entries,
  `s_bTutoCallContact`, the Item words, the Shop trigger). The native test
  reaches every starting state through the native Load, `lock` and
  `grabSceneNode`, runs the native function and compares both.
* Shop::Update's repair branch and Shop::trigger are the OG-130 functions,
  verified there; this task does not run them again.

### OG-156: Transformation and SceneCamera as their own kinds

* `createTransformation` creates `RetailTransformation` itself (tag 10). Its
  WarmUp is the empty `LevelObject::WarmUp` (vtable slot 0x14 = 0x3167dd).
* `Transformation::GetRight` 0x307809 / `GetFront` 0x30794d are
  `quaternion::operator*(vector3d)` 0x251d99 (GOT 0x4b1a44) of the stored
  rotation (+0x40) and the stack constants `{0xbf800000, 0, 0}` /
  `{0, 0xbf800000, 0}`, i.e. (-1, +0, +0) and (+0, -1, +0). They read no
  scene (LevelObject::GetRight 0x317855 / GetFront 0x31782d negate the
  cached absolute matrix columns instead). Native: `retailVehicleRotate`
  (the VEHICLE.md transcription of 0x251d99).
* `SceneCamera` (0x7c bytes): `Camera()` 0x331cd1 at +0 (vtable, position
  +4, lookAt +0x10, all zero), `Transformation(7)` at +28 with SceneCamera's
  secondary vtable (Transformation's slots, SceneCamera thunked
  destructors, LevelObject::WarmUp), +0x70..+0x78 zero, then the empty
  `SceneCamera::init(NULL, 0)`. `SceneCamera::Load` 0x334fe9 calls
  `LevelObject::Load(+28, CGameFactory::getInstance)` (not
  Transformation::Load, so +0x50 / +0x52 stay unwritten), then vt+0x30
  `Transformation::GetPosition` for the Camera position and `i2f` of the
  record words +0x58 / +0x5c / +0x60 for the look-at. Native:
  `RetailSceneCameraObject` (the Camera part is the first base;
  `RetailSceneCamera::load` from OG-126 is composed).
* Verification: every retail Transformation (1,529) and SceneCamera (950)
  is created by the real ctor and Load in the original world-load run, and
  the real GetRight / GetFront run on all 3,025 Transformation-derived
  objects; both are compared bit for bit (WORLD_LOAD.md, "OG-156").

### OG-195: the production kinds host (K27)

`RetailWorldKindsHost` (world_host_kinds.h) is the production `RetailLevelObjectKindsHost`. The world
session composes one (`RetailWorldSession::kindsHost`) and hands it to the canonical creators, so every
Item / Checkpoint / Shop / Path / Transformation / SceneCamera the world load creates calls it. The
session no longer borrows a K27 facade: `RetailWorldSessionOwners::kindHost` is gone, `kindsMenus` (K42) is
new. The method table, with addresses, is the header comment; the facts the bodies rest on:

* **Executed (og195_oracle.py, unicorn over the original).** The oracle rows are
  tests/world_host_kinds_original.inc, 159 rows.
  * `Checkpoint::grabSceneNode` 0x2f763d. With an animator, only the first one is touched:
    * `ISceneNodeAnimator::setAnimationClip` 0x288219 is timeline +8 vt+0x10, `CTimelineController::setClip(0)`;
    * then `getTimelineCtrl` 0x288289 (+8) vt+0x40 `setLoop(1)`;
    * neither checks +8, and an empty list makes no call.
  * `Item::animate` 0x2fcb9d checks the list size and the controller, then runs `setLoop(loop)` and
    `jumpTo(controller +0x10)`, the clip start.
  * `Item::grabSceneNode` 0x2fcc2c..0x2fcca4: the billboard's `setScale(glow getScale)`, then
    `setPosition(root getPosition + glow getPosition)` (float adds, local positions), then
    `updateAbsolutePosition(0)`.
  * `Item::show` 0x2fc56d calls the billboard's `ISceneNode::setVisible(1)`: the
    CustomBillboardSceneNode secondary vtable slot 0x50 is the plain 0x27305d.
  * `PlayerTest::setClosestShop` 0x301091 runs the previous Shop's `trigger(false)` only when it is
    non-NULL and different.
  * Single loads and stores:
    * `isRichAsCroesus` 0x300de5: the +0x1a0 byte.
    * `MenuManager::setTutorialIds` 0x2e3e8d / `setRepairCost` 0x2e3eb5: +0x48 / +0x4c / +0x50.
    * `getDepth` 0x2e465d: +0xbc ->+0xe4.
    * `ScriptManager::getMission` 0x33d08d (+0x3c) and `Mission::failureCount` 0x335ca5 (+0xec).
  * `ScriptManager::message` 0x33e8c1 calls `Mission::message` only with a Mission.
  * `PlayerTest::getVehicle` 0x301231 returns NULL in a cinematic unless the +0x178 byte is set or the
    blocking commands are skipped.
  * `Vehicle::getMaxHealth` 0x307b61 / `getHealth` 0x307b69 read +0x394 / +0x398.
  * `Shop::Update` (metatype 32) and `Shop::trigger` over those real bodies: 10 cases (trigger, the full
    health and poor messages, rich as Croesus, the range, the 0x400 flag, no vehicle, a cinematic).
* **Read from the disassembly.**
  * PlayerTest +4 vt+0xbc (the Character part's vtable inside PlayerTest's group) is the non-virtual
    thunk 0x30121c to `PlayerTest::getVehicle`. So `playerDriving` and `playerHasVehicle` are the
    same body.
  * PlayerTest +0xf0 is Character +0xec, `RetailCharacter::flags240`.
  * `Vehicle::Load` stores Car +0x80 at +0x398 (health), Car +0x9c at +0x394 (max health) and Car +0x5c
    at +0xc0 (repair price) (0x31005e, 0x310092, 0x31009c): `RetailVehicle::Tuning`.
* **Native owners.** No state is copied.
  * The application's: the CameraManager camera node, the CHudManager MiniMap, the MenuManager
    (`getDepth` added to `RetailMenuManager`: the MenuFX depth its host answers) and the tutorial owner
    (`RetailWorldWantedTutorial`, the one K32 uses).
  * The session's: the ScriptManager (`RetailSessionHost::mission()` gained a non-const overload for
    `Mission::message`), the WantedLevelManager, K13 `RetailWorldAchievements`, K30 mission host,
    `GS3DStuff::playerTest`, scene pools and tables.
  * PlayerTest +0x140 holds the host's `RetailPlayerShop` view of the Shop. A view outlives its Shop
    and refuses once the Shop is gone (the original reads the freed Shop).
  * `Item::s_billboardFactory` is the host's `RetailGameBillboardFactory`.
* **Dependencies (no defaults).**
  * K20 `RetailSpawnSeatVehicles`: the Vehicle of the Player's seat.
  * K38 / K42: `setTutorialIds`.
  * K42 `RetailWorldKindsMenus`: `StateMachine::pushState<GSCarRentalMenu>` 0x305d35,
    `<GSWeaponShopMenu>` 0x305cd9 and `<GSCarRepairMenu>` 0x305cf9.
  * The Player rows run on `RetailPlayerObject`. Its `getVehicle` reaches the K04 Player host's K07
    `isInCinematic` part (strict in the session test).
* **Animator lists (OG-246).** Every factory construction, CGameFactory included, runs the
  `constructScene(true)` animator tail, so `loopCheckpointAnimation` and `animateItem` read the
  original's list: an empty list takes the original's empty-list branch (0x2f764e / 0x2fcbb4).
* **Verification.**
  * world_host_kinds checks the oracle rows over synthetic scenes, the menu manager, a RetailMission,
    the detached-animator refusal and the dependencies.
  * world_host_kinds_assets runs the 11 retail Item glow models through `setupItemSceneNode` (the
    host's billboard pools), `placeItemBillboard` and `showItemBillboard`. It runs every retail
    checkpoint / shop model through `loopCheckpointAnimation` over its DefaultFactory animator and over
    its CGameFactory construction (the same animator count, setClip(0) / setLoop(true)).
  * retail_world_session_assets checks the session rows: MiniMap, WantedLevelManager, camera, the two
    glow pools, Mission, and the Player rows against the oracle. It runs `setClosestShop` and
    `playerClosestShopIs` over the 11 retail Shops, and checks the K07 stop of `getVehicle` and a
    retail Shop's `show`, which completes (its CGameFactory scene loops clip 0).

### OG-348: Item::pickup's Item.cpp steps

`RetailItem::isUsable` 0x2fc495, `add` 0x2fca3d, `addWeapon` 0x2fc941, `addAmmo` 0x2fc909 and
`playPickupSound` 0x2fcef9 are native members of the canonical Item. Their callees are the new
`RetailItemPickupHost` (retail_level_object_kinds.h), reached through
`RetailLevelObjectKindsHost::itemPickup`. `GS3DStuff::checkPickableProximity` 0x2deba1 reaches them through
`Item::pickup` 0x2fcff9 (`retailItemPickup`, world_host_gs3d.cpp) once the separate routing hunk replaces
its three `std::logic_error` stops.

* **Executed (og348_oracle.py, unicorn over the original).** Only the five Item.cpp bodies run; every
  callee is a recording endpoint. tests/retail_item_pickup_original.inc holds 3642 rows: isUsable over
  itemType -1..10, both contexts, armor 199 / 200 / negative, getHealth / getMaxHealth pairs and wanted
  levels; add over the cash / armor / health / badge types with wrapping sums and both caps; add of the
  six weapon types; addWeapon over all ten weapons, locked and unlocked first / second weapons, a NULL
  second weapon, three weapon limits and five current-weapon types; addAmmo with wrapping counts; and
  playPickupSound.
* **Read from the disassembly** (`llvm-objdump --mcpu=arm1136jf-s`; the three jump tables decoded).
  * isUsable: 1 is `+0x1fc[+0x1ac] <= 199`; 2 is the virtual Character `getHealth` (vt+0x50) below
    `getMaxHealth` (vt+0x4c), in that call order; 3 is WantedLevelManager +8 != 0; 0 and 4..9 are 1; any
    other value (unsigned compare with 9) is 0.
  * add: amount is the signed halfword +0x68. 0 is `PlayerTest::addCash(amount, 3000)` then
    `recordDroppedCash(amount)`. 1 adds to the context armor word, stores 200 above 200, then
    `recordArmor(Item)` (which reads only `Item::getId` 0x2fc141, +0x6c). 2 adds to the raw +0xe0 health
    word, stores the raw +0xdc maximum above it, then `recordHealthPack(Item)`. 3 stores
    `clamp(+8 - amount, 0, 5)`, runs `_processWantedLevel`, then `recordBadgesEscaped(amount)`. 4..9 are
    `addWeapon(1, 3, 4, 5, 7, 8)` then `addAmmo(0..5, amount)`.
  * addWeapon: a locked weapon is unlocked. Otherwise only weapon 1 (second weapon 2) and 5 (second
    weapon 6) continue, and only with a non-NULL locked second weapon, which is unlocked. Then, when
    `getWeaponLimitedTo(-1)` is -1, the HUD switches (`CHudManager::switchWeapon(int)`) to the unlocked
    weapon's type when the current weapon's type is below the type of the *requested* weapon, or when a
    second `getCurrentWeapon` has type 9.
  * playPickupSound: sounds 147 / 150 / 130 / 156 for 0..3 and 143 for 4..9, each a bracketed
    `playEx(id, NULL, false, 1.0f, 0, true, 1.0f, NULL)` with SoundManager +0x8c set to 1 around it.
* **Native owners** (`RetailWorldKindsHost`, privately a `RetailItemPickupHost`; the method table is the
  world_host_kinds.h header comment). The session's Player (`RetailCharacter::getHealth` /
  `getMaxHealth`, `healthField` / `maxHealthField` / `setHealth`, `RetailPlayerObject::contextArmor`),
  the K30 `addCash`, the session's WantedLevelManager and `_processWantedLevel`, the K13
  `RetailAchievementState`, the session's `RetailWeaponManager` and `RetailWeaponState`, the K11
  `RetailWorldHud::switchWeapon(int)` and K12 `RetailWorldSound::playBracketed`.
  `RetailWorldKindsSession` gained `wantedManager`, `processWantedLevel`, `weaponManager`, `hud` and
  `sound`.
* **Checked native deviations.** A NULL weapon from `getWeaponInList(type)` or `getCurrentWeapon` throws
  (the original dereferences it); a Player context outside 0..1 throws (the original indexes +0x1fc
  unchecked); no WeaponManager (before the session builds it) throws. The double armor / health stores
  (sum, then cap) are one store of the final value: nothing runs between them.
* **Verification.** retail_level_object_kinds_test replays all 3642 rows through the native members
  over a recording `RetailItemPickupHost` with the oracle's model, plus the two NULL-weapon refusals.


## Remaining boundaries

* Derived overrides (Character, NPC, Vehicle and others) of slots 0, 4, 0x20,
  0x24, 0x40, 0x44 and 0x64, and derived destructor order, are *unverified*
  except for the OG-155 kinds above (Transformation, Checkpoint, Shop, Item,
  Path), whose vtables and destructors were executed, and SceneCamera
  (OG-156: vtable dumped, ctor / Load executed; its destructors are not run).
* Derived `delete[] name; name = 0` (Item::Load) uses the new protected
  `releaseName()` (OG-155, the only change to `retail_level_object.*`).
* Not ported: showHighlight(icon >= 0), the nested highlight attach,
  `CColladaDatabase` construction, `PhysicAttributes` construction and
  teardown, and the Lock and Player owners. These remain required host
  implementations. The metatype factory (`createFromMetatype`, WarmUp
  dispatch, the byte-36 overwrite after WarmUp) is now ported in
  `RetailGameObjectManager` (OG-116, `GAME_OBJECT_MANAGER.md`); its derived
  creators remain required factory implementations.
* The producer of bytes 37..39 and 49+ (including byte 50) is unknown.
  `GameObjectBasic+0x10` is unread by base Load.
* No production caller constructs LevelObjects yet. Integration into the world
  loader and spawn system is separate work.
