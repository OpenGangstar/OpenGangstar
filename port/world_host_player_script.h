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
// Words (OG-255): the car-interaction words (+312, +368, Vehicle +0x2b8) are object identities
// (retail_player_object_word.h) resolved through the Player's RetailPlayerObjectWords. A word whose object
// died, or an object of the wrong class where the original holds a Vehicle* / Character*, throws
// std::logic_error.
//
//   vehicleFields          (OG-318) the Vehicle words of Vehicle::getEnterAnim 0x307e15 / getExitAnim 0x307e1d /
//                          getCloseDoorAnim 0x307e25 (+0x11c / +0x120 / +0x124: RetailVehicle::enterAnim / exitAnim /
//                          closeDoorAnim, the Vehicle::Load 0x310078 stores), isDoorClosed 0x307e79 (+1002 left /
//                          +1003 right), the driver +0x2b8 (RetailVehicle::driverObject, issued as the Player's object
//                          word), entryAnimationScale +308 / doorAnimationScale +312 (Tuning) and immobilized +1006.
//                          Field reads, no call. A text word Load has not written yet (Vehicle(int) 0x30a955 leaves
//                          it unwritten) throws, as RetailVehicle::isLowVehicle does
//   playerDrives           (OG-318) ScriptManager::playerDrives 0x33d141 = RetailScriptManager::playerDrives over the
//                          K29 RetailScriptManagerHost: isInCinematic only for a non-NULL Vehicle, the +0x1a8
//                          vehicleIndex (Tuning::vehicleIndex) only for a Vehicle outside a cinematic. The
//                          application ScriptManager instance and its K29 host are the scriptManager /
//                          scriptManagerHost owners; an unbound one throws (see OG-318 notes: RetailSession keeps
//                          the instance private)
//   positionInVehicle      (OG-318) Character::positionInVehicle 0x2f4a79 on the Player (Character::isPlayer is true):
//                          the +188 Vehicle (carState().vehicle) sceneNode (+0x10) vt+0x38 getAbsoluteTransformation;
//                          for the right side the Player sceneNode (+0x10) vt+0xac setRotation(retailCharacterSeat
//                          Rotation); Vehicle::isLowVehicle 0x308ef1 (RetailVehicle); the door dummy (+0x13c left /
//                          +0x140 right) vt+0xb8 getAbsolutePosition, GetRight vt+0x38, GetFront vt+0x3c; then the
//                          Player vt+0x40 SetPosition(retailCharacterSeatPosition). Each NULL the original
//                          dereferences throws RetailPlayerNullDereference
//
// Explicit throws (the callee has no native owner; see port/build/reviews/OG-205/notes.md, OG-318/notes.md):
//   justStoleCar           PlayerTest::justStoleCar 0x301759 with a Vehicle: Vehicle::getHasBeenStolen 0x307fad /
//                          setHasBeenStolen 0x307fa1 (the +0x1f8 byte) are not RetailVehicle state,
//                          Vehicle::resetPreviousPos 0x309d2d is private to RetailVehicle and Vehicle::getUniqueId
//                          0x307fb5 (+0x1a8 - 12335) has no accessor (a NULL Vehicle returns at 0x301764, as natively)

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
class RetailScriptManager;
class RetailScriptManagerHost;
class RetailVehicle;

// Character::positionInVehicle 0x2f4a79's arithmetic (OG-318; checked against the original under unicorn,
// tests/world_host_player_script_seat.inc). The NPC binding of the same callee (K19
// RetailWorldNpcCombatBindings::positionInVehicle) is a consolidation target for these.
// 0x2f4c70..0x2f4cb4 (left == false only): quaternion = the Vehicle absolute transformation (CMatrix4 copy,
// quaternion::operator=), then quaternion::set(0, 0, 1.5707964f) * it.
std::array<float, 4> retailCharacterSeatRotation(const std::array<float, 16> &vehicleAbsolute);
// 0x2f4ab2..0x2f4b7c / 0x2f4bd4..0x2f4c6e: side = isLowVehicle ? 111 : 118, ahead = isLowVehicle ? 11 : 21;
// the right side negates GetRight (`adds rN, rN, #0x80000000`); position = (side * right + door) + ahead * front.
std::array<float, 3> retailCharacterSeatPosition(bool left, bool lowVehicle, const std::array<float, 3> &door,
                                                 const std::array<float, 3> &right, const std::array<float, 3> &front);

// What the part borrows. Each function resolves the current owner at the call, as the original resolves
// its singleton; all outlive the part.
struct RetailWorldPlayerScriptOwners {
    std::function<RetailPlayerObject *()> player;                       // PlayerTest::GetPlayer 0x300dc9
    std::function<bool()> inCinematic;                                  // ScriptManager::isInCinematic 0x33d04d
    std::function<bool()> blockingCommandsSkipped;                      // ScriptManager +0x14 > 0 (0x33d03d)
    std::function<RetailControlManager &()> controls;                   // Application +0x48 CControlManager
    std::function<RetailEventManager &()> events;                       // Application +0x38 EventManager
    RetailCameraManager &camera;                                        // CameraManager::getInstance 0x332539
    std::function<RetailPlayerCameraHost &()> cameraHost;               // its RetailCameraHost (OG-173 / K24)
    RetailRandom48 &random;                                             // libc lrand48
    // OG-318: ScriptManager::getInstance 0x33d361 (the application ScriptManager; NULL: unbound) and the K29 host
    // of its playerDrives callees (+0x34 AnimObject::SetAnim, MenuManager::setText). Optional: playerDrives
    // throws when either is unbound.
    std::function<RetailScriptManager *()> scriptManager = {};
    std::function<RetailScriptManagerHost *()> scriptManagerHost = {};
};

class RetailWorldPlayerScript final : public RetailPlayerScriptPart {
  public:
    explicit RetailWorldPlayerScript(const RetailWorldPlayerScriptOwners &owners);
    RetailWorldPlayerScript(const RetailWorldPlayerScript &) = delete;
    RetailWorldPlayerScript &operator=(const RetailWorldPlayerScript &) = delete;

    RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord vehicle) override;
    bool isInCinematic() override;
    bool areBlockingCommandsSkipped() override;
    void playerDrives(RetailPlayerObjectWord vehicle) override;
    void lockControls() override;
    void unlockControls() override;
    void enterCar(bool changeCamera) override;
    void exitCar(bool restoreCamera) override;
    void cameraFollowPlayer() override;
    void cameraGoBehind(RetailPlayerObjectWord object) override;
    void cameraGoToSide(bool left) override;
    void setTouchScreenInputs(bool enabled) override;
    void raisePlayerEvent(std::int32_t id) override;
    void setAnimation(RetailPlayerObjectWord actor, std::int32_t id, float speed, bool loop, bool force,
                      bool mirror) override;
    void positionInVehicle(bool left) override;
    void justStoleCar(RetailPlayerObjectWord vehicle) override;
    std::uint32_t lrand48() override;
    void initPhysicAttributes(std::uint16_t material, std::uint16_t triangle,
                              const std::array<float, 3> &position) override;

  private:
    RetailPlayerObject &requirePlayer(const char *caller) const;
    RetailLevelObject &requireObject(RetailPlayerObjectWord word, const char *caller) const;
    RetailVehicle &requireVehicle(RetailPlayerObjectWord word, const char *caller) const;
    RetailCharacter &requireCharacter(RetailPlayerObjectWord word, const char *caller) const;

    RetailWorldPlayerScriptOwners o;
};
