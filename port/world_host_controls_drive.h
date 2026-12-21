#pragma once

// OG-214 (HOST_INVENTORY.md cluster K26): the production RetailControlDrivePart (world_host_controls.h), the
// driving / vehicle / radio callees of CDrivingControlHandler::onEvent 0x32da91 and CControlManager::enterCar
// 0x32d38d. The K25 facade RetailWorldControlHost forwards its 14 K26 rows here.
//
// A RetailControlObject is a K25 identity (RetailWorldControlsFoot::vehicleWord resolves it to the Player's
// vehicle object word, OG-255). The Vehicle behind a word is the Character +188 object of that word (the K04
// RetailPlayerObjectHost::vehicleObject, the native word resolver of PlayerTest::getVehicle 0x301231) and the
// K20 seat's RetailVehicle (RetailSpawnSeatVehicles::vehicle). Each row is the original statement sequence over
// that native Vehicle:
//
//   vehicleRadioOn / setVehicleRadioOn  Vehicle +344 bit 23 (enterCar 0x32d3be test; onEvent 0x32dd88 orr /
//                                       0x32e14e and 0xff7fffff over GetPlayer()->getVehicle())
//   vehicleAccelerate / Brake / Turn    Vehicle::accelerate 0x307d31 / brake 0x307d49 / turn 0x307d61
//                                       (RetailVehicle::accelerate / brake / turn)
//   setVehicleControl                   the +984 / +988 / +992 store (index 0 / 1 / 2) of releaseKeyboardKeys
//                                       0x32d8bd and the keyboard cases (RetailVehicleState::scriptedControls)
//   vehicleExitBlocked                  `ldrb [vehicle, #510]` (onEvent 0x32dcee; RetailVehicleState unknown510)
//   vehicleCanExit                      leftDoor +316 / rightDoor +320 vt+0xb8 getAbsolutePosition, then
//                                       LevelObject::canGoToPoint(point) 0x318be5 (RetailVehicle::canGoToPoint
//                                       over the Vehicle's physics world, PhysicAttributes::s_world)
//   playRadio / stopRadio / nextRadioStation  SoundManager::getInstance 0x2d40cd ->playRadio 0x352f21 /
//                                       stopRadio 0x353389 / nextRadioStation 0x353a55 (RetailAudio)
//   setRadioToggle / radioToggleToggled (OG-277) Application +0x4c CHudManager: +0x68 ToggleButton toggled
//                                       (+0x40) and +0x6c Radio +0x54 bit 0 (enterCar 0x32d3ca / 0x32d42c;
//                                       onEvent 0x32dd5a): the K11 RetailWorldHud over RetailHud::radioToggle /
//                                       radio
//
//   vehicleShoot                        (OG-276) Vehicle::shoot 0x310909 on the resolved Vehicle: retailVehicleShoot
//                                       (world_host_player_attack.h), the K05 RetailWorldPlayerAttack::vehicleShoot
//                                       owner; an unbound owner throws after resolving the Vehicle

#include "world_host_controls.h"
#include "retail_actor_scene.h"
#include "retail_vehicle.h"

#include <cstdint>
#include <functional>
#include <string>

class RetailAudio;
class RetailPlayerObjectHost;
class RetailWorldHud;
class RetailSpawnSeatVehicles;

// OG-527: the two Vehicle reads of CDrivingControlHandler::onEvent's car button (button 2, Released), over a native
// Vehicle. RetailWorldControlsDrive's vehicleExitBlocked / vehicleCanExit rows run them on the resolved Vehicle; a
// host that already holds the driven RetailVehicle (CityRender's CityVehiclePhysics::vehicle()) binds its rows here.
//   retailDrivingExitBlocked   0x32dce8: `ldrb [vehicle, #510]`; nonzero returns before the door tests.
//   retailDrivingDoorCanExit   0x32dcf6 (left, +316) / 0x32e15e (right, +320): door vt+0xb8 getAbsolutePosition,
//                              LevelObject::canGoToPoint(point) 0x318be5. A NULL door throws (the original calls
//                              vt+0xb8 on it unconditionally).
bool retailDrivingExitBlocked(const RetailVehicle &vehicle);
bool retailDrivingDoorCanExit(RetailVehicle &vehicle, bool left);
// OG-604: the Vehicle +316 leftDoor / +320 rightDoor word the door row reads. A pooled Vehicle's comes from
// grabSceneNode (setupSceneNode's parameter words 3 / 4); an unpooled one's from Vehicle::Load 0x3101de / 0x3101ee:
// getSceneNodeFromUID("dummy_door_front_left-node") stored at +316 (0x3101e8), ("dummy_door_front_right-node") at
// +320 (0x3101f8), on its LevelObject scene (+16). RetailVehicle's loadUnpooledScene stand-in (bindSceneNodes) does not
// store those two words, so the unpooled case reads the same lookup here. NULL: the scene has no such node (or none).
inline const RetailActorSceneNode *retailDrivingDoorNode(const RetailVehicle &vehicle, bool left) {
    if (const auto *pooled = left ? vehicle.pooledScene().leftDoor : vehicle.pooledScene().rightDoor) return pooled;
    auto *scene = vehicle.sceneNode();
    return scene ? scene->root().findUid(left ? "dummy_door_front_left-node" : "dummy_door_front_right-node") : nullptr;
}

// The owners the K26 part reads, all outliving it. The session parts that exist only from a world-load step
// on are resolved at each call.
struct RetailWorldControlsDriveOwners {
    // K25 RetailWorldControlsFoot::vehicleWord: the Player's object word of an identity (0 / unknown throw).
    std::function<RetailPlayerObjectWord(RetailControlObject)> vehicleWord;
    // K04 RetailPlayerObjectHost (vehicleObject: the Character +188 object of a word). NULL before step 9.
    std::function<RetailPlayerObjectHost *()> playerHost;
    RetailSpawnSeatVehicles &seats;         // K20: the RetailVehicle behind a Character +188 object
    RetailAudio &audio;                     // SoundManager::getInstance 0x2d40cd (the application's)
    // OG-277: Application +0x4c CHudManager (K11 RetailWorldHud; the session's, resolved per call).
    std::function<RetailWorldHud &()> hud;
    // OG-276: Vehicle::shoot 0x310909 (K05 RetailWorldPlayerAttack::vehicleShoot); unbound throws.
    std::function<void(RetailVehicle &)> vehicleShoot;
};

class RetailWorldControlsDrive final : public RetailControlDrivePart {
  public:
    explicit RetailWorldControlsDrive(const RetailWorldControlsDriveOwners &owners) : o(owners) {}
    RetailWorldControlsDrive(const RetailWorldControlsDrive &) = delete;
    RetailWorldControlsDrive &operator=(const RetailWorldControlsDrive &) = delete;

    void setRadioToggle(bool toggled) override;                    // enterCar 0x32d3ca / 0x32d42c
    bool radioToggleToggled() override;                            // onEvent 0x32dd5a
    bool vehicleRadioOn(RetailControlObject) override;             // Vehicle +344 & 0x800000
    void setVehicleRadioOn(RetailControlObject, bool) override;    // Vehicle +344 |= / &= ~0x800000
    void vehicleAccelerate(RetailControlObject, float) override;   // Vehicle::accelerate 0x307d31
    void vehicleBrake(RetailControlObject, float) override;        // Vehicle::brake 0x307d49
    void vehicleTurn(RetailControlObject, bool positive, float amount) override; // Vehicle::turn 0x307d61
    void vehicleShoot(RetailControlObject) override;               // Vehicle::shoot 0x310909
    void setVehicleControl(RetailControlObject, std::int32_t index, float value) override; // +984 + 4 * index
    bool vehicleExitBlocked(RetailControlObject) override;         // Vehicle +510
    bool vehicleCanExit(RetailControlObject, bool left) override;  // LevelObject::canGoToPoint 0x318be5
    void playRadio(std::int32_t station) override;                 // SoundManager::playRadio 0x352f21
    void stopRadio() override;                                     // SoundManager::stopRadio 0x353389
    void nextRadioStation() override;                              // SoundManager::nextRadioStation 0x353a55

    // The native Vehicle of an identity (the resolution described above); `callee` names the original call
    // in the rejections.
    RetailVehicle &vehicle(RetailControlObject, const char *callee);

  private:
    RetailWorldHud &hud(const char *callee); // an unbound owner throws naming `callee`
    RetailWorldControlsDriveOwners o;
};
