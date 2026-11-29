# Canonical LevelObject lifecycle (OG-099 research and API proposal)

Status: research plus proposed API only. **No product code exists for this
proposal and no implementation scope has been approved.** Every behavior below
marked *executed* was observed by running the original retail ARM functions
under the reference-only unicorn harness. Behavior marked *unverified* was not
executed and must not be implemented from this document alone.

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
prior scene overwrites the scene pointer without releasing it. That comes from
the disassembly (`0x31721a`/`0x317224`) and is *not executed*.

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

## Proposed native API (no product code yet)

One physical object. `RetailLevelObject` is the canonical base of every game
entity. It implements **both** existing interfaces on the same object:
`RetailTargetEntity` (`retail_character_target.h`) and
`RetailGameObjectListEntity` (`retail_game_object_list.h`). It owns the list
hook, flags4, scene/highlight/physics ownership and name. A canonical Character
derives from it and owns its single `RetailCharacterTarget` bound to `*this`.
The original Character's LevelObject base begins at offset 0 of Character, and
Player places Character at wrapper+4. There is no proxy, snapshot, registry or
second alive flag.

```cpp
// Sketch only. Names are proposals.
struct RetailLevelObjectTables {            // ONE world-owned instance, borrowed
  std::array<std::int32_t, 256> category;   // s_type, -1 = unset
  std::array<std::uint8_t, 256> poolId;     // s_nodePoolID, 255 = none
  std::array<std::uint8_t, 256> minimum;    // s_nodePoolMinimumSize
  void setup();                             // exact original reset
};
class RetailLevelObject : public RetailTargetEntity, public RetailGameObjectListEntity {
public:
  explicit RetailLevelObject(RetailLevelObjectWorld&); // ctor values above only
  virtual RetailSceneNode* grabSceneNode(std::int32_t id, void*** params); // slot 0
  virtual void dropSceneNode();                                            // slot 4
  virtual void setupSceneNode(std::int32_t, RetailSceneNode&, std::int32_t, void**); // slot 8, pool callback
  virtual void warmUp(); virtual void onSpawn(); virtual void onDespawn();
  virtual void setSpawnType(std::int32_t); virtual std::int32_t getSpawnType();
  virtual void setPosition(const Vec3&); virtual void setRotationEuler(const Vec3&);
  virtual void clearPhotographed();
  void update(std::int32_t) override;       // slot 0x6c leaf only
  virtual void enable(); virtual void disable();
  void load(RetailGameObjectBasic&&, RetailColladaFactory&); // takes owned strings
  std::int32_t metatype() override;         // GetMetatype cache rule
  void setName(std::string_view) override;  // no cache invalidation
  const char* name() const override;        // NULL allowed
  std::int32_t levelCategory() override { return getSpawnType(); }
  bool enabled() const { return flags4 & 1; }
protected:
  // Exact base destructor effects, invoked synchronously by destroy (below).
  void releaseBaseResources() noexcept;
private:
  RetailLevelObjectWorld& world;  // tables, catalogue, pools, GOM lists, Player/Lock hosts
  std::uint32_t flags4 = 0; std::optional<std::uint8_t> metatypeCache; // 255 == nullopt
  std::int32_t listSelector = -1, highlightIcon = -1; std::optional<std::uint8_t> highlightPool;
  RetailSceneNodeRef scene, highlight; std::unique_ptr<RetailPhysicAttributes> physics;
  std::optional<std::string> ownedName;
};
```

* Metatype resolution must call the existing `CityMetatypeCatalog::find`
  (`METATYPES.md`), with no second table. `GameObjectBasic` comes from the
  existing bounded decoder over catalogue payloads (`OBJECT_FACTORY_COVERAGE.md`),
  with no second raw parser. The factory wrapper overwrites the metatype cache
  only after Load and WarmUp return, as already recorded.
* `levelCategory()` is the live loaded category (base `s_type[metatype]`,
  overridable through getSpawnType). It is never the raw factory tag.
* `RetailLevelObjectWorld` borrows the genuine owners:
  `RetailGameObjectManagerLists` (add/remove/getObjectList/type counts, already
  ported), the OG-100 scene pool (`retail_scene_pool.*`, in progress), the
  collada scene construction/root graph, and the Player/Lock target hosts. All
  are required and have no defaults.

Lifecycle mapping:

| Original | Native |
| --- | --- |
| ctor `0x3167a5` | `RetailLevelObject(world)`; leave unwritten bytes unmodelled |
| setup `0x3167e1` | `RetailLevelObjectTables::setup()`, once per world, before any Load |
| SetName / GetMetatype | `setName` / `metatype()` |
| Load `0x316fed` | `load` (steps 1..6 above, same virtual call order) then factory WarmUp |
| Update / grab / drop | `update` / `grabSceneNode` / `dropSceneNode` |
| enable / disable | same names, with the exact orders above |
| OnSpawn / OnDespawn | same names |
| D2 / D0 | the teardown steps run by `RetailGameObjectLifetime::destroy` |

Disable's Player clearing calls `RetailCharacterTarget::setRaw(nullptr)` on the
Player's common target. It is not `setRetailPlayerTarget`. It then performs the
fresh Lock read/clear through `RetailPlayerTargetLock`.

## Destruction ownership policy

1. **Preflight before list mutation.** The manager's destroy paths
   (`removeAndDestroy`, respawn, `clearLists`) must reject an entity with an
   active serial target lease or any strong owner other than the manager. They
   check this *before* the category decrement, the list unlink or the clear pass
   starts, and `clear` must preflight every entity first. A rejection throws a
   checked error. Teardown is never deferred.
2. **Synchronous teardown at `destroy(entity) noexcept`.** Derived teardown runs
   first, then the base effects in the exact D2 order: scene-manager lookup,
   highlight return, pooled `dropSceneNode` (including the original repeated
   highlight return) or non-pooled remove+drop, name release, physics
   destruction. Then the manager's unique ownership is released, so physical
   reclamation happens at that call. Destroy never unlinks: the lists already
   unlink in removeAndDestroy, and `clear` keeps the entity linked, as the
   original does.
3. **No automatic target clearing.** The original destructor clears no Player
   or Lock target, so native destroy must not either. Clearing happens only at
   real producer points such as disable. A weak target that outlives its entity
   becomes expired-nonnull and throws on resolution (`CHARACTER_TARGET.md`),
   exposing a missing original lifecycle transition.
4. **Checked adaptations, not silent repairs:** a NULL pool grab becomes a
   checked error (the original faults). A double return to the pool must be a
   defined `false` from the OG-100 pool, which matches the modeled original
   result. Load's leaked previous name/scene should be released natively
   (memory only) and documented as an adaptation. That needs approval.

## Scene-pool integration (caller order only)

* Load(flag 0x200, nonempty scene, empty node) calls
  `findOrCreatePool(sceneName, tables.minimum[type], factory)` on every such
  Load and writes `poolId[type]`. The minimum comes from the first Load of that
  type only.
* `grab(pool, owner=this, id, params)` comes from enable (no scene), Update
  (bit1 set, no scene) or direct grabSceneNode calls. The pool calls
  `owner.setupSceneNode` only for newly constructed scenes (OG-100).
* `drop` comes from dropSceneNode: from Update (bit1 clear), disable (after
  hiding), the destructor, and highlight returns. The scene field is cleared
  only on a true result. The caller hides the node first; the pool's drop does
  not hide or detach.

## Open questions and blockers

* Derived overrides (Character/NPC/Vehicle and others) of slots 0, 4, 0x20,
  0x24, 0x40, 0x44 and 0x64, and derived destructor order, are *unverified*.
  Only the base LevelObject vtable was executed.
* `GameObjectManager::Remove` (GOM slot 8) on an object that is only
  preselected and not linked is *unverified*. The native manager and list
  `remove` throw on an unlinked or listless entity. Whether original enable or
  disable can run before insertion must be settled before integration.
* Real `SNM` grab/drop/findOrCreatePool, `Lock::setTarget`,
  `IReferenceCounted::drop`, collada construction, GS3DStuff and
  `PhysicAttributes` teardown were captured endpoints, not executed. The
  highlight double-return outcome uses a *modeled* drop.
* The producer of bytes 37..39 and 49+ (including byte 50) is unknown.
  `GameObjectBasic+0x10` is unread by base Load.
* The original leaks on re-Load (name always; scene when sceneName is
  nonempty, from disassembly only). The native adaptation needs approval.
