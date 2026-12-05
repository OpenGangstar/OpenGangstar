#pragma once

// OG-226 (HOST_INVENTORY.md cluster K39, wave D): the production RetailSideMissionHost of the OG-120 side
// missions (retail_side_mission.h). The host is split by cluster over ONE header (this one):
//
//   RetailWorldSideMissionWorld  K39, world_host_side_mission_world.cpp: the 35 world callees (Player /
//                                Vehicle / LevelObject reads, GameObjectManager, Checkpoint, the passenger
//                                NPC). Each override is `final`.
//   K40 part                     world_host_side_mission_ui.cpp: the 31 ScriptManager / HUD / menu /
//                                StateMachine / AchievementManager / lrand48 callees (the methods left pure
//                                here). K40 derives the production RetailWorldSideMissionHost from
//                                RetailWorldSideMissionWorld (declared in this header when K40 lands) and
//                                implements only those; the session composes that final class.
//
// RetailSideMissionObject is the original LevelObject*: the address of the GameObjectManager-owned
// RetailLevelObject (0 is NULL), as K28's RetailScriptObject (world_host_script_game.h). A handle is
// resolved by `object()`: NULL throws (every K39 callee dereferences it). List membership is not
// required: SideMission::stop 0x346fd1 Removes the passenger and then Adds it to list 0, and
// CreateGameObjectFromMetatype's Checkpoint is never Added. Handles come only from this host (createGameObject,
// spawnNpc, gameObjects, playerVehicle); a handle of a destroyed object is the original's dangling pointer.
//
// Each K39 method and its native owner:
//
//   playerVehicle      GetPlayer() vt+0x1c = PlayerTest::getVehicle 0x301231 (SideMission::update
//                      0x34726c, TaxiSideMission::pickUp 0x347fc2; HOST_INVENTORY's Character::getVehicle
//                      0x2f1459 is the base body it overrides): RetailPlayerObject::getVehicle, whose seat
//                      view is the K20 Vehicle (RetailSpawnSeatVehicles::vehicle)
//   position           vt+0x30 GetPosition (LevelObject::GetPosition 0x31684d, NPC 0x2fd70d): getPosition
//   metatype           LevelObject::GetMetatype 0x316a51: RetailLevelObject::metatype
//   immobilized        Vehicle +1006: RetailVehicle::state().immobilized
//   immobilize         Vehicle::immobilize 0x30a231: RetailVehicle::immobilize (OG-252)
//   mobilize           Vehicle::mobilize 0x30a3e5: RetailVehicle::mobilize (OG-252)
//   stopVehicle        Vehicle vt+0x70 = Vehicle::Stop 0x309ead: RetailVehicle::stop
//   addCash            PlayerTest::addCash 0x301389: the K30 RetailWorldMissionHost::addCash (the same
//                      original; CHudManager +0xb4 Reward and PlayerTest +0x1a0 / +0x1a4)
//   gameObjects        GameObjectManager::GetFirst(list) 0x314ff5 and LevelObject +0xc:
//                      RetailGameObjectManagerLists::first / next
//   objectType         LevelObject::s_type[LevelObject +0x24]: RetailLevelObjectTables::category
//   createGameObject   GameObjectManager::CreateGameObjectFromMetatype 0x315969:
//                      RetailGameObjectManager::createGameObjectFromMetatype
//   randomDestination  PhysicAttributes::GetRandomDestination 0x31aa5d (static): the public
//                      RetailRandomPosition::randomDestination (OG-253) of the world's navigation query
//                      (the owners' randomDestinations, over the same lrand48 stream as `random`)
//   setPosition        vt+0x40 SetPosition (Checkpoint 0x2f7539): RetailLevelObject::setPosition
//   enable / disable   vt+0x74 / vt+0x78 (Checkpoint::enable 0x2f7569, LevelObject::disable 0x316e81):
//                      RetailLevelObject::enable / disable
//   checkpointRadius   Checkpoint +0x54 (the int isInCheckpointRange 0x346dac converts):
//                      RetailCheckpointObject::radius
//   removeAndDestroy   s_gom vt+0xc = GameObjectManager::RemoveAndDestroy 0x315f05:
//                      RetailGameObjectManagerLists::removeAndDestroy
//   removeObject       s_gom vt+0x8 = GameObjectManager::Remove 0x314f15: RetailGameObjectManagerLists::remove
//   addObject          GameObjectManager::Add 0x31502d: RetailGameObjectManagerLists::add
//   spawnNpc           GameObjectManager::spawnNPC(int, int, vector3d, u16, u16) 0x316385, ported here
//                      (retailGameObjectManagerSpawnNpcAt) over K21's spawnNPC(int, int, int) 0x316215 and
//                      the K09 PhysicAttributes::Init 0x3200f9 / GetHeight 0x31ff49 (RetailSpawnPhysicCallees)
//   objectFlags        LevelObject +4 (ldr [obj, #4]): RetailLevelObject::flags
//   setObjectFlags     LevelObject +4 store (str [obj, #4], SideMission::stop 0x346ffc / addNPC 0x346f42):
//                      RetailLevelObject::storeFlags4 (any kind; the NPC's storeFlags4 writes the same word)
//   setAnimation       vt+0xa0 Character::setAnimation 0x2f1d91: RetailCharacter::setAnimation
//   isCurrentAnimation Character::isCurrentAnimation 0x2f156d: RetailCharacter::isCurrentAnimation
//   die                vt+0xa8 (NPC::die 0x2ff01d): RetailCharacter::die (RetailNpc forwards to K17)
//   goToIdle           Character::goToIdle 0x2f1cfd: RetailCharacter::goToIdle
//   removeAi / addAi   AIManager::getInstance()->removeAI(NPC*) 0x3407e5 / addAI(NPC*, state) 0x340455:
//                      the K21 RetailAiManager over the NPC's AI view (RetailSpawnAiBindings)
//   turnToward         Character::turnToward 0x2f3e99: RetailCharacter::turnToward
//   show               Character::show 0x2f4659: the K17 RetailWorldAiCharacterCallees::show
//   hide               Character::hide 0x2f31bd: RetailCharacter::hide
//   resetCollisions    Character::resetCollisions 0x2f3091: RetailCharacter::resetCollisions
//   removeCollisions   Character::removeCollisions 0x2f2b69: RetailCharacter::removeCollisions
//   goToVehicle        vt+0xe0 NPC::goToVehicle 0x2fe169: RetailNpc::goToVehicle over the Vehicle's K20
//                      RetailNpcVehicle (RetailWorldAiSeats::npcVehicle)
//   getOutOfVehicle    Character::getOutOfVehicle 0x2f4ead: the K17 RetailNpcHost::getOutOfVehicle

#include "retail_side_mission.h"

#include <cstdint>
#include <functional>

class RetailCharacter;
class RetailGameObjectManager;
class RetailGameObjectManagerLists;
class RetailLevelObject;
class RetailMissionHost;
class RetailNpc;
class RetailNpcHost;
class RetailPlayerObject;
class RetailRandomPosition;
class RetailRandomPositionSource;
class RetailSpawnAiBindings;
class RetailSpawnPhysicCallees;
class RetailSpawnSeatVehicles;
class RetailVehicle;
class RetailWorldAiCharacterCallees;
class RetailWorldAiSeats;
struct RetailLevelObjectTables;

// ---------------------------------------------------------------- ported callee
// GameObjectManager::spawnNPC(int metatype, int behavior, vector3d position, u16 region, u16 surface)
// 0x316385: npc = spawnNPC(metatype, behavior, -1) 0x316215 (K21 retailGameObjectManagerSpawnNpc);
// npc vt+0x18 OnSpawn; vt+0x40 SetPosition(position); PhysicAttributes::Init(npc +0x18, region, surface,
// npc vt+0x30 GetPosition()) 0x3200f9; position.z = PhysicAttributes::GetHeight(npc +0x18, position, 0,
// false) 0x31ff49; vt+0x40 SetPosition(position); AddGameObjectOfType(s_type[npc +0x24]) 0x314eed.
// Returns npc.
RetailLevelObject &retailGameObjectManagerSpawnNpcAt(RetailGameObjectManager &, RetailRandomPositionSource &,
                                                     RetailSpawnPhysicCallees &, const RetailLevelObjectTables &,
                                                     std::int32_t metatype, std::int32_t behavior,
                                                     RetailSideMissionVector position, std::uint16_t region,
                                                     std::uint16_t surface);
// The statements of 0x316385 after its spawnNPC(metatype, behavior, -1) call, on the spawned object.
RetailLevelObject &retailGameObjectManagerPlaceSpawnedNpc(RetailLevelObject &npc, RetailGameObjectManagerLists &,
                                                          RetailSpawnPhysicCallees &, const RetailLevelObjectTables &,
                                                          RetailSideMissionVector position, std::uint16_t region,
                                                          std::uint16_t surface);

// ---------------------------------------------------------------- owners
// The world owners K39 reads, resolved at each call (the original's GS3DStuff / GameObjectManager statics
// and singletons), and the other clusters' callees (constructor dependencies, never defaults).
struct RetailWorldSideMissionWorldOwners {
    std::function<RetailGameObjectManager *()> gom;    // GameObjectManager::s_gom (NULL before load step 2)
    // The three lists of that s_gom (RetailGameObjectManager::lists; NULL with it).
    std::function<RetailGameObjectManagerLists *()> lists;
    std::function<RetailLevelObjectTables &()> tables; // LevelObject::s_type
    std::function<RetailPlayerObject *()> player;      // PlayerTest::GetPlayer 0x300dc9 (NULL before step 9)
    RetailRandomPositionSource &random;                // lrand48: spawnNPC 0x316215's draws
    // PhysicAttributes::GetRandomDestination 0x31aa5d: the world's RetailRandomPosition (production:
    // RetailWorldAi::randomPosition, which throws before GS3DStuff::load step 6 built the terrain).
    std::function<RetailRandomPosition &()> randomDestinations;
    RetailSpawnSeatVehicles &seats;                    // K20: the Vehicle behind the Player's seat
    RetailWorldAiSeats &npcVehicles;                   // K20: a Vehicle as NPC::goToVehicle's RetailNpcVehicle
    RetailSpawnPhysicCallees &physics;                 // K09: PhysicAttributes::Init / GetHeight
    RetailSpawnAiBindings &ai;                         // K21: AIManager::getInstance and the NPC AI views
    RetailWorldAiCharacterCallees &characters;         // K17: Character::show 0x2f4659
    RetailNpcHost &npcHost;                            // K17: Character::getOutOfVehicle 0x2f4ead
    RetailMissionHost &mission;                        // K30: PlayerTest::addCash 0x301389
};

// ---------------------------------------------------------------- the K39 part
class RetailWorldSideMissionWorld : public RetailSideMissionHost {
  public:
    explicit RetailWorldSideMissionWorld(const RetailWorldSideMissionWorldOwners &owners) : o(owners) {}
    RetailWorldSideMissionWorld(const RetailWorldSideMissionWorld &) = delete;
    RetailWorldSideMissionWorld &operator=(const RetailWorldSideMissionWorld &) = delete;

    // ---- player, vehicles and level objects
    RetailSideMissionObject playerVehicle() final;
    RetailSideMissionVector position(RetailSideMissionObject object) final;
    int32_t metatype(RetailSideMissionObject object) final;
    bool immobilized(RetailSideMissionObject vehicle) final;
    void immobilize(RetailSideMissionObject vehicle) final;
    void mobilize(RetailSideMissionObject vehicle) final;
    void stopVehicle(RetailSideMissionObject vehicle) final;
    void addCash(int32_t amount, int32_t duration) final;
    // ---- GameObjectManager and checkpoints
    std::vector<RetailSideMissionObject> gameObjects(int32_t list) final;
    int32_t objectType(RetailSideMissionObject object) final;
    RetailSideMissionObject createGameObject(int32_t metatype) final;
    RetailSideMissionVector randomDestination(uint16_t material, uint16_t &surface, const RetailSideMissionVector &origin,
                                              float minimum, float maximum) final;
    void setPosition(RetailSideMissionObject object, const RetailSideMissionVector &position) final;
    void enable(RetailSideMissionObject checkpoint) final;
    void disable(RetailSideMissionObject checkpoint) final;
    int32_t checkpointRadius(RetailSideMissionObject checkpoint) final;
    void removeAndDestroy(RetailSideMissionObject object) final;
    void removeObject(RetailSideMissionObject object) final;
    void addObject(RetailSideMissionObject object, int32_t list) final;
    RetailSideMissionObject spawnNpc(int32_t metatype, int32_t behavior, const RetailSideMissionVector &position,
                                     uint16_t region, uint16_t surface) final;
    uint32_t objectFlags(RetailSideMissionObject object) final;
    void setObjectFlags(RetailSideMissionObject object, uint32_t flags) final;
    // ---- the passenger NPC
    void setAnimation(RetailSideMissionObject npc, int32_t animation, float speed, bool loop, bool a, bool b) final;
    bool isCurrentAnimation(RetailSideMissionObject npc, int32_t animation) final;
    void die(RetailSideMissionObject npc, bool flag) final;
    void goToIdle(RetailSideMissionObject npc) final;
    void removeAi(RetailSideMissionObject npc) final;
    void addAi(RetailSideMissionObject npc, int32_t state) final;
    void turnToward(RetailSideMissionObject npc, const RetailSideMissionVector &point) final;
    void show(RetailSideMissionObject npc) final;
    void hide(RetailSideMissionObject npc) final;
    void resetCollisions(RetailSideMissionObject npc) final;
    void removeCollisions(RetailSideMissionObject npc) final;
    void goToVehicle(RetailSideMissionObject npc, RetailSideMissionObject vehicle, bool a, bool b, bool c, bool d) final;
    void getOutOfVehicle(RetailSideMissionObject npc, bool a, bool b) final;

    // The RetailSideMissionObject of a LevelObject (its address; NULL is 0).
    static RetailSideMissionObject handle(const RetailLevelObject *object);
    // The LevelObject a handle designates (see the header comment); `callee` names the original reader.
    RetailLevelObject &object(RetailSideMissionObject value, const char *callee) const;

  protected:
    const RetailWorldSideMissionWorldOwners &owners() const { return o; }

  private:
    RetailGameObjectManager &gom(const char *callee) const;
    RetailGameObjectManagerLists &lists(const char *callee) const;
    RetailPlayerObject &player(const char *callee) const;
    RetailVehicle &vehicle(RetailSideMissionObject value, const char *callee) const;
    RetailCharacter &character(RetailSideMissionObject value, const char *callee) const;
    RetailNpc &npc(RetailSideMissionObject value, const char *callee) const;

    RetailWorldSideMissionWorldOwners o;
};
