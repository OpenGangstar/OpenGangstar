#include "world_host_player_vehicle.h"

#include "retail_actor_heading.h"
#include "retail_actor_physics.h"
#include "retail_actor_scene.h"
#include "retail_character.h"
#include "retail_height.h"
#include "retail_player_object.h"
#include "retail_scene.h"
#include "retail_vehicle.h"
#include "world_host_ai.h"
#include "world_host_vehicle_physics.h"

#include "Box2D.h"

#include <stdexcept>
#include <string>

namespace {
[[noreturn]] void nullDereference(const std::string &where) {
    throw RetailPlayerNullDereference("PlayerTest NULL dereference: " + where);
}

// ISceneNode vt+0xb8 getAbsolutePosition: the cached absolute translation.
std::array<float, 3> absolutePosition(const RetailActorSceneNode &node) {
    const auto &m = node.absolute();
    return {m[12], m[13], m[14]};
}
} // namespace

RetailSceneQuaternion retailPlayerSceneRotationFromVehicle(const RetailSceneQuaternion &vehicleRotation) {
    return retailActorQuaternionMultiply(vehicleRotation, retailSceneEulerQuaternion(0.0f, 0.0f, 1.5707963705062866f));
}

RetailWorldPlayerVehicle::RetailWorldPlayerVehicle(const RetailWorldPlayerVehicleOwners &owners) : o(owners) {
    if (!o.player || !o.object)
        throw std::invalid_argument("RetailWorldPlayerVehicle needs the Player and the LevelObject name lookup.");
}

RetailPlayerObject &RetailWorldPlayerVehicle::requirePlayer(const char *caller) const {
    auto *player = o.player();
    if (!player)
        throw std::logic_error(std::string(caller) + ": no PlayerTest (GS3DStuff::playerTest is NULL)");
    return *player;
}

RetailLevelObject &RetailWorldPlayerVehicle::requireObject(const std::string &name, const char *caller) const {
    auto *object = o.object(name);
    if (!object)
        throw std::logic_error(std::string(caller) + ": no LevelObject is named \"" + name +
                               "\" (the car interaction's word names no object)");
    return *object;
}

RetailVehicle &RetailWorldPlayerVehicle::requireVehicle(const std::string &name, const char *caller) const {
    auto *vehicle = dynamic_cast<RetailVehicle *>(&requireObject(name, caller));
    if (!vehicle)
        throw std::logic_error(std::string(caller) + ": \"" + name +
                               "\" is not a Vehicle (the original word is a Vehicle*)");
    return *vehicle;
}

// ---- GS3DStuff::s_vehicle
void RetailWorldPlayerVehicle::setDoorVehicle(const std::string &vehicle) { doorVehicleWord = vehicle; }
void RetailWorldPlayerVehicle::clearDoorVehicle() { doorVehicleWord.reset(); }

// ---- the Player's position and orientation
void RetailWorldPlayerVehicle::moveToDoor(const std::string &vehicle, RetailPlayerDoor door) {
    auto &v = requireVehicle(vehicle, "PlayerTest moveToDoor");
    auto &player = requirePlayer("PlayerTest moveToDoor");
    const auto &pooled = v.pooledScene();
    const RetailActorSceneNode *node = door == RetailPlayerDoor::left    ? pooled.leftDoor
                                       : door == RetailPlayerDoor::right ? pooled.rightDoor
                                                                         : nullptr;
    if (!node)
        nullDereference("door dummy (Vehicle +316 / +320) vt+0xb8 getAbsolutePosition");
    player.setPosition(absolutePosition(*node)); // vt+0x40 Character::SetPosition 0x2f2c61
}

void RetailWorldPlayerVehicle::syncBodyToPosition() {
    auto &player = requirePlayer("PlayerTest syncBodyToPosition");
    const float x = player.getPosition()[0] / 100.0f; // vt+0x30 GetPosition, X
    const float y = player.getPosition()[1] / 100.0f; // vt+0x30 GetPosition again, Y
    auto *physics = player.characterPhysics();
    if (!physics || !physics->actor().body())
        nullDereference("collisionBody (Character +0xb4) b2Body::SetXForm");
    physics->actor().body()->SetXForm(b2Vec2(x, y), 0.0f);
}

void RetailWorldPlayerVehicle::faceAwayFromVehicleRight(const std::string &vehicle) {
    auto &object = requireObject(vehicle, "PlayerTest faceAwayFromVehicleRight");
    auto &player = requirePlayer("PlayerTest faceAwayFromVehicleRight");
    const auto right = object.getRight(); // vt+0x38 LevelObject::GetRight 0x317855
    player.facing = {-right[0], -right[1], -right[2]};
}

void RetailWorldPlayerVehicle::rotateSceneToVehicle(const std::string &vehicle) {
    auto &object = requireObject(vehicle, "PlayerTest::stopDriving");
    auto &player = requirePlayer("PlayerTest::stopDriving");
    // 0x304776..0x30477c: the Player's sceneNode (+0x14) and its vtable are read before the vehicle's.
    auto *scene = player.sceneNode();
    if (!scene)
        nullDereference("sceneNode (+0x14) vt+0xac setRotation");
    auto *vehicleScene = object.sceneNode();
    if (!vehicleScene)
        nullDereference("vehicle LevelObject::GetRotation 0x316899 (sceneNode vt+0xa8)");
    scene->root().setRotation(retailPlayerSceneRotationFromVehicle(vehicleScene->root().rotation()));
}

void RetailWorldPlayerVehicle::copyVehiclePhysicInfo(const std::string &vehicle) {
    auto &v = requireVehicle(vehicle, "PlayerTest::stopDriving");
    auto &player = requirePlayer("PlayerTest::stopDriving");
    auto *physics = player.characterPhysics();
    if (!physics) // 0x3047d2: physicAttributes (+0x1c) == NULL skips the call
        return;
    auto *attributes = v.physicAttributesObject();
    if (!attributes)
        nullDereference("Vehicle physicAttributes (+0x18) -> +8 PhysicInfo (PhysicAttributes::SetPhysicInfo 0x31eb15)");
    const auto &info = o.vehicleAttributes.heightController(*attributes).state(0);
    physics->actor().heightController().setPhysicInfo(info, 0);
}

std::int32_t RetailWorldPlayerVehicle::metatype(const std::string &object) {
    return requireObject(object, "LevelObject::GetMetatype 0x316a51").metatype();
}

// ---- the Vehicle's own callees
void RetailWorldPlayerVehicle::immobilize(const std::string &vehicle) {
    requireVehicle(vehicle, "Vehicle::immobilize 0x30a231");
    throw std::logic_error("Vehicle::immobilize 0x30a231 (" + vehicle +
                           "): RetailVehicle::immobilize is private to RetailVehicle (retail_vehicle.h); no public "
                           "native owner reaches it (OG-204 strict stop).");
}

void RetailWorldPlayerVehicle::mobilize(const std::string &vehicle) {
    requireVehicle(vehicle, "Vehicle::mobilize 0x30a3e5");
    throw std::logic_error("Vehicle::mobilize 0x30a3e5 (" + vehicle +
                           ") is unported: its SetMassFromShapes / SetMass restores and the +1006 immobilized word "
                           "are RetailVehicle-private (OG-204 strict stop).");
}

void RetailWorldPlayerVehicle::openDoor(const std::string &vehicle, bool left) {
    requireVehicle(vehicle, "Vehicle::openDoor 0x313a7d");
    throw std::logic_error("Vehicle::openDoor 0x313a7d (" + vehicle + (left ? ", left" : ", right") +
                           ") is unported: the +1002 / +1003 door words are not RetailVehicle state and "
                           "Vehicle::setDoorAnim 0x30a52d's door animator clip / timeline API is unported (the "
                           "OG-197 K09 door stop).");
}

void RetailWorldPlayerVehicle::openDoorFromInside(const std::string &vehicle, bool left) {
    requireVehicle(vehicle, "Vehicle::openDoorFromInside 0x3139f9");
    throw std::logic_error("Vehicle::openDoorFromInside 0x3139f9 (" + vehicle + (left ? ", left" : ", right") +
                           ") is unported: the +1002 / +1003 door words are not RetailVehicle state and "
                           "Vehicle::setDoorAnim 0x30a52d's door animator clip / timeline API is unported (the "
                           "OG-197 K09 door stop).");
}

void RetailWorldPlayerVehicle::closeDoor(const std::string &vehicle, bool left) {
    o.vehicleHost.closeDoor(requireVehicle(vehicle, "Vehicle::closeDoor 0x30a58d"), left);
}

RetailPlayerDoor RetailWorldPlayerVehicle::nearestDoor(const std::string &vehicle) {
    auto &v = requireVehicle(vehicle, "Vehicle::getNearestDoorDummy 0x30b22d");
    auto &player = requirePlayer("Vehicle::getNearestDoorDummy 0x30b22d");
    const auto position = player.getPosition(); // 0x304312..0x304322: the Player's vt+0x30 GetPosition
    const auto &pooled = v.pooledScene();
    if (!pooled.leftDoor)
        nullDereference("Vehicle::getNearestDoorDummy leftDoor (+316) vt+0xb8");
    const auto left = absolutePosition(*pooled.leftDoor);
    if (!pooled.rightDoor)
        nullDereference("Vehicle::getNearestDoorDummy rightDoor (+320) vt+0xb8");
    const auto right = absolutePosition(*pooled.rightDoor);
    // isLeftDoor 0x307e41: the returned dummy == +316. Both dummies are the grabbed pool's distinct nodes.
    return retailVehicleNearestDoorIsLeft(left, right, position) || pooled.leftDoor == pooled.rightDoor
               ? RetailPlayerDoor::left
               : RetailPlayerDoor::right;
}

void RetailWorldPlayerVehicle::setDriverToPlayer(const std::string &vehicle) {
    auto &v = requireVehicle(vehicle, "Vehicle::setDriver 0x308e49");
    retailVehicleSetDriver(v, &requirePlayer("Vehicle::setDriver 0x308e49")); // the Player's Character (+4)
}

void RetailWorldPlayerVehicle::vehicleStartDriving(const std::string &vehicle) {
    requireVehicle(vehicle, "Vehicle::startDriving 0x311149").startDriving();
}

void RetailWorldPlayerVehicle::vehicleStopDriving(const std::string &vehicle) {
    requireVehicle(vehicle, "Vehicle::stopDriving 0x309189").stopDriving();
}

float RetailWorldPlayerVehicle::vehicleSpeed(const std::string &vehicle) {
    return requireVehicle(vehicle, "Vehicle::GetSpeed 0x307ba5").getSpeedKmh(); // vt+0x58
}
