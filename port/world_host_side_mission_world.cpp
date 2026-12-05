#include "world_host_side_mission.h"

#include "retail_ai.h"
#include "retail_character.h"
#include "retail_game_object_manager.h"
#include "retail_level_object_kinds.h"
#include "retail_mission_lifecycle.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_vehicle.h"
#include "world_host_ai.h"
#include "world_host_spawn.h"

#include <string>

// OG-226 (K39): the world callees of SideMission.cpp, TaxiSideMission.cpp, AmbulanceSideMission.cpp,
// DeliverySideMission.cpp, SideMissionManager.cpp and GSSideMissionMenu.cpp over their native owners
// (world_host_side_mission.h lists each). tests/world_host_side_mission_world.cpp checks them against
// tests/world_host_side_mission_world_original.inc (port/build/reviews/OG-226/og226_oracle.py).

namespace {
[[noreturn]] void unported(const std::string &what) { throw RetailSideMissionError(what); }
} // namespace

// ---------------------------------------------------------------- GameObjectManager::spawnNPC 0x316385
RetailLevelObject &retailGameObjectManagerPlaceSpawnedNpc(RetailLevelObject &npc, RetailGameObjectManagerLists &lists,
                                                          RetailSpawnPhysicCallees &physics,
                                                          const RetailLevelObjectTables &tables,
                                                          RetailSideMissionVector position, std::uint16_t region,
                                                          std::uint16_t surface) {
    npc.onSpawn();                                         // 0x3163b8: vt+0x18 OnSpawn
    npc.setPosition(position);                             // 0x3163c2: vt+0x40 SetPosition(position)
    const RetailSpawnVector current = npc.getPosition();   // 0x3163ce: vt+0x30 GetPosition
    physics.init(npc, region, surface, current);           // 0x3163d8: PhysicAttributes::Init(+0x18, ...)
    position[2] = physics.height(npc, position);           // 0x3163e4: GetHeight(+0x18, position, 0, false)
    npc.setPosition(position);                             // 0x3163f2: vt+0x40 SetPosition(position)
    lists.addGameObjectOfType(tables.category[npc.cachedMetatype()]); // 0x316404: s_type[npc +0x24]
    return npc;
}

RetailLevelObject &retailGameObjectManagerSpawnNpcAt(RetailGameObjectManager &gom, RetailRandomPositionSource &random,
                                                     RetailSpawnPhysicCallees &physics,
                                                     const RetailLevelObjectTables &tables, std::int32_t metatype,
                                                     std::int32_t behavior, RetailSideMissionVector position,
                                                     std::uint16_t region, std::uint16_t surface) {
    // 0x3163ac: spawnNPC(metatype, behavior, -1) 0x316215.
    auto &npc = retailGameObjectManagerSpawnNpc(gom, random, metatype, behavior, -1);
    return retailGameObjectManagerPlaceSpawnedNpc(npc, gom.lists(), physics, tables, position, region, surface);
}

// ---------------------------------------------------------------- owner reads
RetailSideMissionObject RetailWorldSideMissionWorld::handle(const RetailLevelObject *object) {
    return reinterpret_cast<RetailSideMissionObject>(object);
}

RetailLevelObject &RetailWorldSideMissionWorld::object(RetailSideMissionObject value, const char *callee) const {
    if (!value)
        throw RetailSideMissionError(std::string(callee) + " on a NULL LevelObject (the original dereferences it).");
    // Not a list-membership check: SideMission::stop 0x346fd1 re-Adds the passenger after Remove left it
    // with no list, as the original does.
    return *reinterpret_cast<RetailLevelObject *>(value);
}

RetailGameObjectManager &RetailWorldSideMissionWorld::gom(const char *callee) const {
    auto *manager = o.gom();
    if (!manager)
        throw RetailSideMissionError(std::string(callee) + " on a NULL GameObjectManager::s_gom (before "
                                                           "GameObjectManager::Setup, world-load step 2).");
    return *manager;
}

RetailGameObjectManagerLists &RetailWorldSideMissionWorld::lists(const char *callee) const {
    auto *value = o.lists();
    if (!value)
        throw RetailSideMissionError(std::string(callee) + " on a NULL GameObjectManager::s_gom (before "
                                                           "GameObjectManager::Setup, world-load step 2).");
    return *value;
}

RetailPlayerObject &RetailWorldSideMissionWorld::player(const char *callee) const {
    auto *value = o.player();
    if (!value)
        throw RetailSideMissionError(std::string(callee) +
                                     ": PlayerTest::GetPlayer() is NULL (original NULL dereference): no step-9 Player.");
    return *value;
}

RetailVehicle &RetailWorldSideMissionWorld::vehicle(RetailSideMissionObject value, const char *callee) const {
    auto *result = dynamic_cast<RetailVehicle *>(&object(value, callee));
    if (!result)
        throw RetailSideMissionError(std::string(callee) + " on a LevelObject that is not a native Vehicle.");
    return *result;
}

RetailCharacter &RetailWorldSideMissionWorld::character(RetailSideMissionObject value, const char *callee) const {
    auto *result = dynamic_cast<RetailCharacter *>(&object(value, callee));
    if (!result)
        throw RetailSideMissionError(std::string(callee) + " on a LevelObject that is not a native Character.");
    return *result;
}

RetailNpc &RetailWorldSideMissionWorld::npc(RetailSideMissionObject value, const char *callee) const {
    auto *result = dynamic_cast<RetailNpc *>(&object(value, callee));
    if (!result)
        throw RetailSideMissionError(std::string(callee) + " on a LevelObject that is not a native NPC.");
    return *result;
}

// ---------------------------------------------------------------- player, vehicles and level objects
// GetPlayer() vt+0x1c: PlayerTest::getVehicle 0x301231 (the ScriptManager cinematic test, then +0xc0),
// natively RetailPlayerObject::getVehicle; its seat view is the K20 Vehicle.
RetailSideMissionObject RetailWorldSideMissionWorld::playerVehicle() {
    const auto seat = player("PlayerTest::getVehicle 0x301231").getVehicle();
    if (!seat)
        return 0;
    return handle(&o.seats.vehicle(*seat));
}

// vt+0x30 GetPosition (virtual: LevelObject 0x31684d, NPC 0x2fd70d, ...).
RetailSideMissionVector RetailWorldSideMissionWorld::position(RetailSideMissionObject value) {
    return object(value, "LevelObject vt+0x30 GetPosition").getPosition();
}

// LevelObject::GetMetatype 0x316a51.
int32_t RetailWorldSideMissionWorld::metatype(RetailSideMissionObject value) {
    return object(value, "LevelObject::GetMetatype 0x316a51").metatype();
}

// Vehicle +1006 (ldrb, TaxiSideMission::pickUp 0x347fca).
bool RetailWorldSideMissionWorld::immobilized(RetailSideMissionObject value) {
    return vehicle(value, "Vehicle +1006").state().immobilized;
}

// Vehicle::immobilize 0x30a231: RetailVehicle::immobilize is private (OG-252 adds the public seam).
void RetailWorldSideMissionWorld::immobilize(RetailSideMissionObject value) {
    vehicle(value, "Vehicle::immobilize 0x30a231");
    unported("Vehicle::immobilize 0x30a231 has no public native owner: RetailVehicle::immobilize is private "
             "(OG-252 public seam).");
}

// Vehicle::mobilize 0x30a3e5: no RetailVehicle body (OG-252 RetailVehicle::mobilize consolidation).
void RetailWorldSideMissionWorld::mobilize(RetailSideMissionObject value) {
    vehicle(value, "Vehicle::mobilize 0x30a3e5");
    unported("Vehicle::mobilize 0x30a3e5 has no native owner yet (OG-252 RetailVehicle::mobilize).");
}

// Vehicle vt+0x70: Vehicle::Stop 0x309ead.
void RetailWorldSideMissionWorld::stopVehicle(RetailSideMissionObject value) {
    vehicle(value, "Vehicle::Stop 0x309ead").stop();
}

// PlayerTest::addCash 0x301389: the K30 host's body of the same original.
void RetailWorldSideMissionWorld::addCash(int32_t amount, int32_t duration) { o.mission.addCash(amount, duration); }

// ---------------------------------------------------------------- GameObjectManager and checkpoints
// GameObjectManager::GetFirst(list) 0x314ff5, then the LevelObject +0xc chain.
std::vector<RetailSideMissionObject> RetailWorldSideMissionWorld::gameObjects(int32_t list) {
    std::vector<RetailSideMissionObject> result;
    for (auto *entry = lists("GameObjectManager::GetFirst 0x314ff5").first(list); entry; entry = entry->next()) {
        auto *level = dynamic_cast<RetailLevelObject *>(entry);
        if (!level)
            throw RetailSideMissionError("GameObjectManager list " + std::to_string(list) +
                                         " holds an object that is not a LevelObject.");
        result.push_back(handle(level));
    }
    return result;
}

// LevelObject::s_type[LevelObject +0x24] (ldrb; s_type[byte]).
int32_t RetailWorldSideMissionWorld::objectType(RetailSideMissionObject value) {
    return o.tables().category[object(value, "LevelObject::s_type[+0x24]").cachedMetatype()];
}

// GameObjectManager::CreateGameObjectFromMetatype 0x315969 (not added to a list).
RetailSideMissionObject RetailWorldSideMissionWorld::createGameObject(int32_t value) {
    return handle(&gom("GameObjectManager::CreateGameObjectFromMetatype 0x315969").createGameObjectFromMetatype(value));
}

// PhysicAttributes::GetRandomDestination 0x31aa5d: its native body is RetailRandomPosition's private
// randomDestination (reached only through RetailRandomPosition::next); there is no public owner.
RetailSideMissionVector RetailWorldSideMissionWorld::randomDestination(uint16_t, uint16_t &, const RetailSideMissionVector &,
                                                                       float, float) {
    unported("PhysicAttributes::GetRandomDestination 0x31aa5d has no public native owner (RetailRandomPosition::"
             "randomDestination is private).");
}

// vt+0x40 SetPosition (Checkpoint::SetPosition 0x2f7539).
void RetailWorldSideMissionWorld::setPosition(RetailSideMissionObject value, const RetailSideMissionVector &position) {
    object(value, "LevelObject vt+0x40 SetPosition").setPosition(position);
}

// vt+0x74 (Checkpoint::enable 0x2f7569).
void RetailWorldSideMissionWorld::enable(RetailSideMissionObject value) {
    object(value, "LevelObject vt+0x74 enable").enable();
}

// vt+0x78 (LevelObject::disable 0x316e81 for a Checkpoint).
void RetailWorldSideMissionWorld::disable(RetailSideMissionObject value) {
    object(value, "LevelObject vt+0x78 disable").disable();
}

// Checkpoint +0x54 (the word isInCheckpointRange 0x346dac reads and converts with __aeabi_i2f).
int32_t RetailWorldSideMissionWorld::checkpointRadius(RetailSideMissionObject value) {
    auto *checkpoint = dynamic_cast<RetailCheckpointObject *>(&object(value, "Checkpoint +0x54"));
    if (!checkpoint)
        throw RetailSideMissionError("Checkpoint +0x54 on a LevelObject that is not a native Checkpoint.");
    return checkpoint->radius();
}

// s_gom vt+0xc: GameObjectManager::RemoveAndDestroy 0x315f05.
void RetailWorldSideMissionWorld::removeAndDestroy(RetailSideMissionObject value) {
    auto &level = object(value, "GameObjectManager::RemoveAndDestroy 0x315f05");
    lists("GameObjectManager::RemoveAndDestroy 0x315f05").removeAndDestroy(&level);
}

// s_gom vt+0x8: GameObjectManager::Remove 0x314f15.
void RetailWorldSideMissionWorld::removeObject(RetailSideMissionObject value) {
    auto &level = object(value, "GameObjectManager::Remove 0x314f15");
    lists("GameObjectManager::Remove 0x314f15").remove(level);
}

// GameObjectManager::Add 0x31502d.
void RetailWorldSideMissionWorld::addObject(RetailSideMissionObject value, int32_t list) {
    auto &level = object(value, "GameObjectManager::Add 0x31502d");
    lists("GameObjectManager::Add 0x31502d").add(level, list);
}

// GameObjectManager::spawnNPC(int, int, vector3d, u16, u16) 0x316385.
RetailSideMissionObject RetailWorldSideMissionWorld::spawnNpc(int32_t metatype, int32_t behavior,
                                                              const RetailSideMissionVector &position, uint16_t region,
                                                              uint16_t surface) {
    auto &manager = gom("GameObjectManager::spawnNPC 0x316385");
    return handle(&retailGameObjectManagerSpawnNpcAt(manager, o.random, o.physics, o.tables(), metatype, behavior,
                                                     position, region, surface));
}

// LevelObject +4 (ldr [obj, #4]).
uint32_t RetailWorldSideMissionWorld::objectFlags(RetailSideMissionObject value) {
    return object(value, "LevelObject +4").flags();
}

// LevelObject +4 store (str [obj, #4], SideMission::addNPC 0x346f42 / SideMission::stop 0x346ffc):
// RetailLevelObject::storeFlags4, the faithful +4 word store of any kind (RetailNpc::storeFlags4 writes
// the same word through RetailLevelObject::setFlags).
void RetailWorldSideMissionWorld::setObjectFlags(RetailSideMissionObject value, uint32_t flags) {
    object(value, "LevelObject +4 store").storeFlags4(flags);
}

// ---------------------------------------------------------------- the passenger NPC
// vt+0xa0: Character::setAnimation(int, float, bool, bool, bool) 0x2f1d91.
void RetailWorldSideMissionWorld::setAnimation(RetailSideMissionObject value, int32_t animation, float speed, bool loop,
                                               bool a, bool b) {
    character(value, "Character::setAnimation 0x2f1d91").setAnimation(animation, speed, loop, a, b);
}

// Character::isCurrentAnimation 0x2f156d.
bool RetailWorldSideMissionWorld::isCurrentAnimation(RetailSideMissionObject value, int32_t animation) {
    return character(value, "Character::isCurrentAnimation 0x2f156d").isCurrentAnimation(animation);
}

// vt+0xa8: NPC::die 0x2ff01d (RetailNpc::die forwards to its K17 host).
void RetailWorldSideMissionWorld::die(RetailSideMissionObject value, bool flag) {
    character(value, "NPC::die 0x2ff01d").die(flag);
}

// Character::goToIdle 0x2f1cfd.
void RetailWorldSideMissionWorld::goToIdle(RetailSideMissionObject value) {
    character(value, "Character::goToIdle 0x2f1cfd").goToIdle();
}

// AIManager::getInstance 0x2dbae9 ->removeAI(NPC*) 0x3407e5 over the NPC's AI view (K21).
void RetailWorldSideMissionWorld::removeAi(RetailSideMissionObject value) {
    auto &level = npc(value, "AIManager::removeAI 0x3407e5");
    auto &manager = o.ai.manager();
    manager.removeAI(o.ai.npc(level));
}

// AIManager::getInstance 0x2dbae9 ->addAI(NPC*, StateID) 0x340455.
void RetailWorldSideMissionWorld::addAi(RetailSideMissionObject value, int32_t state) {
    auto &level = npc(value, "AIManager::addAI 0x340455");
    auto &manager = o.ai.manager();
    manager.addAI(o.ai.npc(level), static_cast<std::uint32_t>(state));
}

// Character::turnToward(const vector3d&) 0x2f3e99.
void RetailWorldSideMissionWorld::turnToward(RetailSideMissionObject value, const RetailSideMissionVector &point) {
    character(value, "Character::turnToward 0x2f3e99").turnToward(point);
}

// Character::show 0x2f4659 (K17).
void RetailWorldSideMissionWorld::show(RetailSideMissionObject value) {
    o.characters.show(npc(value, "Character::show 0x2f4659"));
}

// Character::hide 0x2f31bd.
void RetailWorldSideMissionWorld::hide(RetailSideMissionObject value) {
    character(value, "Character::hide 0x2f31bd").hide();
}

// Character::resetCollisions 0x2f3091.
void RetailWorldSideMissionWorld::resetCollisions(RetailSideMissionObject value) {
    character(value, "Character::resetCollisions 0x2f3091").resetCollisions();
}

// Character::removeCollisions 0x2f2b69.
void RetailWorldSideMissionWorld::removeCollisions(RetailSideMissionObject value) {
    character(value, "Character::removeCollisions 0x2f2b69").removeCollisions();
}

// vt+0xe0: NPC::goToVehicle(Vehicle*, bool, bool, bool, bool) 0x2fe169 over the Vehicle's K20 view
// (NULL stays NULL).
void RetailWorldSideMissionWorld::goToVehicle(RetailSideMissionObject value, RetailSideMissionObject target, bool a,
                                              bool b, bool c, bool d) {
    auto &passenger = npc(value, "NPC::goToVehicle 0x2fe169");
    std::shared_ptr<RetailNpcVehicle> seat;
    if (target)
        seat = o.npcVehicles.npcVehicle(vehicle(target, "NPC::goToVehicle 0x2fe169"));
    passenger.goToVehicle(seat, a, b, c, d);
}

// Character::getOutOfVehicle 0x2f4ead (K17).
void RetailWorldSideMissionWorld::getOutOfVehicle(RetailSideMissionObject value, bool a, bool b) {
    o.npcHost.getOutOfVehicle(npc(value, "Character::getOutOfVehicle 0x2f4ead"), a, b);
}
