#pragma once

// OG-222 (HOST_INVENTORY.md cluster K35, wave D): the K35 part of the RetailScriptHost facade, the Script VM
// (retail_script_vm.h) callees on Characters, NPCs and the AIManager. K33 owns the RetailScriptHost facade;
// it links only once the K34..K38 parts exist, so this file holds the K35 part as a plain class whose 26
// methods have the K35 RetailScriptHost override names and signatures (the OG-220 K33 pattern), each the
// original call over its native owner. The production RetailScriptHost is still the hook-based
// RetailMissionScriptHost (retail_mission.cpp): it is the consolidation target this part replaces.
//
// RetailScriptObject is the original LevelObject*: the address of the RetailLevelObject base of a native
// level object (RetailWorldScriptGame::handle). Zero is NULL; every method that dereferences it throws on
// NULL (the original NULL dereference). A call the original makes through the vtable is dispatched on the
// native dynamic type exactly as the slot resolves (vtables Character 0x4aa038, NPC 0x4aad88, PlayerTest +4
// 0x4aaf6c). A direct call or field access on an object of the wrong class (the original reads or writes
// another class's memory) throws. Each method, its original and its native owner:
//
//   vehicle             vt+0xbc getVehicle: Character::getVehicle 0x2f1459 (+188; NPC) / PlayerTest::getVehicle
//                       0x301231 (thunk 0x30121c): the K21 RetailWorldAiDetect::objectVehicle (RetailCharacter::
//                       getVehicle, then the seat's Vehicle by the K20 RetailSpawnSeatVehicles; OG-260: this part
//                       no longer repeats that lookup)
//   setTurnDirection    Character::setTurnDirection 0x2f2119 (+272..+280 = direction): movementState().
//                       turnDirection
//   startTurn           Character::startTurn 0x2f1781: RetailCharacter::startTurn
//   initInVehicle       Character::initInVehicle(Vehicle*) 0x2f48b1: RetailCharacter::initInVehicle over the
//                       Vehicle's K20 seat (RetailWorldAiSeats::npcVehicle); a NULL Vehicle throws (the original
//                       dereferences +188 after setVehicle(NULL))
//   goToVehicle         vt+0xe0: NPC::goToVehicle 0x2fe169 (RetailNpc::goToVehicle over the K20 seat); the
//                       Character / PlayerTest slot, Character::goToVehicle 0x2f2ed9, on the Player (OG-276):
//                       retailPlayerGoToVehicle below; any other Character throws
//   getOutOfVehicle     Character::getOutOfVehicle 0x2f4ead: the K17 / K20 owner of an NPC's
//                       (RetailWorldAiCharacterCallees::getOutOfVehicle); on the Player (OG-276) a NULL +188
//                       returns (the original's first test), else it throws: the original never runs the body
//                       with the Player (OG-368: opcode 39 ActorGetOut sends the Player to PlayerTest::stopDriving
//                       and the other callers pass NPCs); any other Character throws
//   setFollowTarget     Character +264 store (opcodes 32 / 33): RetailCharacter::setFollowTarget
//   setHealth           Character +220 store: RetailCharacter::setHealth
//   setTarget           vt+0xdc: NPC::SetTarget 0x3009d1 (RetailNpc::setTarget), else Character::SetTarget
//                       0x2f147d (the +260 raw store; PlayerTest does not override the slot)
//   setNpcFlags         NPC +356 store: RetailNpc::flags356Word
//   npcFaction          NPC +424: RetailNpc::faction424 (unwritten before Load: throws)
//   setNpcFaction       NPC +424 store (opcodes 44 / 45, 0x33ac94 / 0x33acc0): RetailNpc::setFaction424
//   npcCategory         NPC +428: RetailNpc::npcCategory428 (unwritten before Load: throws)
//   setNpcSearchOrigin  NPC +360..+368 store: RetailNpc::setSearchOrigin
//   setNpcChaseVehicle  NPC +320 store (opcode 37): RetailNpc::setAvoidVehicle over the K20 seat
//   npcSetWeapon        NPC::SetWeapon 0x2fda11: RetailNpc::setWeapon
//   npcEquipWeapon      NPC::equipWeapon 0x2fe269: retailNpcEquipWeapon through the NPC's K21 AI view
//                       (RetailAiNpcBinding::equipWeapon, the K17 combat context)
//   npcSetPath          NPC::setPathToFollow(const Path*) 0x2fd539: RetailNpc::setPathToFollow over the Path's
//                       RetailNpcPath (RetailPath::waypoints; a Path no Load filled throws)
//   npcPath             NPC::getPathToFollow 0x2fd4f9 (+440): pathState().pathToFollow, as the RetailPath of
//                       the GameObjectManager that owns that RetailNpcPath
//   npcWaypoint         NPC::getCurrentWaypoint 0x2fd509 (+444): pathState().currentWaypoint
//   npcLoopPath         NPC::loopPathToFollow 0x2fd511 (+356 bit 0x200000): RetailNpc::loopPathToFollow
//   npcAttackTarget     NPC::attackTarget(LevelObject*) 0x2fe339: retailNpcAttackTarget through the NPC's K21 AI
//                       view (RetailAiNpcBinding::attackTarget)
//   aiAddNpc / aiAddVehicle / aiRemoveNpc / aiRemoveVehicle
//                       AIManager::addAI(NPC*) 0x340455 / addAI(Vehicle*) 0x340305 / removeAI(NPC*) 0x3407e5 /
//                       removeAI(Vehicle*) 0x340671 on AIManager::getInstance 0x2dbae9: RetailAiManager over
//                       the object's K21 AI view (RetailWorldAi::manager / npcView / vehicleView). removeAI
//                       never dereferences its argument (it deletes the first controller whose +8 target is that
//                       pointer): NULL or an object no controller targets removes nothing, as in the original

#include "retail_script_vm.h"

#include <cstdint>
#include <memory>

class RetailAiManager;
class RetailAiNpcBinding;
class RetailAiVehicle;
class RetailCharacter;
class RetailGameObjectManagerLists;
class RetailLevelObject;
class RetailNpc;
class RetailNpcVehicle;
class RetailPlayerObject;
class RetailVehicle;
class RetailWorldAi;

// Character::goToVehicle(Vehicle*, bool left, bool run, bool, bool) 0x2f2ed9 over the Player (OG-276; since OG-362
// the shared retailCharacterGoToVehicle body of retail_character_vehicle.h over Player rows): vt+0xb8
// setVehicle(seat) (PlayerTest::setVehicle 0x301f01), the direct +188 re-read (NULL throws: the original NULL
// dereference), door = (left ? +316 : +320) vt+0xb8 absolute position, right = Vehicle vt+0x38 GetRight (negated
// when !left), target = right * 75 + door per axis, then vt+0xd4 runToLocation when run, else vt+0xd0
// walkToLocation. The fourth and fifth bools are unread.
void retailPlayerGoToVehicle(RetailPlayerObject &, const std::shared_ptr<RetailNpcVehicle> &seat, bool left,
                             bool run);

// The world owners of the K35 callees, read at every call (the originals are singletons and globals).
class RetailScriptNpcsOwners {
  public:
    virtual ~RetailScriptNpcsOwners() = default;
    // AIManager::getInstance 0x2dbae9 (built by the first call).
    virtual RetailAiManager &aiManager() = 0;
    // The AI views of an NPC / a Vehicle (the AIManager's controller targets, NPC::attackTarget /
    // equipWeapon's RetailAiNpcCore).
    virtual RetailAiNpcBinding &npcAi(RetailNpc &) = 0;
    virtual RetailAiVehicle &vehicleAi(RetailVehicle &) = 0;
    // Character vt+0xbc getVehicle as a LevelObject (K21 RetailWorldAiDetect::objectVehicle over the K20 seat;
    // NULL without a vehicle), and (K20) a Vehicle as a Character's / NPC's seat.
    virtual RetailLevelObject *objectVehicle(RetailCharacter &) = 0;
    virtual std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) = 0;
    // Character::getOutOfVehicle 0x2f4ead on an NPC (K17 / K20).
    virtual void getOutOfVehicle(RetailNpc &, bool a, bool b) = 0;
    // GameObjectManager::s_gom's lists (NULL before GameObjectManager::Setup).
    virtual RetailGameObjectManagerLists *gameObjectLists() = 0;
};

// The production owners over the K21 RetailWorldAi (OG-209): its AIManager and AI views, and its K17 / K20
// dependencies (RetailWorldAiDependencies: characters, npcVehicles, seats) and GameObjectManager.
class RetailWorldAiScriptNpcsOwners final : public RetailScriptNpcsOwners {
  public:
    explicit RetailWorldAiScriptNpcsOwners(RetailWorldAi &owner) : ai(owner) {}
    RetailAiManager &aiManager() override;
    RetailAiNpcBinding &npcAi(RetailNpc &) override;
    RetailAiVehicle &vehicleAi(RetailVehicle &) override;
    RetailLevelObject *objectVehicle(RetailCharacter &) override;
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) override;
    void getOutOfVehicle(RetailNpc &, bool a, bool b) override;
    RetailGameObjectManagerLists *gameObjectLists() override;

  private:
    RetailWorldAi &ai;
};

class RetailWorldScriptNpcs {
  public:
    explicit RetailWorldScriptNpcs(RetailScriptNpcsOwners &owners) : o(owners) {}
    RetailWorldScriptNpcs(const RetailWorldScriptNpcs &) = delete;
    RetailWorldScriptNpcs &operator=(const RetailWorldScriptNpcs &) = delete;

    // ---- Character
    RetailScriptObject vehicle(RetailScriptObject character);
    void setTurnDirection(RetailScriptObject character, const RetailScriptVec3 &direction);
    void startTurn(RetailScriptObject character, float speed);
    void initInVehicle(RetailScriptObject character, RetailScriptObject vehicle);
    void goToVehicle(RetailScriptObject character, RetailScriptObject vehicle, bool a, bool b, bool c, bool d);
    void getOutOfVehicle(RetailScriptObject character, bool a, bool b);
    void setFollowTarget(RetailScriptObject character, RetailScriptObject target);
    void setHealth(RetailScriptObject character, std::int32_t health);
    void setTarget(RetailScriptObject character, RetailScriptObject target);
    // ---- NPC
    void setNpcFlags(RetailScriptObject npc, std::uint32_t flags);
    std::int32_t npcFaction(RetailScriptObject npc);
    void setNpcFaction(RetailScriptObject npc, std::int32_t faction);
    std::uint32_t npcCategory(RetailScriptObject npc);
    void setNpcSearchOrigin(RetailScriptObject npc, const RetailScriptVec3 &position);
    void setNpcChaseVehicle(RetailScriptObject npc, RetailScriptObject vehicle);
    void npcSetWeapon(RetailScriptObject npc, std::int32_t weapon);
    void npcEquipWeapon(RetailScriptObject npc, bool a, bool b);
    void npcSetPath(RetailScriptObject npc, RetailScriptObject path);
    RetailScriptObject npcPath(RetailScriptObject npc);
    std::int32_t npcWaypoint(RetailScriptObject npc);
    void npcLoopPath(RetailScriptObject npc, bool loop);
    void npcAttackTarget(RetailScriptObject npc, RetailScriptObject target);
    // ---- AI
    void aiAddNpc(RetailScriptObject npc, std::int32_t state);
    void aiAddVehicle(RetailScriptObject vehicle, std::int32_t state);
    void aiRemoveNpc(RetailScriptObject npc);
    void aiRemoveVehicle(RetailScriptObject vehicle);

  private:
    RetailCharacter &character(RetailScriptObject value, const char *callee);
    RetailNpc &npc(RetailScriptObject value, const char *callee);
    RetailVehicle &vehicleObject(RetailScriptObject value, const char *callee);
    // A Vehicle argument as the K20 seat (NULL stays NULL).
    std::shared_ptr<RetailNpcVehicle> seat(RetailScriptObject value, const char *callee);

    RetailScriptNpcsOwners &o;
};
