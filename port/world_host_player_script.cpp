// OG-205 (HOST_INVENTORY.md K07): the K07 part of the Player host facade (world_host_player_script.h).
#include "world_host_player_script.h"

#include "retail_actor_physics.h"
#include "retail_ai.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_player_camera.h"
#include "retail_player_object.h"
#include "retail_random48.h"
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
} // namespace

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
    const auto &v = requireVehicle(vehicle, "Vehicle::getEnterAnim 0x307e15");
    throw std::logic_error("Vehicle::getEnterAnim 0x307e15 / getExitAnim 0x307e1d / getCloseDoorAnim 0x307e25 "
                           "(+0x11c / +0x120 / +0x124) and Vehicle::isDoorClosed 0x307e79 / isDoorOpened 0x307e59 "
                           "(+1002 / +1003) of " +
                           wordLabel(v, vehicle) +
                           ": the Car text-field animation names and the door words are not RetailVehicle state "
                           "(retail_vehicle.h; the OG-197 / OG-204 door stop). OG-205 strict stop.");
}

// ---- ScriptManager
bool RetailWorldPlayerScript::isInCinematic() { return o.inCinematic(); }
bool RetailWorldPlayerScript::areBlockingCommandsSkipped() { return o.blockingCommandsSkipped(); }

void RetailWorldPlayerScript::playerDrives(RetailPlayerObjectWord vehicle) {
    const std::string argument =
        vehicle ? wordLabel(requireVehicle(vehicle, "ScriptManager::playerDrives 0x33d141"), vehicle) : std::string("NULL");
    throw std::logic_error("ScriptManager::playerDrives 0x33d141 (" + argument +
                           "): AnimObject::SetAnim 0x3493d9 on ScriptManager +0x34 (the vehicle-name AnimObject), "
                           "the +0x50 name timer and MenuManager::setText 0x2e564d have no session owner (no "
                           "RetailScriptManager instance; ScriptManager::update's host is unported). OG-205 strict "
                           "stop.");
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

// ---- Character::positionInVehicle 0x2f4a79
void RetailWorldPlayerScript::positionInVehicle(bool left) {
    requirePlayer("Character::positionInVehicle 0x2f4a79");
    throw std::logic_error(std::string("Character::positionInVehicle 0x2f4a79 (") + (left ? "left" : "right") +
                           "): unported (no decompiled body; Vehicle +0x13c / +0x140 door dummies, isLowVehicle "
                           "0x308ef1 seat offsets, b2Body::SetXForm or Character::SetPosition). OG-205 strict stop.");
}

// ---- PlayerTest::justStoleCar 0x301759
void RetailWorldPlayerScript::justStoleCar(RetailPlayerObjectWord vehicle) {
    if (!vehicle) // 0x301762: `cmp r1, #0; beq` returns
        return;
    const auto &v = requireVehicle(vehicle, "PlayerTest::justStoleCar 0x301759");
    throw std::logic_error("PlayerTest::justStoleCar 0x301759 (" + wordLabel(v, vehicle) +
                           "): Vehicle::getHasBeenStolen 0x307fad / setHasBeenStolen 0x307fa1 (+0x1f8) are not "
                           "RetailVehicle state and Vehicle::resetPreviousPos 0x309d2d is private to RetailVehicle "
                           "(then AchievementManager::recordCarStolen 0x345a79 of getUniqueId 0x307fb5). OG-205 "
                           "strict stop.");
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
