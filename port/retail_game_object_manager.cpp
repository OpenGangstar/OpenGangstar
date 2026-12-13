#include "retail_game_object_manager.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <utility>

namespace {
// Original `float(stream.ReadInt()) * (1.0f / 65536.0f)` fixed-point words.
float fixed(CityDataStream &stream) { return static_cast<float>(stream.readInt()) * (1.0f / 65536.0f); }

// count followed by count words (Structs::SpawnPoint / Structs::Path). The
// original allocates `new int[count]` unchecked; a negative or oversized count
// is rejected here (checked) before any allocation.
std::vector<std::int32_t> words(CityDataStream &stream) {
    const auto count = stream.readInt();
    if (count < 0 || static_cast<std::size_t>(count) > (stream.size() - stream.tell()) / 4)
        throw std::runtime_error("Invalid record value count in " + stream.name());
    std::vector<std::int32_t> values;
    values.reserve(static_cast<std::size_t>(count));
    for (std::int32_t i = 0; i < count; ++i)
        values.push_back(stream.readInt());
    return values;
}

RetailMarkerRecord readMarker(CityDataStream &stream) { // Structs::Marker::Read0x31541d
    RetailMarkerRecord record;
    record.basic = stream.readGameObjectBasic();
    record.unknown72 = stream.readInt();
    record.unknown76 = stream.readInt();
    return record;
}

RetailCheckpointRecord readCheckpoint(CityDataStream &stream) { // Structs::Checkpoint::Read0x315585
    RetailCheckpointRecord record;
    record.marker = readMarker(stream);
    record.unknown80 = stream.readInt();
    record.unknown84 = stream.readInt();
    record.unknown88 = stream.readInt();
    record.unknown92 = stream.readBoolean();
    return record;
}

// The bytes [begin, end) of the stream image, copied through the stream's own
// big-endian word reads (the final partial word through an overlapping read),
// then the cursor is restored. CityDataStream exposes no raw byte accessor.
std::vector<unsigned char> image(CityDataStream &stream, std::size_t begin, std::size_t end) {
    const auto restore = stream.tell();
    std::vector<unsigned char> out;
    out.reserve(end - begin);
    const auto put = [&](std::int32_t word, unsigned from) {
        const auto bits = static_cast<std::uint32_t>(word);
        for (unsigned k = from; k < 4; ++k)
            out.push_back(static_cast<unsigned char>(bits >> (24 - 8 * k)));
    };
    std::size_t at = begin;
    for (; at + 4 <= end; at += 4) {
        stream.seek(static_cast<std::int64_t>(at));
        put(stream.readInt(), 0);
    }
    if (at != end) { // end - begin >= 4: the tag word was read.
        stream.seek(static_cast<std::int64_t>(end - 4));
        put(stream.readInt(), static_cast<unsigned>(4 - (end - at)));
    }
    stream.seek(static_cast<std::int64_t>(restore));
    return out;
}

RetailVehicleRecord readVehicle(CityDataStream &stream) { // Structs::Vehicle::Read0x315165
    const auto begin = stream.tell();
    RetailVehicleRecord r;
    r.basic = stream.readGameObjectBasic();
    r.unknown72 = stream.readInt();
    r.unknown76 = stream.readInt();
    r.unknown80 = stream.readInt();
    r.unknown84 = stream.readString();
    r.unknown88 = stream.readInt();
    r.unknown92 = stream.readInt();
    r.unknown96 = stream.readInt();
    r.unknown100 = stream.readInt();
    r.unknown104 = stream.readInt();
    r.unknown108 = stream.readString();
    r.unknown112 = fixed(stream);
    r.unknown116 = stream.readString();
    r.unknown120 = fixed(stream);
    r.unknown124 = stream.readInt();
    r.unknown128 = stream.readInt();
    r.unknown132 = stream.readString();
    for (auto &value : r.unknown136)
        value = stream.readInt();
    r.unknown172 = stream.readString();
    r.unknown176 = stream.readInt();
    for (auto &value : r.unknown180)
        value = fixed(stream);
    for (auto &value : r.unknown212)
        value = stream.readInt();
    r.encoded = image(stream, begin, stream.tell());
    return r;
}

RetailWeaponRecord readWeapon(CityDataStream &stream) { // Structs::Weapon::Read0x315485
    RetailWeaponRecord r;
    r.basic = stream.readGameObjectBasic();
    r.ammoType = stream.readInt();
    r.clipSize = stream.readInt();
    r.cone = stream.readInt();
    r.damage = stream.readInt();
    r.dryShootFrequency = stream.readInt();
    r.muzzleName = stream.readString();
    r.doubleWeapon = stream.readBoolean();
    r.twoHanded = stream.readBoolean();
    r.range = stream.readInt();
    r.shootFrequency = stream.readInt();
    r.weaponType = stream.readInt();
    return r;
}

RetailNpcRecord readNpc(CityDataStream &stream) { // Structs::NPC::Read0x3153a5
    RetailNpcRecord r;
    r.basic = stream.readGameObjectBasic();
    for (auto &value : r.unknown72)
        value = stream.readInt();
    return r;
}

RetailSceneCameraRecord readSceneCamera(CityDataStream &stream) { // Structs::SceneCamera::Read0x315501
    RetailSceneCameraRecord r;
    r.basic = stream.readGameObjectBasic();
    r.unknown72 = stream.readBoolean();
    r.unknown76 = fixed(stream);
    r.unknown80 = fixed(stream);
    r.unknown84 = fixed(stream);
    for (auto &value : r.unknown88)
        value = stream.readInt();
    return r;
}

RetailRocketRecord readRocket(CityDataStream &stream) { // Structs::Rocket::Read0x315355
    RetailRocketRecord r;
    r.basic = stream.readGameObjectBasic();
    for (auto &value : r.unknown72)
        value = stream.readInt();
    return r;
}

RetailItemRecord readItem(CityDataStream &stream) { // Structs::Item::Read0x31544d
    RetailItemRecord r;
    r.marker = readMarker(stream);
    r.unknown80 = stream.readInt();
    r.unknown84 = stream.readInt();
    r.unknown88 = stream.readInt();
    return r;
}

RetailPathRecord readPath(CityDataStream &stream) { // Structs::Path::Read0x315629
    RetailPathRecord r;
    r.basic = stream.readGameObjectBasic();
    r.values = words(stream);
    return r;
}

RetailSpawnPointRecord readSpawnPoint(CityDataStream &stream) { // Structs::SpawnPoint::Read0x3155c5
    RetailSpawnPointRecord r;
    r.basic = stream.readGameObjectBasic();
    r.unknown72 = stream.readInt();
    r.values = words(stream);
    r.unknown84 = stream.readInt();
    r.unknown88 = stream.readInt();
    return r;
}
} // namespace

RetailGameObjectManager::RetailGameObjectManager(const RetailGameObjectManagerOwners &value)
    : owners(value),
      levelWorld{owners.tables, owners.metatypes, gom,     owners.pools,
                 owners.graph,  owners.targets,   owners.highlights},
      gom(*this) {}

// OG-243: the linked objects first (the embedded list destruction, order 1, 2, 0), then the objects
// no list holds (natively owned here; the original never deletes them through the manager), one at a
// time while `owned`, the lists and the counts are still alive: an object's D2 may RemoveAndDestroy
// another unlinked object (NPC D2 0x2fdb79's Weapon), which reaches destroy() below. Weapons
// (LevelObject::s_type category 4) go last: an unlinked NPC holding one (a pooled NPC) must run its D2
// RemoveAndDestroy while that Weapon is still alive, never after the map's arbitrary order freed it.
RetailGameObjectManager::~RetailGameObjectManager() {
    constexpr std::int32_t weaponCategory = 4;
    gom.destroyLists();
    while (!owned.empty()) {
        auto found = std::find_if(owned.begin(), owned.end(), [&](const auto &entry) {
            return owners.tables.category[entry.first->cachedMetatype()] != weaponCategory;
        });
        if (found == owned.end())
            found = owned.begin();
        auto last = std::move(found->second);
        owned.erase(found);
        // OG-384: GS3DStuff::tearDown runs SceneNodeManager::tearDown 0x3221ad (0x2df43a) right after Clear, and
        // the pool Nodes' D2 0x3215f1 drop the scenes. Only spawned, listed objects hold a pooled scene or highlight
        // (LevelObject::disable / OnDespawn drop it), so Clear has deleted every holder; a D2 here, after the pools
        // are gone, would reach a freed scene (dropSceneNode's setVisible, a Character's blood puddle).
        if (!owners.pools.poolCount() && (last->highlight || (last->scene && !last->constructed)))
            retailTeardownAbort("GameObjectManager teardown",
                                "an object in no list still holds a pooled scene after SceneNodeManager::tearDown "
                                "0x3221ad freed it (GameObjectManager::Clear 0x314fa0 deletes every holder)");
        if (destroying)
            destroying(*last); // OG-475: before the D2 (a lease-kept object is told too; nothing updates it after this)
        last.reset(); // Genuine D2 when solely owned; a target lease keeps it alive, as before.
    }
}

RetailLevelObject &RetailGameObjectManager::adopt(std::shared_ptr<RetailLevelObject> object) {
    if (!object)
        throw std::runtime_error("A GameObjectManager creator returned no object.");
    if (object.use_count() != 1)
        throw std::runtime_error("A created game object must be solely owned by its manager.");
    if (object->linked())
        throw std::runtime_error("A created game object is already linked to a list.");
    auto *base = object.get();
    if (!owned.emplace(base, std::move(object)).second)
        throw std::logic_error("Game object is already owned by the manager.");
    return *base;
}

RetailLevelObject *RetailGameObjectManager::loadGameObject(CityDataStream &stream) {
    auto &make = owners.creators;
    const auto finish = [this](std::shared_ptr<RetailLevelObject> created) -> RetailLevelObject * {
        auto &object = adopt(std::move(created));
        object.warmUp(); // Virtual WarmUp on the returned LevelObject base.
        return &object;
    };
    switch (stream.peek4()) {
    case 3:
        return finish(make.createVehicle(levelWorld, readVehicle(stream)));
    case 4:
        return finish(make.createWeapon(levelWorld, readWeapon(stream)));
    case 5:
        return finish(make.createNpc(levelWorld, readNpc(stream)));
    case 6:
        return finish(make.createCheckpoint(levelWorld, readCheckpoint(stream)));
    case 13: // Structs::CheckpointShop uses the Checkpoint reader.
        return finish(make.createShop(levelWorld, readCheckpoint(stream)));
    case 7:
        return finish(make.createSceneCamera(levelWorld, readSceneCamera(stream)));
    case 10: // Structs::Marker.
        return finish(make.createTransformation(levelWorld, readMarker(stream)));
    case 12:
        return finish(make.createRocket(levelWorld, readRocket(stream)));
    case 14:
        return finish(make.createPath(levelWorld, readPath(stream)));
    case 15:
        return finish(make.createItem(levelWorld, readItem(stream)));
    case 9:
        // Constructed and loaded, then NULL is returned without WarmUp.
        make.createSpawnPoint(levelWorld, readSpawnPoint(stream));
        return nullptr;
    default: {
        // Tag 0 and every other signed tag: new LevelObject(tag) 0x3167a5 (the
        // int is ignored) and LevelObject::Load 0x316fed with CGameFactory.
        auto data = stream.readGameObjectBasic();
        auto object = std::make_shared<RetailLevelObject>(levelWorld);
        object->load(std::move(data), owners.gameFactory);
        return finish(std::move(object));
    }
    }
}

RetailLevelObject &RetailGameObjectManager::createGameObjectFromMetatype(std::int32_t index) {
    const auto &records = owners.metatypes.records;
    // Checked domain: the original indexes metatypeData/metatypeSizes unchecked.
    if (index < 0 || static_cast<std::size_t>(index) >= records.size())
        throw std::out_of_range("Metatype index outside the catalogue.");
    CityDataStream stream("metatypes.gmap", records[static_cast<std::size_t>(index)].encoded);
    auto *object = loadGameObject(stream);
    // Checked domain: a SpawnPoint payload returns NULL after its side effect
    // and the original then stores the index through NULL+36.
    if (!object)
        throw std::runtime_error("Metatype payload created a SpawnPoint (original NULL+36 store).");
    object->overwriteMetatype(static_cast<std::uint8_t>(index)); // strb after WarmUp.
    return *object;
}

RetailLevelObject &RetailGameObjectManager::spawnGameObject(std::int32_t index) {
    auto &object = createGameObjectFromMetatype(index);
    gom.add(object, object.listSelector()); // Add(object, object->unknown40)
    object.ownedName.reset();               // delete[] object->unknown28; = 0
    return object;
}

void RetailGameObjectManager::frames(CityDataStream &stream, bool spawnPoints) {
    const auto count = stream.readInt();
    for (std::int32_t i = 0; i < count; ++i) {
        const auto size = stream.readInt();
        const auto end = static_cast<std::int64_t>(stream.tell()) + size;
        const bool spawn = stream.peek4() == 9;
        RetailLevelObject *object = nullptr;
        if (spawn == spawnPoints)
            object = loadGameObject(stream);
        if (static_cast<std::int64_t>(stream.tell()) != end)
            stream.seek(end);
        if (object) { // Only Load reaches here (SpawnPoint returns NULL).
            const auto flags = object->flags();
            gom.add(*object, (flags & 1) || (flags & 2) ? object->listSelector() : 2);
        }
    }
}

void RetailGameObjectManager::load(const std::string &path, std::vector<unsigned char> bytes) {
    CityDataStream stream(path, std::move(bytes)); // ResStream(path, 1)
    frames(stream, false);
}

void RetailGameObjectManager::loadSpawnPoints(const std::string &path, std::vector<unsigned char> bytes) {
    CityDataStream stream(path, std::move(bytes));
    frames(stream, true);
}

void RetailGameObjectManager::preflightDestroy(RetailGameObjectListEntity &entity) {
    auto *object = dynamic_cast<RetailLevelObject *>(&entity);
    if (!object || !owned.count(object))
        throw std::runtime_error("GameObjectManager does not own this entity.");
    object->preflightDestroy();
    if (destroyGuard)
        destroyGuard(*object); // OG-486: setDestroyGuard, before any unlink or destruction
}

void RetailGameObjectManager::destroy(RetailGameObjectListEntity &entity) noexcept {
    auto *object = dynamic_cast<RetailLevelObject *>(&entity);
    const auto found = object ? owned.find(object) : owned.end();
    // Every destroy path preflights first; reaching here otherwise is a broken
    // precondition, never a deferred or silent teardown.
    if (found == owned.end() || found->second.use_count() != 1)
        std::terminate();
    auto last = std::move(found->second);
    owned.erase(found);
    if (destroying)
        destroying(*last); // OG-475: setDestroying, while the object is whole
    last.reset(); // Genuine D2 (derived first) runs here, synchronously.
}
