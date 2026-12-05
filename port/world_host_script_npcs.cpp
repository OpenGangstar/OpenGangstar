#include "world_host_script_npcs.h"

#include "retail_ai.h"
#include "retail_character.h"
#include "retail_character_vehicle.h"
#include "retail_game_object_list.h"
#include "retail_game_object_manager.h"
#include "retail_level_object.h"
#include "retail_level_object_kinds.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_vehicle.h"
#include "world_host_ai.h"
#include "world_host_script_game.h"

#include <stdexcept>
#include <string>

// ---------------------------------------------------------------- the K21 owners
RetailAiManager &RetailWorldAiScriptNpcsOwners::aiManager() { return ai.manager(); }
RetailAiNpcBinding &RetailWorldAiScriptNpcsOwners::npcAi(RetailNpc &npc) { return ai.npcView(npc); }
RetailAiVehicle &RetailWorldAiScriptNpcsOwners::vehicleAi(RetailVehicle &vehicle) { return ai.vehicleView(vehicle); }
RetailLevelObject *RetailWorldAiScriptNpcsOwners::objectVehicle(RetailCharacter &character) {
    return ai.detect().objectVehicle(&character); // K21 vt+0xbc getVehicle over the K20 RetailSpawnSeatVehicles
}
std::shared_ptr<RetailNpcVehicle> RetailWorldAiScriptNpcsOwners::npcVehicle(RetailVehicle &vehicle) {
    return ai.owners().dependencies.npcVehicles.npcVehicle(vehicle); // K20 RetailWorldAiSeats
}
void RetailWorldAiScriptNpcsOwners::getOutOfVehicle(RetailNpc &npc, bool a, bool b) {
    ai.owners().dependencies.characters.getOutOfVehicle(npc, a, b); // K17 Character::getOutOfVehicle 0x2f4ead
}
RetailGameObjectManagerLists *RetailWorldAiScriptNpcsOwners::gameObjectLists() {
    auto *gom = ai.owners().gom();
    return gom ? &gom->lists() : nullptr;
}

// ---------------------------------------------------------------- helpers
namespace {
RetailScriptObject handle(const RetailLevelObject *object) { return RetailWorldScriptGame::handle(object); }

// The shared ownership of a GameObjectManager-owned LevelObject (the native stand-in for its raw pointer).
std::shared_ptr<RetailLevelObject> owned(RetailLevelObject &object, const char *callee) {
    auto live = object.weak_from_this().lock();
    if (!live)
        throw std::logic_error(std::string(callee) + ": the LevelObject is not shared-owned (no native identity to "
                                                     "store).");
    return live;
}
} // namespace

// ---------------------------------------------------------------- RetailWorldScriptNpcs
RetailCharacter &RetailWorldScriptNpcs::character(RetailScriptObject value, const char *callee) {
    auto *result = dynamic_cast<RetailCharacter *>(&RetailWorldScriptGame::levelObject(value, callee));
    if (!result)
        throw std::invalid_argument(std::string(callee) + " on a LevelObject that is not a Character.");
    return *result;
}

RetailNpc &RetailWorldScriptNpcs::npc(RetailScriptObject value, const char *callee) {
    auto *result = dynamic_cast<RetailNpc *>(&RetailWorldScriptGame::levelObject(value, callee));
    if (!result)
        throw std::invalid_argument(std::string(callee) + " on a LevelObject that is not an NPC.");
    return *result;
}

RetailVehicle &RetailWorldScriptNpcs::vehicleObject(RetailScriptObject value, const char *callee) {
    auto *result = dynamic_cast<RetailVehicle *>(&RetailWorldScriptGame::levelObject(value, callee));
    if (!result)
        throw std::invalid_argument(std::string(callee) + " with a LevelObject that is not a Vehicle.");
    return *result;
}

std::shared_ptr<RetailNpcVehicle> RetailWorldScriptNpcs::seat(RetailScriptObject value, const char *callee) {
    if (!value)
        return nullptr;
    auto result = o.npcVehicle(vehicleObject(value, callee));
    if (!result)
        throw std::logic_error(std::string(callee) + ": the Vehicle has no K20 seat view.");
    return result;
}

// ---- Character
RetailScriptObject RetailWorldScriptNpcs::vehicle(RetailScriptObject value) {
    // vt+0xbc: Character::getVehicle 0x2f1459 (ldr +188) for a Character / NPC, PlayerTest::getVehicle 0x301231
    // (+4 thunk 0x30121c) for the Player: the native virtual resolves the same override.
    return handle(o.objectVehicle(character(value, "Character vt+0xbc getVehicle")));
}

void RetailWorldScriptNpcs::setTurnDirection(RetailScriptObject value, const RetailScriptVec3 &direction) {
    // Character::setTurnDirection(vector3d) 0x2f2119: +272 / +276 / +280 = x / y / z.
    character(value, "Character::setTurnDirection 0x2f2119").movementState().turnDirection = {direction.x, direction.y,
                                                                                            direction.z};
}

void RetailWorldScriptNpcs::startTurn(RetailScriptObject value, float speed) {
    character(value, "Character::startTurn 0x2f1781").startTurn(speed);
}

void RetailWorldScriptNpcs::initInVehicle(RetailScriptObject value, RetailScriptObject vehicleValue) {
    auto &actor = character(value, "Character::initInVehicle 0x2f48b1");
    if (!vehicleValue)
        throw std::logic_error("Character::initInVehicle 0x2f48b1 with a NULL Vehicle: Vehicle::setDriver on the NULL "
                               "+188 (original NULL dereference).");
    actor.initInVehicle(seat(vehicleValue, "Character::initInVehicle 0x2f48b1"));
}

void RetailWorldScriptNpcs::goToVehicle(RetailScriptObject value, RetailScriptObject vehicleValue, bool a, bool b,
                                        bool c, bool d) {
    auto &actor = character(value, "Character vt+0xe0 goToVehicle");
    if (auto *npcObject = dynamic_cast<RetailNpc *>(&actor)) {
        npcObject->goToVehicle(seat(vehicleValue, "NPC::goToVehicle 0x2fe169"), a, b, c, d); // NPC 0x2fe169
        return;
    }
    // The Character and PlayerTest +4 vtables hold Character::goToVehicle 0x2f2ed9 in slot 0xe0 (OG-276).
    auto *playerObject = dynamic_cast<RetailPlayerObject *>(&actor);
    if (!playerObject)
        throw std::logic_error("Character::goToVehicle 0x2f2ed9 on a Character that is neither an NPC nor the "
                               "Player has no native owner.");
    retailPlayerGoToVehicle(*playerObject, seat(vehicleValue, "Character::goToVehicle 0x2f2ed9"), a, b);
}

void RetailWorldScriptNpcs::getOutOfVehicle(RetailScriptObject value, bool a, bool b) {
    auto &actor = character(value, "Character::getOutOfVehicle 0x2f4ead");
    if (auto *npcObject = dynamic_cast<RetailNpc *>(&actor)) {
        o.getOutOfVehicle(*npcObject, a, b);
        return;
    }
    auto *playerObject = dynamic_cast<RetailPlayerObject *>(&actor);
    if (!playerObject)
        throw std::logic_error("Character::getOutOfVehicle 0x2f4ead on a Character that is neither an NPC nor the "
                               "Player has no native owner.");
    // OG-276: the original's first statement, `if (+188 == NULL) return;`.
    if (!playerObject->vehicleField())
        return;
    // OG-368: the original never runs this body on the Player, so there is no Player
    // RetailCharacterVehicleTransition. The function is non-virtual and address-taken nowhere. Script opcode 39
    // ActorGetOut compares the actor with GetPlayer() + 4 first (0x33af16..0x33af24) and runs
    // PlayerTest::stopDriving for the Player (retail_script_vm.cpp case 39 never calls this row with it). The other
    // bl sites pass NPCs: NPC::Update 0x30099c, CopVehicleController::onEvent 0x341c00, VehicleController::
    // switchState 0x34272a / 0x3427d6 (its Vehicle +696 driver is used as an NPC*: +428 and AIManager::addAI(NPC*)
    // at 0x3427e6..0x342800; the K21 driverNpc owner refuses a Player driver) and TaxiSideMission::dropOff
    // 0x347f60. The Player becomes Vehicle +696 only in PlayerTest::updateCarInteraction case 5 (setDriver
    // 0x3042c8), after CControlManager::enterCar 0x304282 -> PlayerTest::startDriving -> Vehicle::startDriving has
    // raised EvVehicleDeactivated 21 (0x311180) for an AI vehicle (+344 0x800), which removes its controller; only
    // the scripted_vehicle table reaches state 11 (4 --23--> 11, from state 8), and the state-8 addAI sites
    // (opcode 37 0x33b01c, switchMoveAnimation 0x2f6a50 under `this == +696`) seat an NPC. Nothing is run before
    // the throw.
    throw std::logic_error("Character::getOutOfVehicle 0x2f4ead on the Player with a Vehicle has no native owner: "
                           "the original never calls it with the Player (Script::executeCommand opcode 39 0x33af0c "
                           "branches to PlayerTest::stopDriving for the Player; its other callers NPC::Update "
                           "0x30099c, CopVehicleController::onEvent 0x341c00, VehicleController::switchState "
                           "0x34272a / 0x3427d6 and TaxiSideMission::dropOff 0x347f60 pass NPCs).");
}

// Character::goToVehicle(Vehicle*, bool left, bool run, bool, bool) 0x2f2ed9 on the Player (OG-276): since OG-362
// the shared retail_character_vehicle.h body over these Player rows.
namespace {
class PlayerVehicleApproach final : public RetailCharacterVehicleApproach {
  public:
    PlayerVehicleApproach(RetailPlayerObject &p, const std::shared_ptr<RetailNpcVehicle> &s) : player(p), seat(s) {}
    void setVehicle() override { player.setVehicle(seat); } // vt+0xb8: PlayerTest::setVehicle 0x301f01
    Point doorAbsolutePosition(bool left) override {
        auto &vehicle = field();
        return vehicle.doorAbsolutePosition(left ? vehicle.leftDoor() : vehicle.rightDoor()); // door vt+0xb8
    }
    Point vehicleRight() override { return field().getRight(); } // Vehicle vt+0x38 GetRight
    void walkToLocation(const Point &p) override { player.walkToLocation(p); } // vt+0xd0: 0x301535
    void runToLocation(const Point &p) override { player.runToLocation(p); }   // vt+0xd4: 0x3014ed

  private:
    // The direct +188 re-read (not getVehicle); a NULL Vehicle is the original NULL dereference.
    RetailNpcVehicle &field() {
        auto value = player.vehicleField();
        if (!value)
            throw std::logic_error("Character::goToVehicle 0x2f2ed9: the +188 Vehicle is NULL after setVehicle "
                                   "(original NULL dereference of its door).");
        auto *vehicle = dynamic_cast<RetailNpcVehicle *>(value.get());
        if (!vehicle)
            throw std::logic_error("Character::goToVehicle 0x2f2ed9: the +188 Vehicle has no K20 door view.");
        return *vehicle;
    }

    RetailPlayerObject &player;
    const std::shared_ptr<RetailNpcVehicle> &seat;
};
} // namespace

void retailPlayerGoToVehicle(RetailPlayerObject &player, const std::shared_ptr<RetailNpcVehicle> &seat, bool left,
                             bool run) {
    PlayerVehicleApproach approach(player, seat);
    retailCharacterGoToVehicle(approach, left, run, false, false); // the two unread bools
}

void RetailWorldScriptNpcs::setFollowTarget(RetailScriptObject value, RetailScriptObject target) {
    // Opcode 32 ActorFollow 0x33b168 / 33 ActorStopFollow 0x33b152: `str target, [actor, #0x108]`.
    auto &actor = character(value, "Character +264 store");
    actor.setFollowTarget(
        target ? owned(RetailWorldScriptGame::levelObject(target, "Character +264 store"), "Character +264 store") : nullptr);
}

void RetailWorldScriptNpcs::setHealth(RetailScriptObject value, std::int32_t health) {
    character(value, "Character +220 store").setHealth(health);
}

void RetailWorldScriptNpcs::setTarget(RetailScriptObject value, RetailScriptObject target) {
    // vt+0xdc: NPC::SetTarget 0x3009d1 (RetailNpc::setTarget), else Character::SetTarget 0x2f147d (+260).
    auto &actor = character(value, "Character vt+0xdc SetTarget");
    std::shared_ptr<RetailTargetEntity> entity;
    if (target)
        entity = owned(RetailWorldScriptGame::levelObject(target, "Character vt+0xdc SetTarget"),
                       "Character vt+0xdc SetTarget");
    actor.setTarget(entity);
}

// ---- NPC
void RetailWorldScriptNpcs::setNpcFlags(RetailScriptObject value, std::uint32_t flags) {
    npc(value, "NPC +356 store").flags356Word() = flags;
}

std::int32_t RetailWorldScriptNpcs::npcFaction(RetailScriptObject value) {
    const auto faction = npc(value, "NPC +424").faction424();
    if (!faction)
        throw std::logic_error("NPC +424 (faction) read before NPC::Load wrote it (unwritten by the ctor).");
    return *faction;
}

void RetailWorldScriptNpcs::setNpcFaction(RetailScriptObject value, std::int32_t faction) {
    // Opcodes 44 / 45: `str #2, [npc, #0x1a8]` 0x33ac94 / `str #1, [npc, #0x1a8]` 0x33acc0.
    npc(value, "NPC +424 store").setFaction424(faction);
}

std::uint32_t RetailWorldScriptNpcs::npcCategory(RetailScriptObject value) {
    return static_cast<std::uint32_t>(npc(value, "NPC +428").npcCategory428());
}

void RetailWorldScriptNpcs::setNpcSearchOrigin(RetailScriptObject value, const RetailScriptVec3 &position) {
    npc(value, "NPC +360 store").setSearchOrigin({position.x, position.y, position.z});
}

void RetailWorldScriptNpcs::setNpcChaseVehicle(RetailScriptObject value, RetailScriptObject vehicleValue) {
    // Opcode 37 VehicleChasePlayer 0x33afda: `str car, [npc, #0x140]` after Character::initInVehicle.
    auto &actor = npc(value, "NPC +320 store");
    actor.setAvoidVehicle(seat(vehicleValue, "NPC +320 store"));
}

void RetailWorldScriptNpcs::npcSetWeapon(RetailScriptObject value, std::int32_t weapon) {
    npc(value, "NPC::SetWeapon 0x2fda11").setWeapon(weapon);
}

void RetailWorldScriptNpcs::npcEquipWeapon(RetailScriptObject value, bool a, bool b) {
    o.npcAi(npc(value, "NPC::equipWeapon 0x2fe269")).equipWeapon(a, b); // retailNpcEquipWeapon
}

void RetailWorldScriptNpcs::npcSetPath(RetailScriptObject value, RetailScriptObject pathValue) {
    auto &actor = npc(value, "NPC::setPathToFollow 0x2fd539");
    const RetailNpcPath *points = nullptr;
    if (pathValue) {
        auto *path =
            dynamic_cast<RetailPath *>(&RetailWorldScriptGame::levelObject(pathValue, "NPC::setPathToFollow 0x2fd539"));
        if (!path)
            throw std::invalid_argument("NPC::setPathToFollow 0x2fd539 with a LevelObject that is not a Path.");
        points = path->waypoints();
        if (!points)
            throw std::logic_error("NPC::setPathToFollow 0x2fd539 with a Path that no Path::Load filled (its +0x70 / "
                                   "+0x74 are unwritten).");
    }
    // +444 = -1, +440 = path, loopPathToFollow(false).
    actor.setPathToFollow(points);
}

RetailScriptObject RetailWorldScriptNpcs::npcPath(RetailScriptObject value) {
    // NPC::getPathToFollow 0x2fd4f9: ldr +440 (the Path set by setPathToFollow). Natively the NPC holds the Path's
    // RetailNpcPath; its Path is the one GameObjectManager-owned RetailPath that owns it.
    const auto *points = npc(value, "NPC::getPathToFollow 0x2fd4f9").pathState().pathToFollow;
    if (!points)
        return 0;
    auto *lists = o.gameObjectLists();
    if (!lists)
        throw std::logic_error("NPC::getPathToFollow 0x2fd4f9: the NPC's Path has no GameObjectManager (before "
                               "GameObjectManager::Setup).");
    for (std::int32_t selector = 0; selector < 3; ++selector)
        for (auto *entry = lists->first(selector); entry; entry = entry->next())
            if (auto *path = dynamic_cast<RetailPath *>(entry); path && path->waypoints() == points)
                return handle(path);
    throw std::logic_error("NPC::getPathToFollow 0x2fd4f9: the NPC's path is not a Path of the GameObjectManager.");
}

std::int32_t RetailWorldScriptNpcs::npcWaypoint(RetailScriptObject value) {
    return npc(value, "NPC::getCurrentWaypoint 0x2fd509").pathState().currentWaypoint; // ldr +444
}

void RetailWorldScriptNpcs::npcLoopPath(RetailScriptObject value, bool loop) {
    npc(value, "NPC::loopPathToFollow 0x2fd511").loopPathToFollow(loop);
}

void RetailWorldScriptNpcs::npcAttackTarget(RetailScriptObject value, RetailScriptObject target) {
    auto &actor = npc(value, "NPC::attackTarget(LevelObject*) 0x2fe339");
    RetailLevelObject *targetObject =
        target ? &RetailWorldScriptGame::levelObject(target, "NPC::attackTarget(LevelObject*) 0x2fe339") : nullptr;
    o.npcAi(actor).attackTarget(targetObject); // retailNpcAttackTarget
}

// ---- AI
void RetailWorldScriptNpcs::aiAddNpc(RetailScriptObject value, std::int32_t state) {
    auto &view = o.npcAi(npc(value, "AIManager::addAI(NPC*) 0x340455"));
    o.aiManager().addAI(view, static_cast<std::uint32_t>(state));
}

void RetailWorldScriptNpcs::aiAddVehicle(RetailScriptObject value, std::int32_t state) {
    auto &view = o.vehicleAi(vehicleObject(value, "AIManager::addAI(Vehicle*) 0x340305"));
    o.aiManager().addAI(view, static_cast<std::uint32_t>(state));
}

// AIManager::removeAI(NPC*) 0x3407e5 / removeAI(Vehicle*) 0x340671 never dereference their argument: they delete
// the first controller whose target (+8) is that pointer, if any (NULL and a LevelObject no addAI took match none).
// The native removeAI compares the same identity (RetailAiManager::removeAI over the controller's own view).
void RetailWorldScriptNpcs::aiRemoveNpc(RetailScriptObject value) {
    auto &manager = o.aiManager();
    const auto *target = reinterpret_cast<const RetailLevelObject *>(value);
    for (const auto &controller : manager.npcControllers())
        if (controller->controlled().object() == target) {
            manager.removeAI(controller->controlled());
            return;
        }
}

void RetailWorldScriptNpcs::aiRemoveVehicle(RetailScriptObject value) {
    auto &manager = o.aiManager();
    const auto *target = reinterpret_cast<const RetailLevelObject *>(value);
    for (const auto &controller : manager.vehicleControllers())
        if (controller->controlled().object() == target) {
            manager.removeAI(controller->controlled());
            return;
        }
}
