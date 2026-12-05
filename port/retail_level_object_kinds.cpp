#include "retail_level_object_kinds.h"

#include "retail_actor_scene.h"
#include "retail_minimap.h"
#include "retail_vehicle.h" // retailVehicleRotate: quaternion::operator*(vector3d)0x251d99

#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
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

// ---------------------------------------------------------------- Item::pickup steps (OG-348)
namespace {
// The original 32-bit adds / subtracts (adds / subs: two's-complement wrap).
std::int32_t wrapAdd(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) + static_cast<std::uint32_t>(b));
}
std::int32_t wrapSub(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) - static_cast<std::uint32_t>(b));
}
} // namespace

bool RetailItem::isUsable() {
    auto &h = kinds().host.itemPickup();
    // 0x2fc49c `cmp r3, #9; bls`: an itemType above 9 (unsigned) returns 0.
    switch (type) {
    case 1: // 0x2fc4ec: GetPlayer; +0x1fc[+0x1ac]; `cmp #0xc7; bgt` -> 0.
        return h.playerContextArmor() <= 199;
    case 2: { // 0x2fc4b2: GetPlayer +4 vt+0x50, then GetPlayer +4 vt+0x4c; `cmp; bge` -> 0.
        const auto health = h.playerGetHealth();
        return health < h.playerGetMaxHealth();
    }
    case 3: // 0x2fc4da: WantedLevelManager::getInstance +8 != 0.
        return kinds().host.wantedLevel() != 0;
    case 0: case 4: case 5: case 6: case 7: case 8: case 9: // 0x2fc4d6
        return true;
    default:
        return false;
    }
}

void RetailItem::add() {
    auto &h = kinds().host.itemPickup();
    const std::int32_t amount = unknown104; // ldrsh [this, #0x68]
    switch (type) {
    case 0: // 0x2fcaa2
        h.addCash(amount, 3000);
        h.recordDroppedCash(amount);
        break;
    case 1: { // 0x2fcabe: +0x1fc[context] += amount; above 200 it is stored as 200.
        auto armor = wrapAdd(h.playerContextArmor(), amount);
        if (armor > 200)
            armor = 200;
        h.setPlayerContextArmor(armor);
        h.recordArmor(itemId);
        break;
    }
    case 2: { // 0x2fcaf2: +0xe0 += amount; above +0xdc it is stored as +0xdc.
        auto health = wrapAdd(h.playerHealthWord(), amount);
        const auto maximum = h.playerMaxHealthWord();
        if (health > maximum)
            health = maximum;
        h.setPlayerHealthWord(health);
        h.recordHealthPack(itemId);
        break;
    }
    case 3: { // 0x2fca58: +8 - amount clamped to 0..5, _processWantedLevel, recordBadgesEscaped(amount).
        auto wanted = wrapSub(kinds().host.wantedLevel(), amount);
        if (wanted > 5)
            wanted = 5;
        else if (wanted < 0)
            wanted = 0;
        h.setWantedLevel(wanted);
        h.processWantedLevel();
        h.recordBadgesEscaped(amount);
        break;
    }
    case 4: addWeapon(1); addAmmo(0, amount); break; // 0x2fcb1a
    case 5: addWeapon(3); addAmmo(1, amount); break; // 0x2fcb2e
    case 6: addWeapon(4); addAmmo(2, amount); break; // 0x2fcb42
    case 7: addWeapon(5); addAmmo(3, amount); break; // 0x2fcb56
    case 8: addWeapon(7); addAmmo(4, amount); break; // 0x2fcb6a
    case 9: addWeapon(8); addAmmo(5, amount); break; // 0x2fca8e
    default: // 0x2fca4a `bhi`
        break;
    }
}

void RetailItem::addAmmo(std::int32_t ammoType, std::int32_t amount) {
    auto &h = kinds().host.itemPickup();
    h.setAmmo(ammoType, wrapAdd(h.getAmmo(ammoType), amount));
}

void RetailItem::addWeapon(std::int32_t weaponId) {
    auto &h = kinds().host.itemPickup();
    auto *weapon = h.getWeaponInList(weaponId);
    if (!weapon)
        throw std::logic_error("Item::addWeapon 0x2fc941: WeaponManager::getWeaponInList(" + std::to_string(weaponId) +
                               ", -1) is NULL (the original dereferences it in Weapon::isLocked 0x330379).");
    // The HUD switch both branches share (0x2fc996..0x2fc9c4 / 0x2fc9d6..0x2fca04): with no weapon limit,
    // when the current weapon's type is below `weapon`'s, or (second getCurrentWeapon) is 9, switch to `to`.
    const auto switchTo = [&](RetailWeaponState &to) {
        if (h.getWeaponLimitedTo() != -1)
            return;
        const auto current = [&]() -> RetailWeaponState & {
            auto *value = h.getCurrentWeapon();
            if (!value)
                throw std::logic_error("Item::addWeapon 0x2fc941: WeaponManager::getCurrentWeapon is NULL (the "
                                       "original dereferences it in Weapon::getWeaponType 0x330355).");
            return *value;
        };
        const auto currentType = h.weaponType(current());
        if (!(currentType < h.weaponType(*weapon)) && h.weaponType(current()) != 9)
            return;
        h.hudSwitchWeapon(h.weaponType(to));
    };
    if (h.weaponIsLocked(*weapon)) { // 0x2fc9ca
        h.weaponUnlock(*weapon);
        switchTo(*weapon);
        return;
    }
    RetailWeaponState *second = nullptr;
    if (weaponId == 1) // 0x2fc96e
        second = h.getWeaponInList(2);
    else if (weaponId == 5) // 0x2fca0a
        second = h.getWeaponInList(6);
    else
        return;
    if (!second || !h.weaponIsLocked(*second)) // 0x2fc97c / 0x2fc986
        return;
    h.weaponUnlock(*second);
    switchTo(*second);
}

void RetailItem::playPickupSound() {
    // 0x2fcf04 `bhi`: no sound outside 0..9.
    std::int32_t id;
    switch (type) {
    case 0: id = 147; break; // 0x2fcf3e
    case 1: id = 150; break; // 0x2fcf68
    case 2: id = 130; break; // 0x2fcf92
    case 3: id = 156; break; // 0x2fcfbc
    case 4: case 5: case 6: case 7: case 8: case 9: id = 143; break; // 0x2fcf12
    default: return;
    }
    kinds().host.itemPickup().playSound(id);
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
