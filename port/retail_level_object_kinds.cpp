#include "retail_level_object_kinds.h"

#include "retail_actor_scene.h"
#include "retail_minimap.h"
#include "retail_vehicle.h" // retailVehicleRotate: quaternion::operator*(vector3d)0x251d99

#include <cstdint>
#include <functional>
#include <stdexcept>
#include <utility>

std::uint64_t retailMinimapObjectId(const RetailLevelObject &object) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&object));
}

// ScriptManager::displayOnMinimap 0x33e975 (OG-192). The MiniMap call reads the object's icon word.
void retailScriptManagerDisplayOnMinimap(RetailMiniMap *minimap, RetailLevelObject &object, bool visible,
                                         bool animate) {
    auto value = object.flags();
    retailDisplayOnMinimap(minimap, value, retailMinimapObjectId(object), object.highlightIcon(), visible, animate);
    object.setFlags(value);
}

// ================================================================ Transformation
RetailTransformation::RetailTransformation(RetailLevelObjectKindsWorld &world)
    : RetailLevelObject(world.level), kindOwners(world) {}

void RetailTransformation::loadLevelObject(CityGameObjectBasic basic) {
    // CGameFactory::getInstance0x2db9a9, whatever factory the caller passed.
    RetailLevelObject::load(std::move(basic), kindOwners.gameFactory);
}

void RetailTransformation::load(RetailMarkerRecord record) {
    loadLevelObject(std::move(record.basic));
    // The u16 stores and the > 59999 clear (unsigned halfword compare with 0xea5f).
    const auto ids = cityTransformationTriangle(record.unknown72, record.unknown76);
    matID = ids[0];
    triID = ids[1];
}

RetailActorScene *RetailTransformation::grabSceneNode(std::int32_t id, void ***params) {
    RetailLevelObject::grabSceneNode(id, params);
    auto *node = sceneNode();
    // Checked: the original dereferences the scene field without a NULL check (no pool, no scene).
    if (!node)
        throw std::runtime_error("Transformation::grabSceneNode without a scene (original NULL dereference).");
    auto &root = node->root();
    root.setPosition(getPosition()); // vt+0x30 GetPosition, then node vt+0xb4 setPosition.
    root.setRotation(getRotation()); // vt+0x34 GetRotation, then node vt+0xac setRotation.
    root.updateAbsolutePosition(false);
    return node;
}

void RetailTransformation::dropSceneNode() { RetailLevelObject::dropSceneNode(); }

RetailActorHeadingPoint RetailTransformation::getPosition() { return position; }

// The literal vector words GetRight / GetFront store on the stack: -1.0f (0xbf800000) and +0.0f.
RetailActorHeadingPoint RetailTransformation::getRight() { return retailVehicleRotate(rotation, {-1.f, 0.f, 0.f}); }

RetailActorHeadingPoint RetailTransformation::getFront() { return retailVehicleRotate(rotation, {0.f, -1.f, 0.f}); }

void RetailTransformation::setPosition(const std::array<float, 3> &value) { position = value; }

void RetailTransformation::setRotationEuler(const std::array<float, 3> &degrees) {
    constexpr float radians = 0.017453292f; // 0x3c8efa35, one float multiply per axis.
    rotation = retailSceneEulerQuaternion(degrees[0] * radians, degrees[1] * radians, degrees[2] * radians);
}

void RetailTransformation::setRotation(const RetailSceneQuaternion &value) { rotation = value; }

// ================================================================ SceneCamera
RetailSceneCameraObject::RetailSceneCameraObject(RetailLevelObjectKindsWorld &world) : RetailTransformation(world) {}

void RetailSceneCameraObject::load(RetailSceneCameraRecord record) {
    loadLevelObject(std::move(record.basic)); // LevelObject::Load(+28, CGameFactory::getInstance)
    // OG-126 SceneCamera::Load: position = vt+0x30 GetPosition, lookAt = i2f of the three words.
    camera = RetailSceneCamera::load(getPosition(), record.unknown88);
}

// ================================================================ Checkpoint
// RetailCheckpointHost over one Checkpoint. RetailCheckpoint keeps its own copy of
// LevelObject +4; every callee that reads or writes the object's flags runs with the
// copy written back first and re-read afterwards, so one word is observed.
class RetailCheckpointBridge final : public RetailCheckpointHost {
  public:
    explicit RetailCheckpointBridge(RetailCheckpointObject &o) : object(o) { state.flags = o.flags(); }
    RetailCheckpoint state;

    template <class F> void synced(F &&f) {
        object.setFlags(state.flags);
        f();
        state.flags = object.flags();
    }
    void finish() { object.setFlags(state.flags); }

    std::array<float, 3> position() override { return object.getPosition(); }
    std::array<float, 3> cameraPosition() override { return object.kinds().host.cameraPosition(); }
    void show() override { synced([&] { object.show(); }); }
    void hide() override { synced([&] { object.hide(); }); }
    void levelObjectUpdate(int32_t elapsed) override {
        synced([&] { object.RetailLevelObject::update(elapsed); });
    }
    bool hasSceneNodePool() override {
        return object.world().tables.poolId[object.cachedMetatype()] != RetailLevelObjectTables::noPool;
    }
    void grabSceneNode() override { synced([&] { object.grabSceneNode(0, nullptr); }); }
    void dropSceneNode() override { synced([&] { object.dropSceneNode(); }); }
    void removeFromObjectList() override {
        synced([&] { object.world().gom.remove(object); }); // objectList->Remove(this) vt+0xc
    }
    void addToGameObjects(int32_t list) override { synced([&] { object.world().gom.add(object, list); }); }
    void levelObjectEnable() override { synced([&] { object.RetailLevelObject::enable(); }); }
    bool tutorialsEnabled() override { return object.kinds().host.tutorialsEnabled(); }
    int32_t metatype() override { return object.metatype(); }
    int32_t missionFailureCount() override { return object.kinds().host.missionFailureCount(); }
    bool inCinematic() override { return object.kinds().host.inCinematic(); }
    void setTutorialIds(int32_t title, int32_t text) override { object.kinds().host.setTutorialIds(title, text); }
    int32_t menuDepth() override { return object.kinds().host.menuDepth(); }
    void menuPopAll() override { object.kinds().host.menuPopAll(); }
    void menuPushTutorial() override { object.kinds().host.menuPushTutorial(); }

  private:
    RetailCheckpointObject &object;
};

RetailCheckpointObject::RetailCheckpointObject(RetailLevelObjectKindsWorld &world) : RetailTransformation(world) {}

void RetailCheckpointObject::load(RetailCheckpointRecord record) {
    // Transformation::Load with CGameFactory::getInstance, then the four stores.
    RetailMarkerRecord marker = std::move(record.marker);
    RetailTransformation::load(std::move(marker));
    fields = retailCheckpointLoad(record);
}

RetailActorScene *RetailCheckpointObject::grabSceneNode(std::int32_t id, void ***params) {
    auto *node = RetailTransformation::grabSceneNode(id, params);
    kinds().host.loopCheckpointAnimation(*node);
    return node;
}

void RetailCheckpointObject::setPosition(const std::array<float, 3> &value) {
    RetailTransformation::setPosition(value);
    // Then, with a scene: node setPosition(value) and updateAbsolutePosition(false), which is
    // the LevelObject::SetPosition body.
    RetailLevelObject::setPosition(value);
}

void RetailCheckpointObject::update(std::int32_t elapsed) {
    RetailCheckpointBridge bridge(*this);
    bridge.state.update(bridge, elapsed);
    bridge.finish();
}

void RetailCheckpointObject::enable() {
    RetailCheckpointBridge bridge(*this);
    RetailCheckpoint::enable(bridge, kinds().globals.tutoCallContact);
    bridge.finish();
}

void RetailCheckpointObject::show() {
    RetailCheckpointBridge bridge(*this);
    bridge.state.show(bridge);
    bridge.finish();
}

void RetailCheckpointObject::hide() {
    RetailCheckpointBridge bridge(*this);
    bridge.state.hide(bridge);
    bridge.finish();
}

// ================================================================ Shop
RetailShopObject::RetailShopObject(RetailLevelObjectKindsWorld &world) : RetailCheckpointObject(world) {}

RetailShopObject::~RetailShopObject() {
    if (auto *map = kinds().host.minimap())
        map->deregisterForMapTracking(retailMinimapObjectId(*this), highlightIcon());
}

void RetailShopObject::lock() {
    if (auto *map = kinds().host.minimap())
        map->deregisterForMapTracking(retailMinimapObjectId(*this), highlightIcon());
    disable();
}

void RetailShopObject::load(RetailCheckpointRecord record) {
    const auto radius = record.unknown88;
    RetailCheckpointObject::load(std::move(record));
    setRadius(radius); // Shop's own store of CheckpointShop +0x58.
    // vt+0x90 setAnimation(0, 1, true, false, false) resolves to LevelObject::setAnimation
    // 0x2f1445, whose body is `bx lr`: nothing to do.
    if (auto *map = kinds().host.minimap())
        map->registerForMapTracking(retailMinimapObjectId(*this), highlightIcon(), false);
    switch (metatype()) {
    case 31: // retailShopCarRentalMetatype (retail_menu.h)
        shopId = kinds().globals.numShopRental++;
        break;
    case 33: // retailShopWeaponMetatype
        shopId = kinds().globals.numShopWeapon++;
        break;
    default:
        break;
    }
}

// ================================================================ Item::s_placedItems
void RetailPlacedItems::pushBack(RetailItem &item) {
    std::weak_ptr<const RetailLevelObject> alive = item.weak_from_this();
    if (alive.expired())
        throw std::logic_error("Item::s_placedItems push_back (Item::place 0x2fc638): the Item has no manager owner.");
    entries.push_back({&item, std::move(alive)}); // irr::core::array<Item*>::push_back 0x2fc1e1 (data[used++])
}

RetailItem *RetailPlacedItems::at(std::size_t index) const {
    if (index >= entries.size())
        throw std::out_of_range("Item::s_placedItems index out of range.");
    return entries[index].alive.expired() ? nullptr : entries[index].item;
}

bool RetailPlacedItems::destroyed(std::size_t index) const { return at(index) == nullptr; }

void RetailPlacedItems::reset() {
    entries.clear();
    entries.shrink_to_fit();
}

// ================================================================ Item
RetailItem::RetailItem(RetailLevelObjectKindsWorld &world) : RetailTransformation(world) {}

void RetailItem::unlock() { unknown96 = unknown92; }
bool RetailItem::unlocked() const { return unknown96 >= unknown92; }

void RetailItem::load(RetailItemRecord record) {
    RetailTransformation::load(std::move(record.marker));
    type = record.unknown80;
    unknown92 = static_cast<std::uint32_t>(record.unknown88);
    unknown104 = static_cast<std::int16_t>(record.unknown84);
    if (type == 3 && kinds().host.wantedLevel() == 0) {
        lockThenRearm();
    } else {
        unlock();
    }
    releaseName(); // delete[] unknown28; unknown28 = 0.
    switch (type) {
    case 1:
        itemId = kinds().globals.numArmorVest++;
        break;
    case 2:
        itemId = kinds().globals.numHealthCrate++;
        break;
    default:
        break;
    }
}

void RetailItem::lock() {
    if (flags() & 0x100) {
        dropSceneNode();
        // s_gom vt+0xc RemoveAndDestroy0x315f05: this object is destroyed; nothing after it.
        // Item::s_placedItems is not touched (the original entry dangles; RetailPlacedItems
        // sees it as destroyed through the expired weak_from_this, OG-258).
        world().gom.removeAndDestroy(this);
        return;
    }
    if (flags() & 2)
        hide();
    unknown96 = 0;
}

void RetailItem::lockThenRearm() {
    // lock(); +96 = +92 - 1. A flags 0x100 object is destroyed by lock(); the original
    // then still stores +96 into the freed object, which is not reproduced.
    const bool destroyed = flags() & 0x100;
    lock();
    if (!destroyed)
        unknown96 = unknown92 - 1;
}

void RetailItem::hide() {
    dropSceneNode();
    setFlags(flags() & ~std::uint32_t(2));
    if (highlightIcon() != -1 && type != 3) {
        auto value = flags(); // ScriptManager::displayOnMinimap(this, false, true)0x33e975
        retailDisplayOnMinimap(kinds().host.minimap(), value, retailMinimapObjectId(*this), highlightIcon(), false,
                               true);
        setFlags(value);
    }
    world().gom.remove(*this); // objectList->Remove(this)
    world().gom.add(*this, 1);
}

void RetailItem::show() {
    grabSceneNode(0, nullptr);
    setFlags(flags() | 2);
    // Checked: the original dereferences the billboard without a NULL check.
    if (!billboardNode)
        throw std::runtime_error("Item::show without a billboard (original NULL dereference).");
    kinds().host.showItemBillboard(*this, *billboardNode);
    if (highlightIcon() != -1 && type != 3) {
        auto value = flags(); // ScriptManager::displayOnMinimap(this, true, true)0x33e975
        retailDisplayOnMinimap(kinds().host.minimap(), value, retailMinimapObjectId(*this), highlightIcon(), true,
                               true);
        setFlags(value);
    }
    world().gom.remove(*this);
    world().gom.add(*this, 0);
}

RetailActorScene *RetailItem::grabSceneNode(std::int32_t, void ***) {
    void **parameters = nullptr;
    RetailTransformation::grabSceneNode(2, &parameters);
    auto *root = sceneNode();
    // Checked: the original reads parameters[1] / [0] without a NULL check.
    if (!parameters)
        throw std::runtime_error("Item::grabSceneNode without pool parameters (original NULL dereference).");
    glowPool = static_cast<std::int16_t>(reinterpret_cast<std::intptr_t>(parameters[1]));
    attachedNode = parameters[0];
    // SceneNodeManager::grab(billboardPool, NULL, 0, NULL)0x322389.
    billboardNode = world().pools.grab(glowPool, nullptr, 0, nullptr);
    kinds().host.animateItem(*this, *root); // Item::animate(true, true, true)0x2fcb9d
    if (!billboardNode)
        throw std::runtime_error("Item billboard grab returned NULL (original NULL dereference).");
    kinds().host.placeItemBillboard(*this, *billboardNode, attachedNode, *root);
    return root;
}

void RetailItem::dropSceneNode() {
    RetailTransformation::dropSceneNode();
    attachedNode = nullptr;
    world().pools.drop(glowPool, billboardNode); // SceneNodeManager::drop0x3219cd
    billboardNode = nullptr;
}

void RetailItem::setupSceneNode(int poolID, RetailActorScene &scene, int count, void **parameters) {
    RetailLevelObject::setupSceneNode(poolID, scene, count, parameters);
    kinds().host.setupItemSceneNode(*this, poolID, scene, count, parameters);
}

void RetailItem::warmUp() {
    RetailLevelObject::warmUp();
    const auto pool = world().tables.poolId[cachedMetatype()];
    if (pool != RetailLevelObjectTables::noPool)
        world().pools.manage(pool, this, 2); // SceneNodeManager::manage(pool, this, 2)0x321699
}

void RetailItem::setPosition(const std::array<float, 3> &value) {
    RetailLevelObject::setPosition(value);
    RetailTransformation::setPosition(value);
}

void RetailItem::update(std::int32_t elapsed) {
    RetailLevelObject::update(elapsed);
    if (unlocked()) {
        if (type == 3 && kinds().host.wantedLevel() == 0) {
            lockThenRearm();
            return;
        }
        const auto position = getPosition();
        const auto camera = kinds().host.cameraPosition();
        const float dx = position[0] - camera[0], dy = position[1] - camera[1], dz = position[2] - camera[2];
        const float xy = dx * dx + dy * dy;
        const float distanceSquared = xy + dz * dz;
        constexpr float visibility = 25000000.0f; // 0x4bbebc20
        if (flags() & 2) {
            if (distanceSquared > visibility)
                hide();
        } else if (distanceSquared <= visibility) {
            show();
        }
    } else if (type != 3 || kinds().host.wantedLevel() != 0) {
        unknown96 += static_cast<std::uint32_t>(elapsed);
        if (unknown96 >= unknown92)
            unlock();
    }
}

// ================================================================ Path
RetailPath::RetailPath(RetailLevelObjectKindsWorld &world) : RetailTransformation(world) {}

namespace {
struct PathLevelObjectLoad final : RetailNpcPathLoadHost {
    std::function<void()> run;
    void loadLevelObject(const RetailNpcPathSource &) override { run(); }
};
} // namespace

void RetailPath::load(RetailPathRecord record) {
    // The record array becomes the RetailNpcPath source; its release after the
    // conversion is the original delete[] data.values. sourceIndex has no catalogue
    // index at this boundary (the Path is identified by its LevelObject): 0.
    RetailNpcPathSource source{0, std::move(record.values)};
    PathLevelObjectLoad host;
    host.run = [&] { loadLevelObject(std::move(record.basic)); }; // LevelObject::Load (CGameFactory)
    points.reset();
    points.emplace(std::move(source), host);
}

std::int32_t RetailPath::getSize() const {
    if (!points)
        throw std::logic_error("Path::getSize before Path::Load (original uninitialized +0x70).");
    return points->getSize();
}

bool RetailPath::getWaypoint(std::int32_t index, RetailNpcPathPoint &point) const {
    if (!points)
        throw std::logic_error("Path::getWaypoint before Path::Load (original uninitialized +0x70).");
    return points->getWaypoint(index, point);
}
