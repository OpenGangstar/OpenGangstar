#pragma once

// OG-205 (HOST_INVENTORY.md cluster K07): RetailWorldPlayerScript, the production K07 part of the Player
// host facade (RetailWorldPlayerParts::script, world_host_player.h): the ScriptManager / CControlManager /
// CameraManager / EventManager / other-Character / PhysicAttributes callees of the PlayerTest car
// interaction (RetailPlayer, retail_player.cpp: updateCarInteraction 0x30406d, initDriving 0x301911,
// startDriving 0x303ab9, stopDriving 0x304701, finishedStopDriving 0x301df9, teleportTo 0x304895) that
// RetailPlayerObject forwards to RetailPlayerObjectHost, each over its native owner:
//
//   isInCinematic          ScriptManager::isInCinematic 0x33d04d over ScriptManager +0x10 (the session
//                          host's RetailSessionHost::inCinematic)
//   areBlockingCommandsSkipped  ScriptManager::areBlockingCommandsSkipped 0x33d03d (+0x14 > 0): the
//                          session's Script VM state (RetailScriptVm::areBlockingCommandsSkipped)
//   lockControls / unlockControls  CControlManager::lock 0x32d1bd / unlock 0x32d445 on Application +0x48
//                          (RetailControlManager)
//   enterCar / exitCar     CControlManager::enterCar 0x32d38d / exitCar 0x32d501 (RetailControlManager)
//   cameraFollowPlayer     CameraManager::getInstance 0x332539 ->enterMode 0x3322bd(0, this + 4, 0.0f, 1)
//                          (finishedStopDriving 0x301ea0..0x301eae): RetailCameraManager::enterMode with the
//                          OG-173 RetailPlayerCameraHost and the Player's identity retailPlayerCameraObject
//   cameraGoBehind         CameraManager::goBehind 0x332201(+368, the LevelObject the name word names):
//                          RetailCameraManager::goBehind with the camera identity of that LevelObject
//                          (NULL: retailCameraNull, OG-253)
//   cameraGoToSide         CameraManager::goToSide 0x332145 (RetailCameraManager::goToSide)
//   setTouchScreenInputs   CameraManager::setTouchScreenInputs 0x331de5 (`strb r1, [r0, #0x98]`):
//                          RetailCameraManager::setTouchScreenInputs
//   raisePlayerEvent       Application::GetInstance() +0x38 ->EventManager::raise 0x35494d(EvPlayer {+4 id 22,
//                          +8 state}) (stopDriving 0x304810..0x304828): RetailEventManager::raise of a
//                          RetailAiEvent(22, state, NULL), the event the K05 onObjectKilled raises
//   setAnimation           Character vt+0xa0 setAnimation on another Character (the driver word, a name):
//                          RetailCharacter::setAnimation (the Player's own call never reaches the host)
//   lrand48                libc lrand48 (the application's RetailRandom48 stream)
//   initPhysicAttributes   teleportTo 0x304918..0x304944: PhysicAttributes::Init 0x3200f9(PlayerTest +0x1c,
//                          GetMatID, GetTriID, GetPosition) with no NULL test: RetailHeightController::init
//                          (OG-197) over the Player's PhysicAttributes height controller
//
// Names: the car-interaction words (+312, +368, Vehicle +0x2b8) are the OG-140 name store; `object`
// resolves a name to the LevelObject it names (the GameObjectManager's object of that name). A name
// without one, or an object of the wrong class where the original holds a Vehicle* / Character*, throws
// std::logic_error (the original word cannot name it).
//
// Explicit throws (the callee has no native owner; see port/build/reviews/OG-205/notes.md):
//   vehicleFields          the Vehicle words of Vehicle::getEnterAnim 0x307e15 / getExitAnim 0x307e1d /
//                          getCloseDoorAnim 0x307e25 (+0x11c / +0x120 / +0x124, Car text fields) and
//                          isDoorClosed 0x307e79 / isDoorOpened 0x307e59 (+1002 / +1003) are not RetailVehicle
//                          state (the OG-197 / OG-204 door stop)
//   playerDrives           ScriptManager::playerDrives 0x33d141: AnimObject::SetAnim 0x3493d9 on ScriptManager
//                          +0x34 (the vehicle-name AnimObject), the +0x50 timer and MenuManager::setText
//                          0x2e564d; the session has no RetailScriptManager instance (its ScriptManager::update
//                          host is unported)
//   positionInVehicle      Character::positionInVehicle 0x2f4a79 is unported (no decompiled body; the K18 / K20
//                          NPC binding of the same callee stops there too)
//   justStoleCar           PlayerTest::justStoleCar 0x301759 with a Vehicle: Vehicle::getHasBeenStolen 0x307fad
//                          (+0x1f8) is not RetailVehicle state and Vehicle::resetPreviousPos 0x309d2d is private
//                          to RetailVehicle (a NULL Vehicle returns at 0x301764, as natively)

#include "world_host_player.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

class RetailCameraManager;
class RetailCharacter;
class RetailControlManager;
class RetailEventManager;
class RetailLevelObject;
class RetailPlayerCameraHost;
class RetailPlayerObject;
class RetailRandom48;
class RetailVehicle;

// What the part borrows. Each function resolves the current owner at the call, as the original resolves
// its singleton; all outlive the part.
struct RetailWorldPlayerScriptOwners {
    std::function<RetailPlayerObject *()> player;                       // PlayerTest::GetPlayer 0x300dc9
    // The LevelObject a car-interaction name word names; NULL when no object has that name.
    std::function<RetailLevelObject *(const std::string &)> object;
    std::function<bool()> inCinematic;                                  // ScriptManager::isInCinematic 0x33d04d
    std::function<bool()> blockingCommandsSkipped;                      // ScriptManager +0x14 > 0 (0x33d03d)
    std::function<RetailControlManager &()> controls;                   // Application +0x48 CControlManager
    std::function<RetailEventManager &()> events;                       // Application +0x38 EventManager
    RetailCameraManager &camera;                                        // CameraManager::getInstance 0x332539
    std::function<RetailPlayerCameraHost &()> cameraHost;               // its RetailCameraHost (OG-173 / K24)
    RetailRandom48 &random;                                             // libc lrand48
};

class RetailWorldPlayerScript final : public RetailPlayerScriptPart {
  public:
    explicit RetailWorldPlayerScript(const RetailWorldPlayerScriptOwners &owners);
    RetailWorldPlayerScript(const RetailWorldPlayerScript &) = delete;
    RetailWorldPlayerScript &operator=(const RetailWorldPlayerScript &) = delete;

    RetailPlayerVehicleFields vehicleFields(const std::string &vehicle) override;
    bool isInCinematic() override;
    bool areBlockingCommandsSkipped() override;
    void playerDrives(const std::optional<std::string> &vehicle) override;
    void lockControls() override;
    void unlockControls() override;
    void enterCar(bool changeCamera) override;
    void exitCar(bool restoreCamera) override;
    void cameraFollowPlayer() override;
    void cameraGoBehind(const std::optional<std::string> &object) override;
    void cameraGoToSide(bool left) override;
    void setTouchScreenInputs(bool enabled) override;
    void raisePlayerEvent(std::int32_t id) override;
    void setAnimation(const std::optional<std::string> &actor, std::int32_t id, float speed, bool loop, bool force,
                      bool mirror) override;
    void positionInVehicle(bool left) override;
    void justStoleCar(const std::optional<std::string> &vehicle) override;
    std::uint32_t lrand48() override;
    void initPhysicAttributes(std::uint16_t material, std::uint16_t triangle,
                              const std::array<float, 3> &position) override;

  private:
    RetailPlayerObject &requirePlayer(const char *caller) const;
    RetailLevelObject &requireObject(const std::string &name, const char *caller) const;
    RetailVehicle &requireVehicle(const std::string &name, const char *caller) const;
    RetailCharacter &requireCharacter(const std::string &name, const char *caller) const;

    RetailWorldPlayerScriptOwners o;
};
