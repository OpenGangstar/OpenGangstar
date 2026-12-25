#pragma once

// Original GameObjectManager loading (OG-116): LoadGameObject0x315675,
// CreateGameObjectFromMetatype0x315969, LoadSpawnPoints0x315c61 and
// Load0x315d41, composed with the canonical RetailLevelObject, the intrusive
// RetailGameObjectManagerLists, the metatype catalogue and RetailScenePoolManager.
// See GAME_OBJECT_MANAGER.md.

#include "metatype_loader.h"
#include "retail_game_object_list.h"
#include "retail_level_object.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// Serialized records exactly as the original typed readers produce them
// (Structs::*::Read 0x3150b1..0x315674). Fields keep the recovered offset
// names of the original structs; no gameplay meaning is inferred. Fixed-point
// words are already `float(int) * (1.0f / 65536.0f)` as the reader computes.
struct RetailVehicleRecord { // Structs::Car (= Structs::Vehicle::Read0x315165)
    CityGameObjectBasic basic;
    std::int32_t unknown72 = 0, unknown76 = 0, unknown80 = 0;
    std::string unknown84;
    std::int32_t unknown88 = 0, unknown92 = 0, unknown96 = 0, unknown100 = 0, unknown104 = 0;
    std::string unknown108;
    float unknown112 = 0;
    std::string unknown116;
    float unknown120 = 0;
    std::int32_t unknown124 = 0, unknown128 = 0;
    std::string unknown132;
    std::array<std::int32_t, 9> unknown136{}; // 136..168
    std::string unknown172;
    std::int32_t unknown176 = 0;
    std::array<float, 8> unknown180{};        // 180..208
    std::array<std::int32_t, 4> unknown212{}; // 212..224
    // The record's own bytes (tag through offset 224) as the DataStream read
    // them, for the existing Structs::Car decoder readCityVehicleDefinition
    // that Vehicle::Load (RetailVehicle::load) consumes. Not a second parser:
    // the fields above and this image come from the same reads (OG-136).
    std::vector<unsigned char> encoded;
};
struct RetailWeaponRecord { // Structs::Weapon::Read0x315485
    CityGameObjectBasic basic;
    std::int32_t ammoType = 0, clipSize = 0, cone = 0, damage = 0, dryShootFrequency = 0;
    std::string muzzleName;
    bool doubleWeapon = false, twoHanded = false;
    std::int32_t range = 0, shootFrequency = 0, weaponType = 0;
};
struct RetailNpcRecord { // Structs::NPC::Read0x3153a5
    CityGameObjectBasic basic;
    std::array<std::int32_t, 11> unknown72{}; // 72..112
};
struct RetailMarkerRecord { // Structs::Marker::Read0x31541d
    CityGameObjectBasic basic;
    std::int32_t unknown72 = 0, unknown76 = 0;
};
struct RetailItemRecord { // Structs::Item::Read0x31544d (Marker + 3 words)
    RetailMarkerRecord marker;
    std::int32_t unknown80 = 0, unknown84 = 0, unknown88 = 0;
};
struct RetailCheckpointRecord { // Structs::Checkpoint::Read0x315585 (also CheckpointShop)
    RetailMarkerRecord marker;
    std::int32_t unknown80 = 0, unknown84 = 0, unknown88 = 0;
    bool unknown92 = false;
};
struct RetailSceneCameraRecord { // Structs::SceneCamera::Read0x315501
    CityGameObjectBasic basic;
    bool unknown72 = false;
    float unknown76 = 0, unknown80 = 0, unknown84 = 0;
    std::array<std::int32_t, 3> unknown88{}; // SVector3::Read0x3150b1
};
struct RetailRocketRecord { // Structs::Rocket::Read0x315355
    CityGameObjectBasic basic;
    std::array<std::int32_t, 6> unknown72{}; // 72..92
};
struct RetailPathRecord { // Structs::Path::Read0x315629
    CityGameObjectBasic basic;
    std::vector<std::int32_t> values; // count, then count words
};
struct RetailSpawnPointRecord { // Structs::SpawnPoint::Read0x3155c5
    CityGameObjectBasic basic;
    std::int32_t unknown72 = 0;
    std::vector<std::int32_t> values; // count, then count words
    std::int32_t unknown84 = 0, unknown88 = 0;
};

// The not-yet-ported derived creators that LoadGameObject dispatches to. ONE
// method per original creator: each constructs its genuine object (the cited
// constructor) and runs its genuine Load with the decoded record, and returns
// the object's LevelObject base. There is no default and no fallback: an
// unimplemented kind must throw. The manager calls WarmUp itself afterwards.
// Contract: return a freshly created object that no other strong owner holds
// (the manager takes the sole ownership) and that is not linked to a list.
// The world is the manager's; base LevelObject::Load must use it.
class RetailGameObjectFactory {
  public:
    virtual ~RetailGameObjectFactory() = default;
    // new Vehicle(3) 0x30a955; Vehicle::Load(const Structs::Car&) 0x30ff41.
    virtual std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld &, RetailVehicleRecord) = 0;
    // new Weapon(4) 0x330549; Weapon::Load 0x330665.
    virtual std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld &, RetailWeaponRecord) = 0;
    // new NPC(5) 0x2fe3c9; NPC::Load 0x2fdcfd.
    virtual std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld &, RetailNpcRecord) = 0;
    // new Checkpoint(6) 0x2f76bd; Checkpoint::Load 0x2f7601.
    virtual std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld &, RetailCheckpointRecord) = 0;
    // new Shop(13) 0x305d55; Shop::Load(const Structs::CheckpointShop&) 0x305d81.
    virtual std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld &, RetailCheckpointRecord) = 0;
    // new SceneCamera(7) 0x334fa1; SceneCamera::Load 0x334fe9. SceneCamera has
    // multiple inheritance (Camera first): the implementation returns the
    // upcast LevelObject base of its complete object, which is the base that
    // the original returns (complete+28) and on which WarmUp runs.
    virtual std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld &, RetailSceneCameraRecord) = 0;
    // new Transformation(10) 0x3079ed; Transformation::Load(const Structs::Marker&) 0x30785d.
    virtual std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld &, RetailMarkerRecord) = 0;
    // new Rocket(12) 0x32fd91; Rocket::Load 0x32fb19.
    virtual std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld &, RetailRocketRecord) = 0;
    // new Path(14) 0x300c8d; Path::Load 0x300bc5.
    virtual std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld &, RetailPathRecord) = 0;
    // new Item(15) 0x2fc3e5; Item::Load 0x2fc6bd.
    virtual std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld &, RetailItemRecord) = 0;
    // new SpawnPoint(9) 0x306df1; SpawnPoint::Load 0x306b11. The original keeps
    // the object only through SpawnPoint's own registry (Load ends in add(this))
    // and LoadGameObject returns NULL without WarmUp, so nothing is returned
    // and the manager never owns it.
    virtual void createSpawnPoint(RetailLevelObjectWorld &, RetailSpawnPointRecord) = 0;
};

// Genuine owners borrowed by the manager; all required, all outlive it.
struct RetailGameObjectManagerOwners {
    RetailLevelObjectTables &tables;
    const CityMetatypeCatalog &metatypes;
    RetailScenePoolManager &pools;
    RetailActorGraph &graph;
    RetailLevelObjectTargetHost &targets;
    RetailLevelObjectHighlightHost &highlights;
    RetailLevelObjectFactory &gameFactory; // CGameFactory::getInstance, basic LevelObject Load.
    RetailGameObjectFactory &creators;     // Derived creators (not yet ported).
};

// The canonical game-object owner: the manager's three intrusive lists, the
// one RetailLevelObjectWorld every object borrows, and the sole strong owner of
// every created object (the original raw `new`). It is the lists' required
// RetailGameObjectLifetime. Ownership storage is not an order, name or type
// registry: list order, names and categories live only in the objects/lists.
class RetailGameObjectManager final : public RetailGameObjectLifetime {
  public:
    explicit RetailGameObjectManager(const RetailGameObjectManagerOwners &);
    ~RetailGameObjectManager() override;
    RetailGameObjectManager(const RetailGameObjectManager &) = delete;
    RetailGameObjectManager &operator=(const RetailGameObjectManager &) = delete;

    RetailGameObjectManagerLists &lists() { return gom; }
    RetailLevelObjectWorld &world() { return levelWorld; }

    // LoadGameObject0x315675: peek the tag, run its typed read, construct and
    // Load the selected kind, WarmUp, return its LevelObject base. SpawnPoint
    // (tag9) returns nullptr without WarmUp. The stream cursor is left where
    // the typed read stopped (callers frame it).
    RetailLevelObject *loadGameObject(CityDataStream &);
    // CreateGameObjectFromMetatype0x315969: LoadGameObject over the indexed
    // catalogue payload, then byte36 = index. Checked domains: an index outside
    // the catalogue, and a SpawnPoint payload (the original stores through
    // NULL+36 after the SpawnPoint side effect) throw.
    RetailLevelObject &createGameObjectFromMetatype(std::int32_t index);
    // Load0x315d41 over one level object file image (ResStream's bytes):
    // framed records; SpawnPoint records are skipped; every returned object is
    // added to its own selector when flags bit0 or bit1 is set, else list2.
    void load(const std::string &path, std::vector<unsigned char> bytes);
    // LoadSpawnPoints0x315c61: only SpawnPoint records go through LoadGameObject.
    void loadSpawnPoints(const std::string &path, std::vector<unsigned char> bytes);
    // SpawnGameObject0x315a15 (OG-136): CreateGameObjectFromMetatype(index),
    // Add(object, object->selector), then `delete[] name; name = 0`. The
    // wrapper's checked domains apply (a SpawnPoint payload throws before Add).
    RetailLevelObject &spawnGameObject(std::int32_t index);

    // RetailGameObjectLifetime.
    void preflightDestroy(RetailGameObjectListEntity &) override;
    void destroy(RetailGameObjectListEntity &) noexcept override;
    RetailGameObjectListEntity *createFromMetatype(std::int32_t index) override {
        return &createGameObjectFromMetatype(index);
    }

    std::size_t ownedCount() const { return owned.size(); }
    bool owns(const RetailLevelObject &object) const { return owned.count(&object) != 0; }

    // OG-475: told about each object right before this manager runs its D2 (destroy(), and the teardown of the lists
    // and of the objects in no list), while the object is still whole. The original frees a Vehicle only there
    // (GameObjectList::Clear 0x314bb8 of GameObjectManager::Clear 0x314fa0, and a pooled one in
    // SpawnPoint::ClearAllSpawnInstances 0x307029, which reaches destroy(); RemoveAndDestroy 0x315f05 is never
    // reached for a Vehicle, OG-472 review), so a port owner holding a raw reference (a DriveWell adapter) can keep
    // the object's last state instead of a dangling pointer. It must not throw. Empty: nobody is told. OG-486: the world
    // session no longer releases there; it checks the objects no preflight reaches (setDestroyGuard below).
    using Destroying = std::function<void(RetailLevelObject &)>;
    void setDestroying(Destroying value) { destroying = std::move(value); }
    const Destroying &destroyingObserver() const { return destroying; }
    // OG-486: asked about each object by preflightDestroy (RemoveAndDestroy, each list's Clear preflight, the
    // spawn-pool and Weapon destroys), before anything is unlinked or destroyed. It may throw: the throw leaves the
    // object, its list and its category count untouched. The world session refuses there, outside the
    // GS3DStuff::tearDown Clear, a Vehicle a live MissionConditionDriveWell still holds (the original never frees
    // one: ScriptManager::unload 0x33fcb0 deletes the Mission first). The objects in no list (the destructor) are not
    // preflighted; setDestroying hears them. Empty: nothing is asked.
    using DestroyGuard = std::function<void(RetailLevelObject &)>;
    void setDestroyGuard(DestroyGuard value) { destroyGuard = std::move(value); }

  private:
    RetailLevelObject &adopt(std::shared_ptr<RetailLevelObject>);
    void frames(CityDataStream &, bool spawnPoints);

    RetailGameObjectManagerOwners owners;
    Destroying destroying; // OG-475: setDestroying (declared before the lists, so it outlives their teardown)
    DestroyGuard destroyGuard; // OG-486: setDestroyGuard
    // Declared first so it outlives every object (their D2 uses it); it binds
    // the not-yet-constructed `gom` member by reference only.
    RetailLevelObjectWorld levelWorld;
    // Sole strong owner of each created object (keyed by its LevelObject base).
    std::unordered_map<const RetailLevelObject *, std::shared_ptr<RetailLevelObject>> owned;
    // Destroyed first: its embedded-list destruction tears linked objects down
    // through destroy() while `owned` and `levelWorld` are still alive.
    RetailGameObjectManagerLists gom;
};
