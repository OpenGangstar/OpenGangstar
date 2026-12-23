#pragma once

// OG-204 (HOST_INVENTORY.md cluster K06): RetailWorldPlayerVehicle, the production
// RetailPlayerVehiclePart (world_host_player.h) of the K04 RetailWorldPlayerHost facade: the
// vehicle enter / exit / door callees of the OG-140 PlayerTest car interaction
// (RetailPlayer::updateCarInteraction 0x30406d, switchAnim 0x303bb9, stopDriving 0x304701,
// startDriving 0x303ab9, teleportTo 0x304895), over their native owners.
//
// Identities: the Player is PlayerTest::GetPlayer (GS3DStuff::playerTest); the car interaction's
// Vehicle* / Character* words (+312, +368, Character +188, Vehicle +0x2b8) are object words (OG-255,
// retail_player_object_word.h), each resolved to the LevelObject it holds through the Player's
// RetailPlayerObjectWords: the empty word is the original NULL dereference (RetailPlayerNullDereference);
// a word whose object died, or a non-Vehicle where the original holds a Vehicle*, throws
// std::logic_error. A spawned Vehicle (no LevelObject name) is held exactly like a placed one.
//
//   setDoorVehicle / clearDoorVehicle  GS3DStuff::s_vehicle (.bss 0x4b69dc) store (0x3045f6..0x3045fa)
//                          / `= 0` (teleportTo). Its reader, GS3DStuff::update 0x2e07ba, is
//                          RetailWorldGs3d::initializeDriver (OG-649); the word is held here (doorVehicle()).
//   moveToDoor             the door dummy (Vehicle +316 leftDoor / +320 rightDoor, the grabbed pool words
//                          RetailVehiclePooledScene) vt+0xb8 getAbsolutePosition (the cached absolute
//                          translation), then the Player's vt+0x40 Character::SetPosition 0x2f2c61
//                          (0x30449c..0x3044c2 / 0x3045b0..0x3045c6)
//   syncBodyToPosition     LevelObject::GetPosition 0x31684d twice (X of the first, Y of the second), then
//                          b2Body::SetXForm(collisionBody Character +0xb4, (X / 100, Y / 100), 0.0f)
//                          (0x3043ba..0x3043f4)
//   faceAwayFromVehicleRight  Character +0x38 facing = the sign-flipped LevelObject::GetRight 0x317855
//                          of the vehicle (0x3043f8..0x304418: `adds rN, rN, #0x80000000`)
//   rotateSceneToVehicle   sceneNode (+0x14) vt+0xac setRotation(vehicle GetRotation (vt+0x34, LevelObject
//                          0x316899: sceneNode vt+0xa8) * quaternion::set(0, 0, 1.5707964f) 0x2185c9),
//                          operator* 0x24eb35 (stopDriving 0x304776..0x3047b4)
//   copyVehiclePhysicInfo  `if (physicAttributes +0x1c) SetPhysicInfo(vehicle +0x18 -> +8 PhysicInfo[0],
//                          0)` 0x31eb15 (0x3047d0..0x3047e0): RetailHeightController::setPhysicInfo over
//                          the Player's RetailCharacterPhysics and the K45 controller of Vehicle +24
//   metatype               LevelObject::GetMetatype 0x316a51 (RetailLevelObject::metatype)
//   closeDoor              Vehicle::closeDoor 0x30a58d: the RetailVehicleHost row of the same callee
//                          (the K08 facade; K09 forwards it to RetailVehicle::closeDoor, OG-252)
//   immobilize / mobilize  Vehicle::immobilize 0x30a231 / mobilize 0x30a3e5 (RetailVehicle, OG-252)
//   openDoor / openDoorFromInside  Vehicle::openDoor 0x313a7d / openDoorFromInside 0x3139f9 (RetailVehicle,
//                          OG-252: the +1002 / +1003 door words and setDoorAnim 0x30a52d)
//   nearestDoor            Vehicle::getNearestDoorDummy 0x30b22d(Player GetPosition) and
//                          Vehicle::isLeftDoor 0x307e41 (retailVehicleNearestDoorIsLeft)
//   setDriverToPlayer      Vehicle::setDriver 0x308e49(Player Character) (retailVehicleSetDriver, K21)
//   vehicleStartDriving    Vehicle::startDriving 0x311149 (RetailVehicle::startDriving)
//   vehicleStopDriving     Vehicle::stopDriving 0x309189 (RetailVehicle::stopDriving)
//   vehicleSpeed           Vehicle vt+0x58 Vehicle::GetSpeed 0x307ba5 (RetailVehicle::getSpeedKmh)

#include "world_host_npc_vehicle.h"
#include "world_host_player.h"

#include <array>
#include <functional>
#include <optional>
#include <string>

class RetailLevelObject;
class RetailPlayerObject;
class RetailVehicle;
class RetailVehicleAttributeControllers;
class RetailVehicleHost;

// Vehicle::getNearestDoorDummy 0x30b22d's comparison is OG-208's retailVehicleNearestDoorIsLeft
// (world_host_npc_vehicle.h, K20): one definition shared by the Player and NPC door paths.
// stopDriving 0x304776..0x3047b4: vehicleRotation * quaternion::set(0, 0, 1.5707964f).
RetailSceneQuaternion retailPlayerSceneRotationFromVehicle(const RetailSceneQuaternion &vehicleRotation);

struct RetailWorldPlayerVehicleOwners {
    // PlayerTest::GetPlayer 0x300dc9: GS3DStuff::playerTest (NULL before GS3DStuff::load step 9).
    std::function<RetailPlayerObject *()> player;
    RetailVehicleAttributeControllers &vehicleAttributes; // K45: the controller behind Vehicle +24
    RetailVehicleHost &vehicleHost;                       // K08 facade: the Vehicle::closeDoor row
};

class RetailWorldPlayerVehicle final : public RetailPlayerVehiclePart {
  public:
    explicit RetailWorldPlayerVehicle(const RetailWorldPlayerVehicleOwners &);
    RetailWorldPlayerVehicle(const RetailWorldPlayerVehicle &) = delete;
    RetailWorldPlayerVehicle &operator=(const RetailWorldPlayerVehicle &) = delete;

    void setDoorVehicle(RetailPlayerObjectWord vehicle) override;
    void clearDoorVehicle() override;
    void moveToDoor(RetailPlayerObjectWord vehicle, RetailPlayerDoor door) override;
    void syncBodyToPosition() override;
    void faceAwayFromVehicleRight(RetailPlayerObjectWord vehicle) override;
    void rotateSceneToVehicle(RetailPlayerObjectWord vehicle) override;
    void copyVehiclePhysicInfo(RetailPlayerObjectWord vehicle) override;
    std::int32_t metatype(RetailPlayerObjectWord object) override;
    void immobilize(RetailPlayerObjectWord vehicle) override;
    void mobilize(RetailPlayerObjectWord vehicle) override;
    void openDoor(RetailPlayerObjectWord vehicle, bool left) override;
    void openDoorFromInside(RetailPlayerObjectWord vehicle, bool left) override;
    void closeDoor(RetailPlayerObjectWord vehicle, bool left) override;
    RetailPlayerDoor nearestDoor(RetailPlayerObjectWord vehicle) override;
    void setDriverToPlayer(RetailPlayerObjectWord vehicle) override;
    void vehicleStartDriving(RetailPlayerObjectWord vehicle) override;
    void vehicleStopDriving(RetailPlayerObjectWord vehicle) override;
    float vehicleSpeed(RetailPlayerObjectWord vehicle) override;

    // GS3DStuff::s_vehicle: the object word of the Vehicle it holds (empty = NULL).
    RetailPlayerObjectWord doorVehicle() const { return doorVehicleWord; }

  private:
    RetailPlayerObject &requirePlayer(const char *caller) const;
    RetailLevelObject &requireObject(RetailPlayerObjectWord word, const char *caller) const;
    RetailVehicle &requireVehicle(RetailPlayerObjectWord word, const char *caller) const;

    RetailWorldPlayerVehicleOwners o;
    RetailPlayerObjectWord doorVehicleWord; // GS3DStuff::s_vehicle
};
