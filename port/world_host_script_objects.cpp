#include "world_host_script_objects.h"

#include "retail_actor_animation_host.h"
#include "retail_actor_scene.h"
#include "retail_character.h"
#include "retail_game_object_manager.h"
#include "retail_level_object_kinds.h"
#include "retail_lock.h"
#include "retail_minimap.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_timeline.h"
#include "retail_vehicle.h"
#include "retail_ai.h"
#include "retail_character_target.h"
#include "world_host_ai.h"
#include "world_host_contacts.h"
#include "world_host_kinds.h"
#include "world_host_player.h"
#include "world_host_spawn.h"
#include "world_host_script_game.h"
#include "world_host_vehicle_attributes.h"
#include "world_session.h"

#include <stdexcept>
#include <string>

// ---------------------------------------------------------------- the world session's owners
RetailGameObjectManagerLists *RetailWorldSessionScriptObjectsOwners::gameObjectLists() {
    auto *gom = s.loader().manager();
    return gom ? &gom->lists() : nullptr;
}
RetailActorAnimationGlobals &RetailWorldSessionScriptObjectsOwners::animation() { return s.animation(); }
std::array<float, 3> RetailWorldSessionScriptObjectsOwners::cameraPosition() { return s.kindsHost().cameraPosition(); }
RetailMiniMap *RetailWorldSessionScriptObjectsOwners::minimap() { return s.kindsHost().minimap(); }
RetailLock &RetailWorldSessionScriptObjectsOwners::lock() { return s.lock().getInstance(); }
std::int32_t RetailWorldSessionScriptObjectsOwners::lrand48() { return s.random().lrand48(); }
RetailLevelObjectKindsGlobals &RetailWorldSessionScriptObjectsOwners::kindGlobals() { return s.kindGlobals(); }

RetailVehicleDisableHost &RetailScriptObjectsOwners::vehicleDisable() {
    throw std::logic_error("Vehicle::disable 0x310fa9: these K33 owners bind no RetailVehicleDisableHost (its "
                           "PlayerTest / CHudManager / CControlManager / CameraManager / AIManager callees).");
}

// ---------------------------------------------------------------- OG-308: Vehicle::disable's callees
namespace {
// Over the session: PlayerTest::GetPlayer is GS3DStuff::playerTest (RetailWorldSession::player, NULL before step
// 9: every Player row throws, as the original dereferences it), the Player host (K04, step 9) answers
// CHudManager::walking / CControlManager::exitCar / CameraManager::enterMode (its RetailPlayerTargetHost camera),
// the MiniMap is the K27 kinds host's and its +0x44 the session's followed object, Character +196 the K23
// RetailWorldContactCharacters record, Character vt+0xbc the K20 seats and AIManager the K21 RetailWorldAi.
class RetailWorldSessionVehicleDisable final : public RetailVehicleDisableHost {
  public:
    RetailWorldSessionVehicleDisable(RetailWorldSession &session, RetailWorldAi &owner, RetailSpawnSeatVehicles &seat)
        : s(session), ai(owner), seats(seat) {}
    void minimapFollowPlayer() override {
        auto &p = player("Application +0x4c +0x88 +0x44 = GetPlayer() + 4");
        if (s.kindsHost().minimap())
            s.setMinimapFollowed(&p);
    }
    std::uint32_t playerFlags240() override { return player("PlayerTest +0xf0").movementState().movementFlags; }
    bool playerHasVehicle() override {
        return player("PlayerTest +4 vt+0xbc getVehicle 0x301231").getVehicle() != nullptr;
    }
    void playerStopDriving(std::int32_t state, bool left) override {
        player("PlayerTest::stopDriving 0x304701").stopDriving(state, left);
    }
    void playerSetAnimation(std::int32_t id, float speed, bool a, bool b, bool c) override {
        player("Character::setAnimation 0x2f1d91").setAnimation(id, speed, a, b, c);
    }
    void hudWalking() override { playerHost("CHudManager::walking 0x323b01").hudWalking(); }
    void exitCar(bool restore) override { playerHost("CControlManager::exitCar 0x32d501").exitCar(restore); }
    void cameraEnterMode(std::int32_t mode, float transition, std::int32_t flag) override {
        auto &p = player("CameraManager::enterMode 0x3322bd");
        playerHost("CameraManager::enterMode 0x3322bd").targetWorld().camera().enterMode(mode, p, transition, flag != 0);
    }
    void playerClearVehicle() override { player("PlayerTest::setVehicle 0x301f01").setVehicle(nullptr); }
    void playerSetTarget(bool changeCamera) override {
        player("PlayerTest::_SetTarget 0x301261").setPlayerTarget(nullptr, changeCamera);
    }
    void playerClearMoveTarget() override { player("PlayerTest +0x170").scriptState().moveToTarget.reset(); }
    void playerClearNearVehicle() override { player("PlayerTest +0x138").scriptState().nearVehicle.reset(); }
    void removeAI(RetailVehicle &vehicle) override { ai.manager().removeAI(ai.vehicleView(vehicle)); }
    RetailPhysicsOwnerState *characterLastHitVehicle(RetailCharacter &character) override {
        return s.contactCharacters().character(character).lastHitVehicle;
    }
    void clearCharacterLastHitVehicle(RetailCharacter &character) override {
        s.contactCharacters().storeLastHitVehicle(character, nullptr);
    }
    RetailVehicle *characterVehicle(RetailCharacter &character) override {
        const auto seat = character.getVehicle(); // vt+0xbc
        return seat ? &seats.vehicle(*seat) : nullptr;
    }

  private:
    RetailPlayerObject &player(const char *callee) {
        auto *p = s.player().get();
        if (!p)
            throw std::logic_error(std::string("Vehicle::disable 0x310fa9: ") + callee +
                                   " on a NULL PlayerTest::GetPlayer() (before GS3DStuff::load step 9; the original "
                                   "dereferences it).");
        return *p;
    }
    RetailWorldPlayerHost &playerHost(const char *callee) {
        auto *h = s.playerHost();
        if (!h)
            throw std::logic_error(std::string("Vehicle::disable 0x310fa9: ") + callee +
                                   " before the step-9 Player host exists.");
        return *h;
    }
    RetailWorldSession &s;
    RetailWorldAi &ai;
    RetailSpawnSeatVehicles &seats;
};
} // namespace

RetailWorldSessionScriptObjectsOwners::RetailWorldSessionScriptObjectsOwners(RetailWorldSession &session,
                                                                             RetailWorldAi &ai,
                                                                             RetailSpawnSeatVehicles &seats)
    : s(session), disableHost(std::make_unique<RetailWorldSessionVehicleDisable>(session, ai, seats)) {}
RetailWorldSessionScriptObjectsOwners::~RetailWorldSessionScriptObjectsOwners() = default;
RetailVehicleDisableHost &RetailWorldSessionScriptObjectsOwners::vehicleDisable() { return *disableHost; }

// ---------------------------------------------------------------- helpers
namespace {
RetailScriptVec3 vec(const std::array<float, 3> &value) { return {value[0], value[1], value[2]}; }
std::array<float, 3> arr(const RetailScriptVec3 &value) { return {value.x, value.y, value.z}; }

// Character +0xec (movementFlags) bit 0x800: the animation lock every Character animation setter tests first.
constexpr std::uint32_t animationLocked = 0x800u;

// LevelObject +24 PhysicAttributes ->+8 PhysicInfo[0]: the selected triangle of the object's height owner
// (LevelObject::GetMatID 0x316831 reads its +0x00 halfword, GetTriID 0x317825 its +0x08 halfword).
CityNavigation::TriangleRef physicInfoTriangle(RetailLevelObject &object, const char *callee) {
    if (auto *character = dynamic_cast<RetailCharacter *>(&object)) {
        auto *physics = character->characterPhysics();
        if (!physics)
            throw std::runtime_error(std::string(callee) +
                                     ": the Character's PhysicAttributes (+24) is NULL (original NULL dereference).");
        return physics->actor().heightController().state(0).triangle;
    }
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object)) {
        auto *attributes = vehicle->physicAttributesObject();
        if (!attributes)
            throw std::runtime_error(std::string(callee) +
                                     ": the Vehicle's PhysicAttributes (+24) is NULL before CreateBody (original "
                                     "NULL dereference).");
        auto *world = dynamic_cast<RetailWorldVehiclePhysicAttributes *>(attributes);
        if (!world)
            throw std::logic_error(std::string(callee) +
                                   ": the Vehicle's PhysicAttributes is not the K45 RetailWorldVehiclePhysicAttributes "
                                   "(no PhysicInfo view).");
        return world->heightController().state(0).triangle;
    }
    throw std::logic_error(std::string(callee) +
                           ": the object's PhysicAttributes (+24) PhysicInfo has no native view (only a Character's "
                           "or a Vehicle's is ported).");
}

RetailPath &pathOf(RetailScriptObject value, const char *callee) {
    auto *path = dynamic_cast<RetailPath *>(&RetailWorldScriptGame::levelObject(value, callee));
    if (!path)
        throw std::invalid_argument(std::string(callee) + " on a LevelObject that is not a Path.");
    return *path;
}

RetailShopObject &shopOf(RetailScriptObject value, const char *callee) {
    auto *shop = dynamic_cast<RetailShopObject *>(&RetailWorldScriptGame::levelObject(value, callee));
    if (!shop)
        throw std::invalid_argument(std::string(callee) + " on a LevelObject that is not a Shop.");
    return *shop;
}
} // namespace

// ---------------------------------------------------------------- RetailWorldScriptObjects
RetailGameObjectManagerLists &RetailWorldScriptObjects::lists(const char *callee) {
    auto *gom = o.gameObjectLists();
    if (!gom)
        throw std::logic_error(std::string(callee) +
                               " on a NULL GS3DStuff::s_gom (before GameObjectManager::Setup).");
    return *gom;
}

// Opcode 46: GameObjectManager::GetFirst(s_gom, 0) 0x314ff5 (list 0's GameObjectList::GetFirst), then the
// LevelObject +0xc chain.
std::vector<RetailScriptObject> RetailWorldScriptObjects::gameObjects() {
    std::vector<RetailScriptObject> result;
    for (auto *entry = lists("GameObjectManager::GetFirst 0x314ff5").first(0); entry; entry = entry->next()) {
        auto *level = dynamic_cast<RetailLevelObject *>(entry);
        if (!level)
            throw std::logic_error("GameObjectManager list 0 holds an object that is not a LevelObject.");
        result.push_back(RetailWorldScriptGame::handle(level));
    }
    return result;
}

bool RetailWorldScriptObjects::isEnabled(RetailScriptObject value) {
    return RetailWorldScriptGame::levelObject(value, "LevelObject::isEnabled 0x31683d").enabled();
}

void RetailWorldScriptObjects::enable(RetailScriptObject value) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x74 enable");
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&level))
        return vehicle->enableVehicle(); // Vehicle::enable 0x30bb65 (OG-329)
    level.enable();
}

void RetailWorldScriptObjects::disable(RetailScriptObject value) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x78 disable");
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&level))
        return vehicle->disableVehicle(o.vehicleDisable()); // Vehicle::disable 0x310fa9 (OG-308)
    level.disable();
}

bool RetailWorldScriptObjects::isDead(RetailScriptObject value) {
    return RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x54 isDead").isDead();
}

void RetailWorldScriptObjects::showHighlight(RetailScriptObject value, std::int32_t id) {
    RetailWorldScriptGame::levelObject(value, "LevelObject::showHighlight 0x316d09").showHighlight(id);
}

bool RetailWorldScriptObjects::isPhotographed(RetailScriptObject value) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x68 isPhotographed");
    if (auto *npc = dynamic_cast<RetailNpc *>(&level))
        return (npc->flags356Value() & 0x20000u) != 0; // NPC::isPhotographed 0x2fd46d: +356 lsl 14, lsr 31
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&level))
        return (vehicle->vehicleFlags() & 0x8000u) != 0; // Vehicle::isPhotographed 0x307b45: +344 lsl 16, lsr 31
    return false;                                        // LevelObject::isPhotographed 0x2f1441: `return 0`
}

std::int32_t RetailWorldScriptObjects::metatype(RetailScriptObject value) {
    return RetailWorldScriptGame::levelObject(value, "LevelObject::GetMetatype 0x316a51").metatype();
}

void RetailWorldScriptObjects::stop(RetailScriptObject value) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x70 Stop");
    if (auto *player = dynamic_cast<RetailPlayerObject *>(&level))
        return player->stop(); // PlayerTest::Stop 0x301a3d (the +4 base's slot is its thunk 0x301a28)
    if (auto *npc = dynamic_cast<RetailNpc *>(&level))
        return npc->stop(); // NPC::Stop 0x2fd821
    if (auto *character = dynamic_cast<RetailCharacter *>(&level))
        return character->characterStop(); // Character::Stop 0x2f1d3d
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&level))
        return vehicle->stop(); // Vehicle::Stop 0x309ead
    // LevelObject::Stop 0x316839 (Transformation kinds, Weapon, Rocket): `bx lr`.
}

RetailScriptVec3 RetailWorldScriptObjects::position(RetailScriptObject value) {
    return vec(RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x30 GetPosition").getPosition());
}

RetailScriptQuaternion RetailWorldScriptObjects::rotation(RetailScriptObject value) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x34 GetRotation");
    RetailSceneQuaternion q;
    if (auto *transformation = dynamic_cast<RetailTransformation *>(&level)) {
        q = transformation->getRotation(); // Transformation::GetRotation 0x307805: this + 0x40
    } else {
        // LevelObject::GetRotation 0x316899: sceneNode (+16) vt+0xa8, no NULL test.
        auto *scene = level.sceneNode();
        if (!scene)
            throw std::runtime_error("LevelObject::GetRotation 0x316899 without a scene node (original NULL "
                                     "dereference).");
        q = scene->root().rotation();
    }
    return {q[0], q[1], q[2], q[3]};
}

void RetailWorldScriptObjects::setPosition(RetailScriptObject value, const RetailScriptVec3 &position) {
    RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x40 SetPosition").setPosition(arr(position));
}

void RetailWorldScriptObjects::setRotation(RetailScriptObject value, const RetailScriptQuaternion &rotation) {
    RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x48 SetRotation")
        .setRotation({rotation.x, rotation.y, rotation.z, rotation.w});
}

RetailScriptVec3 RetailWorldScriptObjects::front(RetailScriptObject value) {
    return vec(RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x3c GetFront").getFront());
}

std::uint16_t RetailWorldScriptObjects::materialId(RetailScriptObject value) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x28 GetMatID");
    if (auto *transformation = dynamic_cast<RetailTransformation *>(&level)) {
        // Transformation::GetMatID 0x3077e1: ldrh +0x50, which Transformation(int) leaves unwritten.
        const auto id = transformation->materialID();
        if (!id)
            throw std::runtime_error("Transformation::GetMatID 0x3077e1 reads +0x50 that no Transformation::Load "
                                     "wrote (uninitialized memory).");
        return *id;
    }
    return physicInfoTriangle(level, "LevelObject::GetMatID 0x316831").buffer;
}

std::uint16_t RetailWorldScriptObjects::triangleId(RetailScriptObject value) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x2c GetTriID");
    if (auto *transformation = dynamic_cast<RetailTransformation *>(&level)) {
        // Transformation::GetTriID 0x3077e9: ldrh +0x52.
        const auto id = transformation->triangleID();
        if (!id)
            throw std::runtime_error("Transformation::GetTriID 0x3077e9 reads +0x52 that no Transformation::Load "
                                     "wrote (uninitialized memory).");
        return *id;
    }
    return physicInfoTriangle(level, "LevelObject::GetTriID 0x317825").indexOffset;
}

std::uint32_t RetailWorldScriptObjects::objectFlags(RetailScriptObject value) {
    return RetailWorldScriptGame::levelObject(value, "LevelObject +4 flags").flags();
}

void RetailWorldScriptObjects::setObjectFlags(RetailScriptObject value, std::uint32_t flags) {
    // Script::executeCommand / Script::rewind: `str` of the whole LevelObject +4 word (the VM computes it).
    RetailWorldScriptGame::levelObject(value, "LevelObject +4 flags store").storeFlags4(flags);
}

void RetailWorldScriptObjects::setAnimation(RetailScriptObject value, const std::string &name, std::int32_t speed,
                                            bool a, bool b, bool c) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x8c setAnimation(const char*)");
    if (auto *character = dynamic_cast<RetailCharacter *>(&level))
        return character->setAnimationByName(name.c_str(), speed, a, b, c); // Character::setAnimation 0x2f14f9
    // LevelObject::setAnimation(const char*, int, bool, bool, bool) 0x2f7505: `return 0`.
}

void RetailWorldScriptObjects::setNextAnimation(RetailScriptObject value, const std::string &name, std::int32_t speed,
                                                bool a, bool b, bool c) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x94 setNextAnimation(const char*)");
    auto *character = dynamic_cast<RetailCharacter *>(&level);
    if (!character)
        return; // LevelObject::setNextAnimation(const char*, ...) 0x2f7509: `bx lr`.
    // Character::setNextAnimation(const char*, ...) 0x2f1f45: +0xec & 0x800 returns; else
    // s_timelineController vt+0x18 getClipIndex(name), then this vt+0x98 setNextAnimation(id, speed, a, b, c)
    // (Character 0x2f1f35 for every Character: NPC and PlayerTest do not override slot 0x98).
    if (character->flags240() & animationLocked)
        return;
    const auto &controller = o.animation().sharedTimeline();
    if (!controller)
        throw std::runtime_error("Character::setNextAnimation(const char*) 0x2f1f45 reads a NULL "
                                 "Character::s_timelineController (original NULL dereference at 0x2f1f6e).");
    const auto id = controller->clipIndex(name);
    setNextAnimationIndex(value, id, speed, a, b, c);
}

void RetailWorldScriptObjects::setNextAnimationIndex(RetailScriptObject value, std::int32_t id, std::int32_t, bool,
                                                     bool, bool) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x98 setNextAnimation(int)");
    auto *character = dynamic_cast<RetailCharacter *>(&level);
    if (!character)
        return; // LevelObject::setNextAnimation(int, ...) 0x2f750d: `bx lr`.
    // Character::setNextAnimation(int, ...) 0x2f1f35: unless +0xec & 0x800, +0xf4 = id. The native Character
    // keeps +0xf4 twice: its own nextAnimationWord (the NPC combat reads) and the animation clock's
    // nextAnimation (Character::setAnimation's deferral and the Player's car words): both are stored.
    if (character->flags240() & animationLocked)
        return;
    character->nextAnimationWord() = id;
    character->movementState().animation.nextAnimation = id;
}

void RetailWorldScriptObjects::setAnimationSpeedMultiplier(RetailScriptObject value, std::int32_t speed) {
    auto &level = RetailWorldScriptGame::levelObject(value, "LevelObject vt+0x88 setAnimationSpeedMultiplier");
    if (auto *character = dynamic_cast<RetailCharacter *>(&level))
        // Character::setAnimationSpeedMultiplier 0x2f14f1: +0x98 = speed (the multiplier Character::setAnimation
        // scales the rate with: RetailAnimationClock::speedMultiplier).
        character->movementState().animation.speedMultiplier = speed;
    // LevelObject::setAnimationSpeedMultiplier 0x2f7501: `bx lr`.
}

std::int32_t RetailWorldScriptObjects::pathSize(RetailScriptObject value) {
    return pathOf(value, "Path::getSize 0x300b11").getSize();
}

void RetailWorldScriptObjects::shopLock(RetailScriptObject value) { shopOf(value, "Shop::lock 0x306341").lock(); }

void RetailWorldScriptObjects::shopUnlock(RetailScriptObject value) {
    auto &shop = shopOf(value, "Shop::unlock 0x3060dd");
    // vt+0x30 GetPosition (Transformation::GetPosition 0x30783d) minus the camera's position; the squared
    // length in the original soft-float order ((dx*dx + dy*dy) + dz*dz), compared > 1e8 (0x4cbebc20).
    const auto position = shop.getPosition();
    const auto camera = o.cameraPosition();
    const float dx = position[0] - camera[0], dy = position[1] - camera[1], dz = position[2] - camera[2];
    const float squared = (dx * dx + dy * dy) + dz * dz;
    if (squared > 100000000.0f) {
        // 0x30615e..0x30617c: +4 |= 1 (0x306166), s_gom vt+0x8 GameObjectManager::Remove 0x314f15(this), then
        // GameObjectManager::Add 0x31502d(this, 1). s_gom is resolved first so a NULL s_gom refuses before the
        // store (the original stores +4, then faults on the NULL s_gom).
        auto &gom = lists("Shop::unlock 0x3060dd");
        shop.storeFlags4(shop.flags() | 1u);
        gom.remove(shop);
        gom.add(shop, 1);
    } else {
        shop.enable(); // vt+0x74 Checkpoint::enable 0x2f7569
    }
    // 0x306180: MiniMap::registerForMapTracking(this, false) 0x329679 when CHudManager +0x88 is not NULL.
    if (auto *map = o.minimap())
        map->registerForMapTracking(retailMinimapObjectId(shop), shop.highlightIcon(), false);
}

void RetailWorldScriptObjects::shopTrigger(RetailScriptObject value, bool trigger) {
    shopOf(value, "Shop::trigger 0x305e29").trigger(trigger);
}

bool RetailWorldScriptObjects::shopTriggered(RetailScriptObject value) {
    return shopOf(value, "Shop::triggered 0x305ccd").triggered(); // ldrb +0x68
}

RetailScriptObject RetailWorldScriptObjects::lockTarget() {
    return RetailWorldScriptGame::handle(o.lock().target()); // Lock::getInstance 0x2fd1cd ->+4
}

void RetailWorldScriptObjects::placeItem(std::int32_t item, const RetailScriptVec3 &position) {
    // Item::place(int, vector3d) 0x2fc5d1: `cmp r0, #9; bhi` returns for a type outside 0..9 (unsigned).
    if (static_cast<std::uint32_t>(item) > 9u)
        return;
    static constexpr std::int32_t metatypes[10] = {16, 6, 69, 114, 9, 1, 129, 156, 124, 131};
    auto &gom = lists("Item::place 0x2fc5d1");
    // 0x2fc5f2: GameObjectManager::CreateGameObjectFromMetatype 0x315969 (static_cast<Item*>).
    auto *created = gom.createFromMetatype(metatypes[item]);
    auto *placedItem = dynamic_cast<RetailItem *>(created);
    if (!placedItem)
        throw std::logic_error("Item::place 0x2fc5d1 (type " + std::to_string(item) + "): metatype " +
                               std::to_string(metatypes[item]) +
                               " did not create an Item (the original static_cast<Item*> of another kind).");
    // 0x2fc5fe..0x2fc608: AddGameObjectOfType(LevelObject::s_type[item +36]).
    gom.addGameObjectOfType(placedItem->levelCategory());
    placedItem->setPosition(arr(position));             // 0x2fc614: vt+0x40 Item::SetPosition 0x2fc299
    placedItem->storeFlags4(placedItem->flags() | 1u);   // 0x2fc61a..0x2fc61e: +4 |= 1
    gom.add(*placedItem, 1);                            // 0x2fc624: GameObjectManager::Add 0x31502d(item, 1)
    placedItem->unlock();                               // 0x2fc62a: Item::unlock 0x2fc125
    placedItems().pushBack(*placedItem);                // 0x2fc638: s_placedItems.push_back(item)
}

RetailPlacedItems &RetailWorldScriptObjects::placedItems() { return o.kindGlobals().placedItems; }

void RetailWorldScriptObjects::removeAllPlacedItems() {
    // Item::removeAllPlacedItems 0x2fc425: for i < used: s_gom vt+0xc RemoveAndDestroy(data[i]) (s_gom and
    // used reread every pass); then operator delete(data), data = 0, used = allocated = 0, sorted = true.
    auto &placed = placedItems();
    for (std::size_t i = 0; i < placed.size(); ++i) {
        auto &gom = lists("Item::removeAllPlacedItems 0x2fc425");
        auto *item = placed.at(i);
        if (!item)
            throw std::runtime_error(
                "Item::removeAllPlacedItems 0x2fc425: Item::s_placedItems[" + std::to_string(i) +
                "] was destroyed after Item::place (Item::lock 0x2fc67d flags 0x100, or a GameObjectManager list "
                "clear) and still dangles; the original GameObjectManager::RemoveAndDestroy 0x315f05 reads its freed "
                "+0x24 / +0x20 and deletes it again (use-after-free, double delete).");
        gom.removeAndDestroy(item);
    }
    placed.reset();
}

std::uint32_t RetailWorldScriptObjects::lrand48() { return static_cast<std::uint32_t>(o.lrand48()); }
