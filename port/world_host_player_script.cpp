// OG-205 (HOST_INVENTORY.md K07): the K07 part of the Player host facade (world_host_player_script.h).
#include "world_host_player_script.h"

#include "retail_actor_physics.h"
#include "retail_ai.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_actor_heading.h"
#include "retail_actor_scene.h"
#include "retail_height.h"
#include "retail_mission.h"
#include "retail_player_camera.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_scene.h"
#include "retail_vehicle.h"

#include <stdexcept>
#include <string>

namespace {
constexpr std::int32_t evPlayer = 22; // EvPlayer {+4 id 22, +8 state}

// The diagnostic label of a word's object: its LevelObject name when it has one (a spawned object has none).
std::string wordLabel(const RetailLevelObject &object, RetailPlayerObjectWord word) {
    if (const char *name = object.name())
        return std::string("\"") + name + "\"";
    return "object word " + std::to_string(word.id()) + " (unnamed)";
}

[[noreturn]] void nullDereference(const std::string &where) {
    throw RetailPlayerNullDereference("PlayerTest NULL dereference: " + where);
}
} // namespace

// ---- Character::positionInVehicle 0x2f4a79 arithmetic
std::array<float, 4> retailCharacterSeatRotation(const std::array<float, 16> &vehicleAbsolute) {
    // GOT +0x33c8 quaternion::operator=(CMatrix4) of the copy, GOT +0x4130 quaternion::set(0, 0, 0x3fc90fdb),
    // GOT +0x4964 operator*(set, fromMatrix): Character::initInVehicle's seat rotation.
    return retailActorQuaternionMultiply(retailSceneYawQuaternion(1.57079637f),
                                         retailActorQuaternionFromMatrix(vehicleAbsolute));
}

std::array<float, 3> retailCharacterSeatPosition(bool left, bool lowVehicle, const std::array<float, 3> &door,
                                                 const std::array<float, 3> &right, const std::array<float, 3> &front) {
    const float side = lowVehicle ? 111.0f : 118.0f; // 0x42de0000 / 0x42ec0000 ([sp])
    const float ahead = lowVehicle ? 11.0f : 21.0f;  // 0x41300000 / 0x41a80000 ([sp + 4])
    // The right door: `adds rN, rN, #0x80000000` on each GetRight component (an exact sign flip).
    const std::array<float, 3> r = left ? right : std::array<float, 3>{-right[0], -right[1], -right[2]};
    std::array<float, 3> out{};
    for (std::size_t i = 0; i < 3; ++i) {
        const float sideTerm = side * r[i];       // __aeabi_fmul
        const float atDoor = sideTerm + door[i];  // __aeabi_fadd
        const float aheadTerm = ahead * front[i]; // __aeabi_fmul
        out[i] = atDoor + aheadTerm;              // __aeabi_fadd
    }
    return out;
}

RetailWorldPlayerScript::RetailWorldPlayerScript(const RetailWorldPlayerScriptOwners &owners) : o(owners) {
    if (!o.player || !o.inCinematic || !o.blockingCommandsSkipped || !o.controls || !o.events || !o.cameraHost)
        throw std::invalid_argument("RetailWorldPlayerScript needs every owner (Player, ScriptManager, "
                                    "CControlManager, EventManager, CameraManager host).");
}

RetailPlayerObject &RetailWorldPlayerScript::requirePlayer(const char *caller) const {
    auto *player = o.player();
    if (!player)
        throw std::logic_error(std::string(caller) + ": no PlayerTest (GS3DStuff::playerTest is NULL)");
    return *player;
}

// OG-255: the LevelObject a car-interaction word holds (the Player's RetailPlayerObjectWords).
RetailLevelObject &RetailWorldPlayerScript::requireObject(RetailPlayerObjectWord word, const char *caller) const {
    return requirePlayer(caller).objectWords().require(word, caller);
}

RetailVehicle &RetailWorldPlayerScript::requireVehicle(RetailPlayerObjectWord word, const char *caller) const {
    auto *vehicle = dynamic_cast<RetailVehicle *>(&requireObject(word, caller));
    if (!vehicle)
        throw std::logic_error(std::string(caller) + ": object word " + std::to_string(word.id()) +
                               " is not a Vehicle (the original word is a Vehicle*)");
    return *vehicle;
}

RetailCharacter &RetailWorldPlayerScript::requireCharacter(RetailPlayerObjectWord word, const char *caller) const {
    auto *character = dynamic_cast<RetailCharacter *>(&requireObject(word, caller));
    if (!character)
        throw std::logic_error(std::string(caller) + ": object word " + std::to_string(word.id()) +
                               " is not a Character (the original word is a Character*)");
    return *character;
}

// ---- Vehicle field reads (no call)
RetailPlayerVehicleFields RetailWorldPlayerScript::vehicleFields(RetailPlayerObjectWord vehicle) {
    auto &player = requirePlayer("Vehicle::getEnterAnim 0x307e15");
    auto &v = requireVehicle(vehicle, "Vehicle::getEnterAnim 0x307e15");
    const auto text = [&](const std::optional<std::string> &word, const char *callee) -> const std::string & {
        if (!word)
            throw std::logic_error(std::string(callee) + " of " + wordLabel(v, vehicle) +
                                   ": the word is unwritten before Vehicle::Load 0x310078 (Vehicle(int) 0x30a955 "
                                   "stores none; the original reads an unwritten pointer)");
        return *word;
    };
    RetailPlayerVehicleFields fields;
    fields.enterAnim = text(v.enterAnim(), "Vehicle::getEnterAnim 0x307e15 (+0x11c)");
    fields.exitAnim = text(v.exitAnim(), "Vehicle::getExitAnim 0x307e1d (+0x120)");
    fields.closeDoorAnim = text(v.closeDoorAnim(), "Vehicle::getCloseDoorAnim 0x307e25 (+0x124)");
    fields.leftDoorClosed = v.isDoorClosed(true);   // 0x307e79: +1002
    fields.rightDoorClosed = v.isDoorClosed(false); // +1003
    // +0x2b8 (Vehicle::setDriver 0x308e49's store): the driver's identity as the Player's object word. The issuer
    // only keys the identity (no write through it).
    fields.driver = player.objectWords().word(const_cast<RetailLevelObject *>(v.driverObject()));
    fields.entryAnimationScale = v.tuning().entryAnimationScale; // +308
    fields.doorAnimationScale = v.tuning().doorAnimationScale;   // +312
    fields.immobilized = v.state().immobilized;                  // +1006
    return fields;
}

// ---- ScriptManager
bool RetailWorldPlayerScript::isInCinematic() { return o.inCinematic(); }
bool RetailWorldPlayerScript::areBlockingCommandsSkipped() { return o.blockingCommandsSkipped(); }

void RetailWorldPlayerScript::playerDrives(RetailPlayerObjectWord vehicle) {
    auto *manager = o.scriptManager ? o.scriptManager() : nullptr;
    auto *host = o.scriptManagerHost ? o.scriptManagerHost() : nullptr;
    if (!manager || !host)
        throw std::logic_error("unbound host: ScriptManager::playerDrives 0x33d141: the application ScriptManager "
                               "(RetailScriptManager) and its K29 RetailScriptManagerHost are not bound to the K07 part "
                               "(RetailWorldPlayerScriptOwners::scriptManager / scriptManagerHost).");
    // 0x33d148: NULL skips isInCinematic; 0x33d176: the +0x1a8 word only outside a cinematic.
    const bool cinematic = vehicle && o.inCinematic();
    std::optional<std::int32_t> index;
    if (vehicle && !cinematic)
        index = requireVehicle(vehicle, "ScriptManager::playerDrives 0x33d141").tuning().vehicleIndex;
    manager->playerDrives(*host, index, cinematic);
}

// ---- CControlManager (Application +0x48)
void RetailWorldPlayerScript::lockControls() { o.controls().lock(); }             // 0x32d1bd
void RetailWorldPlayerScript::unlockControls() { o.controls().unlock(); }         // 0x32d445
void RetailWorldPlayerScript::enterCar(bool changeCamera) { o.controls().enterCar(changeCamera); } // 0x32d38d
void RetailWorldPlayerScript::exitCar(bool restoreCamera) { o.controls().exitCar(restoreCamera); } // 0x32d501

// ---- CameraManager
// finishedStopDriving 0x301ea0..0x301eae: enterMode(0, this + 4, 0.0f (literal 0x301eb8), 1).
void RetailWorldPlayerScript::cameraFollowPlayer() {
    o.camera.enterMode(o.cameraHost(), 0, retailPlayerCameraObject, 0.0f, 1);
}

// initDriving 0x301911: goBehind(+368) with no NULL test, the LevelObject the name word names; a NULL word is
// retailCameraNull (FollowCamera::goBehind 0x3339bd returns on NULL; the manager's transitions still begin).
void RetailWorldPlayerScript::cameraGoBehind(RetailPlayerObjectWord object) {
    auto &host = o.cameraHost();
    const RetailCameraObject id =
        object ? host.identity(requireObject(object, "CameraManager::goBehind 0x332201")) : retailCameraNull;
    o.camera.goBehind(host, id);
}

void RetailWorldPlayerScript::cameraGoToSide(bool left) { o.camera.goToSide(o.cameraHost(), left); } // 0x332145

// 0x331de5: `strb r1, [r0, #0x98]`.
void RetailWorldPlayerScript::setTouchScreenInputs(bool enabled) { o.camera.setTouchScreenInputs(enabled); }

// ---- EventManager (Application +0x38): raise 0x35494d of a stack EvPlayer {+4 22, +8 state}.
void RetailWorldPlayerScript::raisePlayerEvent(std::int32_t id) {
    o.events().raise(RetailAiEvent(evPlayer, id, nullptr));
}

// ---- Character vt+0xa0 setAnimation on another Character (the Vehicle +0x2b8 driver word).
void RetailWorldPlayerScript::setAnimation(RetailPlayerObjectWord actor, std::int32_t id, float speed,
                                           bool loop, bool force, bool mirror) {
    if (!actor)
        throw std::logic_error("Character::setAnimation on the Player reached the K07 part: RetailPlayerObject::CarHost "
                               "answers the Player's own vt+0xa0 call.");
    requireCharacter(actor, "Character::setAnimation (vt+0xa0)").setAnimation(id, speed, loop, force, mirror);
}

// ---- Character::positionInVehicle 0x2f4a79 (the Player: Character::isPlayer 0x2f1998 is true)
void RetailWorldPlayerScript::positionInVehicle(bool left) {
    auto &player = requirePlayer("Character::positionInVehicle 0x2f4a79");
    // 0x2f4a84: Character +188 (the field, not getVehicle's cinematic gate).
    auto &v = requireVehicle(player.carState().vehicle, "Character::positionInVehicle 0x2f4a79 (Character +188)");
    // 0x2f4a8c..0x2f4aa8: the Vehicle sceneNode (+0x10) vt+0x38 getAbsoluteTransformation, CMatrix4 copy.
    auto *vehicleScene = v.sceneNode();
    if (!vehicleScene)
        nullDereference("Character::positionInVehicle 0x2f4a79: Vehicle sceneNode (+0x10) vt+0x38");
    const RetailSceneMatrix transform = vehicleScene->root().absolute();
    if (!left) { // 0x2f4c70..0x2f4cb4: the Player sceneNode (+0x10) vt+0xac setRotation
        auto *scene = player.sceneNode();
        if (!scene)
            nullDereference("Character::positionInVehicle 0x2f4a79: sceneNode (+0x10) vt+0xac setRotation");
        scene->root().setRotation(retailCharacterSeatRotation(transform));
    }
    const bool low = v.isLowVehicle(); // 0x2f4ab6
    // 0x2f4ad8 / 0x2f4bd4: the door dummy +0x13c (left) / +0x140 (right) vt+0xb8 getAbsolutePosition.
    const auto &pooled = v.pooledScene();
    const RetailActorSceneNode *door = left ? pooled.leftDoor : pooled.rightDoor;
    if (!door)
        nullDereference(std::string("Character::positionInVehicle 0x2f4a79: door dummy (") +
                        (left ? "+0x13c" : "+0x140") + ") vt+0xb8 getAbsolutePosition");
    const auto &m = door->absolute();
    const std::array<float, 3> doorPosition{m[12], m[13], m[14]};
    const auto right = v.getRight(); // vt+0x38 LevelObject::GetRight 0x317855
    const auto front = v.getFront(); // vt+0x3c LevelObject::GetFront 0x31782d
    // 0x2f4b80 isPlayer: vt+0x40 SetPosition (Character::SetPosition 0x2f2c61) of the full position.
    player.setPosition(retailCharacterSeatPosition(left, low, doorPosition, right, front));
}

// ---- PlayerTest::justStoleCar 0x301759
void RetailWorldPlayerScript::justStoleCar(RetailPlayerObjectWord vehicle) {
    if (!vehicle) // 0x301762: `cmp r1, #0; beq` returns
        return;
    const auto &v = requireVehicle(vehicle, "PlayerTest::justStoleCar 0x301759");
    throw std::logic_error("PlayerTest::justStoleCar 0x301759 (" + wordLabel(v, vehicle) +
                           "): Vehicle::getHasBeenStolen 0x307fad / setHasBeenStolen 0x307fa1 (+0x1f8) are not "
                           "RetailVehicle state, Vehicle::resetPreviousPos 0x309d2d is private to RetailVehicle and "
                           "Vehicle::getUniqueId 0x307fb5 (+0x1a8 - 12335, the AchievementManager::recordCarStolen "
                           "0x345a79 argument for an unnamed Vehicle with flags344 bit 0x10000 clear) has no "
                           "accessor (retail_vehicle.h). OG-205 strict stop.");
}

// ---- libc lrand48
std::uint32_t RetailWorldPlayerScript::lrand48() { return static_cast<std::uint32_t>(o.random.lrand48()); }

// ---- teleportTo 0x304918..0x304944: PhysicAttributes::Init(+0x1c, material, triangle, position), no NULL test.
void RetailWorldPlayerScript::initPhysicAttributes(std::uint16_t material, std::uint16_t triangle,
                                                   const std::array<float, 3> &position) {
    auto *physics = requirePlayer("PhysicAttributes::Init 0x3200f9").characterPhysics();
    if (!physics)
        throw RetailPlayerNullDereference(
            "PlayerTest NULL dereference: physicAttributes (+0x1c) PhysicAttributes::Init 0x3200f9");
    physics->actor().heightController().init(material, triangle, position);
}
