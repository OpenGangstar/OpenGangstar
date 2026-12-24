#pragma once

#include "retail_mission.h"
#include "retail_player_object_word.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

// PlayerTest car interaction (src/game/ai/PlayerTest.cpp, every function `matched`): the +372
// car state machine and the functions that move it. The evidence and the state table are in
// SCRIPT_VM.md ("PlayerTest +372 car state (OG-140)").
//
// +372 (unknown372) values. Only MovingOut = 7 has an original name
// (playertest::PlayerCarState::ePlayerCarState); the others are described by the code that
// stores or handles them.
namespace RetailPlayerCarState {
constexpr int32_t none = 0;          // on foot, or seated (flags240 0x400 tells which)
constexpr int32_t atDoor = 1;        // onTargetReached 0x3017b1: the walk to the door finished
constexpr int32_t openingDoor = 2;   // car_open_door (anim 22 left / 23 right) is playing
constexpr int32_t enter = 3;         // start car_enter_car_low/hi
constexpr int32_t entering = 4;      // car_enter_car (9..12), then car_close_door_from_inside (1..4)
constexpr int32_t entered = 5;       // close-door anim finished; next update calls enterCar
constexpr int32_t exitDoor = 6;      // stopDriving(6): open the door from inside and play car_exit
constexpr int32_t movingOut = 7;     // MovingOut: next update calls finishedStopDriving
constexpr int32_t exiting = 8;       // car_exit_low/hi (13..16) is playing
constexpr int32_t jumpOut = 9;       // stopDriving(6) above 18 speed: jump out (anim 7)
constexpr int32_t jumpingOut = 10;   // anim 7/8 is playing
constexpr int32_t jumpedOut = 11;    // next update calls finishedStopDriving
constexpr int32_t pullDriver = 12;   // open-door anim finished with a driver in the car
constexpr int32_t throwingDriver = 13; // the throw/eject animations are playing
constexpr int32_t thrownOut = 14;    // Character.cpp:2510 stopDriving(14): the player is thrown out
constexpr int32_t beingThrown = 15;  // anim 30..33 is playing
constexpr int32_t thrownDone = 16;   // next update calls finishedStopDriving (camera mode 0)
}

// PlayerTest +324 (unknown324): the door dummy node, the Vehicle's leftDoor (+316) or rightDoor (+320).
enum class RetailPlayerDoor { none, left, right };

// Vehicle fields that the pure accessors read (Vehicle.cpp, matched): getEnterAnim +0x11c,
// getExitAnim +0x120, getCloseDoorAnim +0x124, isDoorClosed/isDoorOpened +0x3ea/+0x3eb, the driver
// +0x2b8 (setDriver 0x308e49), entryAnimationScale +308, doorAnimationScale +312, immobilized +1006.
struct RetailPlayerVehicleFields {
    std::string enterAnim, exitAnim, closeDoorAnim;
    bool leftDoorClosed = true, rightDoorClosed = true;
    RetailPlayerObjectWord driver; // Vehicle +0x2b8 (Character*)
    float entryAnimationScale = 1.f, doorAnimationScale = 1.f;
    bool immobilized = false;
};

// Vehicle::isLowVehicle 0x308ef1's test: strcmp("car_enter_car_low", getEnterAnim()) == 0 over the
// enterAnim word (+284) that Vehicle::Load 0x310078 copies from the Structs::Car text +108. OG-269: the
// one owner of the comparison for the field copies (retailVehicleIsLow) and the Car record
// (city_assets' opening clip choice); RetailVehicle::isLowVehicle (OG-252) is the native body.
bool retailVehicleEnterAnimIsLow(std::string_view enterAnim);
// Vehicle::isLowVehicle 0x308ef1 (enterAnim == "car_enter_car_low") and the per-type animation
// accessors 0x308f1d..0x309013.
bool retailVehicleIsLow(const RetailPlayerVehicleFields& vehicle);
int32_t retailVehicleSeatedAnimation(const RetailPlayerVehicleFields& vehicle);
int32_t retailVehicleLeftThrowAnimation(const RetailPlayerVehicleFields& vehicle);
int32_t retailVehicleLeftThrownAnimation(const RetailPlayerVehicleFields& vehicle);
int32_t retailVehicleLeftEjectAnimation(const RetailPlayerVehicleFields& vehicle);
// PlayerTest::getCarAnimName 0x301101.
int32_t retailPlayerCarAnimation(std::string_view name, bool left);

// The LevelObject const* destination of PlayerTest::teleportTo 0x304895: the values its four virtual
// reads return. For the script targets (Transformation: marker type 10, checkpoints 6 / 13):
// GetRotation vt+0x34 0x307805 and GetPosition vt+0x30 0x30783d return its own rotation and position
// fields; GetMatID vt+0x28 / GetTriID vt+0x2c (Transformation.cpp:74/79) the authored
// Structs::Marker +72 / +76 ids Transformation::Load stored (both 0 above 59999). The reads have no
// side effect.
struct RetailPlayerTeleportTarget {
    std::array<float, 4> rotation{0.f, 0.f, 0.f, 1.f}; // irr::core::quaternion X, Y, Z, W
    std::array<float, 3> position{};
    uint16_t material = 0, triangle = 0;
};

// The original reaches a null pointer: the retail process faults (SIGSEGV). Native code never
// continues past such a point; the caller receives this error with the faulting callee.
struct RetailPlayerNullDereference : std::logic_error {
    using std::logic_error::logic_error;
};

struct RetailPlayer;

// Every world callee of the ported functions, named after the original. A method that the
// original reaches through several calls lists them in order.
class RetailPlayerHost {
public:
    virtual ~RetailPlayerHost() = default;
    virtual RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord vehicle) = 0; // field reads, no call

    virtual bool isInCinematic() = 0;                          // ScriptManager::isInCinematic 0x33d04d
    virtual bool areBlockingCommandsSkipped() = 0;             // ScriptManager::areBlockingCommandsSkipped
    virtual void playerDrives(RetailPlayerObjectWord vehicle) = 0; // ScriptManager::playerDrives 0x33d141
    virtual void lockControls() = 0;                           // CControlManager::lock 0x32d1bd
    virtual void unlockControls() = 0;                         // CControlManager::unlock 0x32d445
    virtual void enterCar(bool changeCamera) = 0;              // CControlManager::enterCar (calls startDriving)
    virtual void exitCar(bool restoreCamera) = 0;              // CControlManager::exitCar
    virtual void switchHudWeapon() = 0;                        // CHudManager::switchWeapon() 0x3238ad
    virtual void cameraFollowPlayer() = 0;                     // CameraManager::enterMode(0, player, 0, 1)
    // CameraManager::goBehind 0x332201 of +368. PlayerTest::initDriving 0x301911 passes +368 = +312
    // unchecked, so nullopt is the original NULL: FollowCamera::goBehind 0x3339bd returns on it and
    // CameraManager::goBehind still starts its 0.3 s transitions (RetailCameraManager::goBehind of
    // retailCameraNull).
    virtual void cameraGoBehind(RetailPlayerObjectWord vehicle) = 0;
    virtual void cameraGoToSide(bool left) = 0;                // CameraManager::goToSide
    virtual void setTouchScreenInputs(bool enabled) = 0;       // CameraManager::setTouchScreenInputs
    virtual void raisePlayerEvent(int32_t id) = 0;             // EventManager::raise(EvPlayer(id)) 0x35494d
    virtual void playSound(int32_t sound, bool loop) = 0;      // SoundManager +140 = 1, playEx, +140 = 0
    virtual void stopSound(int32_t sound) = 0;                 // SoundManager::stop(sound, -1, 0)
    virtual void setDoorVehicle(RetailPlayerObjectWord vehicle) = 0; // GS3DStuff::s_vehicle store

    virtual bool switchCombatAnimation() = 0;                  // Character::switchCombatAnimation 0x2f517d
    virtual bool isCurrentAnimation(int32_t id) = 0;           // Character::isCurrentAnimation
    virtual int32_t specificAnimation(int32_t id) = 0;         // Character::getSpecificAnimation
    // Character::setAnimation (virtual) on the player (actor empty) or on another Character.
    virtual void setAnimation(RetailPlayerObjectWord actor, int32_t id, float speed, bool loop,
                              bool force, bool mirror) = 0;
    virtual void setAnim(int32_t id, bool loop, bool force, bool mirror, float speed) = 0; // PlayerTest::setAnim 0x3018d1
    virtual void removeCollisions() = 0;                       // Character::removeCollisions
    virtual void resetCollisions() = 0;                        // Character::resetCollisions
    virtual void positionInVehicle(bool left) = 0;             // Character::positionInVehicle
    // ISceneNode::getAbsolutePosition(door), Character::SetPosition.
    virtual void moveToDoor(RetailPlayerObjectWord vehicle, RetailPlayerDoor door) = 0;
    // LevelObject::GetPosition twice, b2Body::SetXForm(position / 100, 0).
    virtual void syncBodyToPosition() = 0;
    // LevelObject::GetRight(vehicle): Character::facing = -right.
    virtual void faceAwayFromVehicleRight(RetailPlayerObjectWord vehicle) = 0;
    // ISceneNode::getAbsoluteTransformation, rotationFromTo(up, node Z), LevelObject::GetRotation,
    // LevelObject::SetRotation(rotation * current).
    virtual void alignRotationToSceneUp() = 0;
    // LevelObject::GetRotation(vehicle), ISceneNode::setRotation(vehicle rotation * (0, 0, pi/2)).
    virtual void rotateSceneToVehicle(RetailPlayerObjectWord vehicle) = 0;
    virtual void copyVehiclePhysicInfo(RetailPlayerObjectWord vehicle) = 0; // PhysicAttributes::SetPhysicInfo
    virtual void setTarget(bool changeCamera) = 0;             // PlayerTest::_SetTarget(0, changeCamera)
    virtual int32_t ambientSound() = 0;                        // PlayerTest::getAmbientSound 0x300e0d
    virtual void showWeapon(bool visible) = 0;                 // PlayerTest::getWeapon, Weapon::show/hide
    // PlayerTest::getWeapon, Weapon::getWeaponType, WeaponManager::isWeaponUsableFromVehicle.
    virtual bool weaponUsableFromVehicle() = 0;
    // OG-639: each is the whole body: the +0xf0 bit 0x800 store (RetailPlayerObject::hideMesh on its Character word,
    // CityPlayerCarHost through CityPlayback::playerTestHideMesh on CityRender's two copies) and the scene node's setVisible.
    virtual void hideMesh() = 0;                               // PlayerTest::hideMesh 0x300d85
    virtual void showMesh() = 0;                               // PlayerTest::showMesh 0x301595
    virtual void justStoleCar(RetailPlayerObjectWord vehicle) = 0; // PlayerTest::justStoleCar 0x301759
    // PlayerTest::setVehicle 0x301f01 after its Character::setVehicle store (the native field).
    virtual void setVehicle(RetailPlayerObjectWord vehicle) = 0;
    virtual uint32_t lrand48() = 0;
    virtual int32_t metatype(RetailPlayerObjectWord object) = 0;   // LevelObject::GetMetatype 0x316a51

    virtual void immobilize(RetailPlayerObjectWord vehicle) = 0;   // Vehicle::immobilize 0x30a231
    virtual void mobilize(RetailPlayerObjectWord vehicle) = 0;     // Vehicle::mobilize 0x30a3e5
    virtual void openDoor(RetailPlayerObjectWord vehicle, bool left) = 0;           // 0x313a7d
    virtual void openDoorFromInside(RetailPlayerObjectWord vehicle, bool left) = 0; // 0x3139f9
    virtual void closeDoor(RetailPlayerObjectWord vehicle, bool left) = 0;          // 0x30a58d
    // LevelObject::GetPosition, Vehicle::getNearestDoorDummy 0x30b22d.
    virtual RetailPlayerDoor nearestDoor(RetailPlayerObjectWord vehicle) = 0;
    virtual void setDriverToPlayer(RetailPlayerObjectWord vehicle) = 0; // Vehicle::setDriver(player)
    virtual void vehicleStartDriving(RetailPlayerObjectWord vehicle) = 0; // Vehicle::startDriving 0x311149
    virtual void vehicleStopDriving(RetailPlayerObjectWord vehicle) = 0;  // Vehicle::stopDriving
    virtual float vehicleSpeed(RetailPlayerObjectWord vehicle) = 0;       // Vehicle::GetSpeed

    // ---- OG-179: the callees PlayerTest::teleportTo 0x304895 and ResetPlayerTest 0x3013bd add
    virtual void vehicleStop(RetailPlayerObjectWord vehicle) = 0;  // Vehicle vt+0x70 Vehicle::Stop 0x309ead
    virtual void clearDoorVehicle() = 0;                       // GS3DStuff::s_vehicle = 0
    // LevelObject::GetFront (vt+0x3c) of the player, stored into PlayerTest facing (Character +0x38).
    virtual void storeFacingFromFront() = 0;
    virtual void setCameraOffset(const std::array<float, 3>& offset) = 0; // Character::setCameraOffset 0x2f1771
    virtual void hudWalking() = 0;                             // CHudManager::walking 0x323b01
    // sceneNode (PlayerTest +0x14) vt+0xac ISceneNode::setRotation(quaternion).
    virtual void setSceneRotation(const std::array<float, 4>& rotation) = 0;
    virtual void setPosition(const std::array<float, 3>& position) = 0; // Character::SetPosition 0x2f2c61 (vt+0x40)
    virtual std::array<float, 3> position() = 0;              // LevelObject::GetPosition (vt+0x30) of the player
    // physicAttributes (PlayerTest +0x1c) PhysicAttributes::Init 0x3200f9(material, triangle, position).
    virtual void initPhysicAttributes(uint16_t material, uint16_t triangle, const std::array<float, 3>& position) = 0;

    // ---- OG-594: the callees PlayerTest::moveTo 0x302361, onTargetCancelled 0x301569 and PlayerTest::Update's
    // move-to block (0x3052cc..0x305354) add. A host that does not answer one throws `unbound host: <callee>` (OG-602:
    // CityRender's CityPlayerCarHost answers all nine).
    // EventManager::raise 0x35494d(EvNPCVehicle(id, vehicle)): the stack event {vtable, type 19, +8 id, +12 vehicle}
    // Update builds at 0x3052f4..0x30531c, then its destructor.
    virtual void raiseNpcVehicleEvent(int32_t id, RetailPlayerObjectWord vehicle);
    virtual bool vehicleIsDead(RetailPlayerObjectWord vehicle);       // Vehicle vt+0x54 isDead 0x307b71
    virtual void stop();                                              // PlayerTest vt+0xc (PlayerTest::Stop 0x301a3d)
    // ISceneNode vt+0xb8 getAbsolutePosition of the Vehicle's door dummy: +316 (left) or +320 (right).
    virtual std::array<float, 3> doorPosition(RetailPlayerObjectWord vehicle, RetailPlayerDoor door);
    // Vehicle::isDoorClear 0x30a731(left, PlayerTest +184: the player's collisionBody).
    virtual bool isDoorClear(RetailPlayerObjectWord vehicle, bool left);
    // ISceneNode vt+0x38 getAbsoluteTransformation of the door dummy, copied (CMatrix4(m, EM4CONST_COPY)
    // 0x1ceb29), then its elements 4, 5, 6 (the front row moveTo reads).
    virtual std::array<float, 3> doorFront(RetailPlayerObjectWord vehicle, RetailPlayerDoor door);
    virtual void setDestination(const std::array<float, 3>& destination); // Character destination (PlayerTest +0x60)
    virtual std::array<float, 3> adjustedDestination();               // Character adjustedDestination (+0x6c)
    // PlayerTest::orientTowards 0x302241(direction), the vector passed by value.
    virtual bool orientTowards(const std::array<float, 3>& direction);
    // OG-603: PlayerTest::moveTo 0x302361 as the Update move-to block calls it (0x3056ea `bl`, the +368 Vehicle).
    // The default runs the one body, `player.moveTo(*this, vehicle)`. A host whose Vehicle words (and so the door
    // reads) belong to another owner routes the call there: the canonical Player's CarHost sends it to
    // RetailPlayerObjectHost::moveTo, which the world session answers with this same body (RetailPlayerObject::
    // moveToVehicle over the K05 door reads).
    virtual bool runMoveTo(RetailPlayer& player, RetailPlayerObjectWord vehicle);
};

// The Character words the car functions share with the rest of the Character (OG-158). A
// standalone RetailPlayer owns them; the canonical RetailPlayerObject binds them to its ONE
// Character state (movement flags, animation clock, exit-pending byte), so there is no second copy.
struct RetailPlayerCharacterWords {
    uint32_t& flags240;          // Character +0xec movementFlags
    int32_t& currentAnimation;   // Character +0x7c
    int32_t& nextAnimation;      // Character +0xf4
    float& animationSpeed;       // Character +0x90
    bool& unknown260;            // Character +0x100 (collisions to reset after the exit)
};

// PlayerTest::switchAnim 0x303bb9 cases 54/58/63/96 and 190/193/198/204/207/212 (PlayerTest.cpp:800-810),
// which call Character::ready / setAnimation(getSpecificAnimation(165)). A standalone RetailPlayer
// leaves them to the native Character (OG-140); the canonical RetailPlayerObject binds them.
class RetailPlayerCombatCases {
public:
    virtual ~RetailPlayerCombatCases() = default;
    virtual void switchAnimCombatCase(int32_t animation) = 0;
};

// The PlayerTest fields these functions read and store. +312 and +368 are the Script VM's
// RetailPlayerScriptState (the WaitCheckpoint tail stores both), referenced by `script`.
struct RetailPlayer {
    static constexpr uint32_t inVehicleFlag = 0x400u, moveToTargetFlag = 0x1000u, flag200 = 0x200u,
                              driverEjectFlag = 0x80000u;
    // Character::die 0x2f2d95: +0xf0 bit 0x2000 while a death clip (86 / 175) plays or waits; its end
    // (switchCombatAnimation 0x2f517d) turns it into 0x4000, dead, which alone starts the failure (updateScripts).
    static constexpr uint32_t dyingFlag = 0x2000u, deadFlag = 0x4000u;
    static constexpr bool isDeathClip(int32_t id) { return id == 86 || id == 175; }
    // OG-639: +0xf0 bit 0x800, stored only by PlayerTest::hideMesh 0x300d85 (orr) / showMesh 0x301595 (and 0xfffff7ff),
    // which the host's hideMesh / showMesh are (startDriving 0x303b26 / stopDriving 0x3047cc call them here); zeroed with
    // the whole word by PlayerTest::Respawn 0x304a2e and Character::init 0x2f1728. Character::setAnimation 0x2f1dba and
    // setNextAnimation 0x2f1f40 refuse while it is set.
    static constexpr uint32_t meshHiddenFlag = 0x800u;
    RetailPlayer() : RetailPlayer(RetailPlayerCharacterWords{owned.flags240, owned.currentAnimation,
                                                             owned.nextAnimation, owned.animationSpeed,
                                                             owned.unknown260}) {}
    // Binds the shared Character words to an existing Character's storage (which must outlive this).
    explicit RetailPlayer(RetailPlayerCharacterWords words)
        : flags240(words.flags240), currentAnimation(words.currentAnimation), nextAnimation(words.nextAnimation),
          animationSpeed(words.animationSpeed), unknown260(words.unknown260) {}
    RetailPlayer(const RetailPlayer&) = delete;
    RetailPlayer& operator=(const RetailPlayer&) = delete;

private:
    struct Owned {
        uint32_t flags240 = 0;
        int32_t currentAnimation = -1, nextAnimation = -1;
        float animationSpeed = 1.f;
        bool unknown260 = false;
    } owned;

public:
    RetailPlayerScriptState* script = nullptr; // +312 nearVehicle, +368 moveToTarget
    RetailPlayerCombatCases* combatCases = nullptr; // OG-158: switchAnim's two combat/idle case groups
    int32_t carState = RetailPlayerCarState::none; // +372
    RetailPlayerDoor door = RetailPlayerDoor::none; // +324
    RetailPlayerObjectWord vehicle;          // Character::vehicle (Character +0xbc)
    uint32_t& flags240;                      // Character movement flags
    int32_t& currentAnimation;               // Character +0x7c
    int32_t& nextAnimation;                  // Character +0xf4
    float& animationSpeed;                   // Character +0x90
    bool vehicleVisibleInCinematic = true;   // +376
    bool unknown377 = false;                 // +377 (initDriving's argument)
    bool combatMode = false;                 // +356
    bool& unknown260;                        // Character +256 (collisions to reset after the exit)

    // PlayerTest::Update 0x304ec9 (PlayerTest.cpp:1913): the car-interaction dispatch.
    void update(RetailPlayerHost& host);
    void updateCarInteraction(RetailPlayerHost& host);   // 0x30406d
    void switchAnim(RetailPlayerHost& host);             // 0x303bb9
    void stopDriving(RetailPlayerHost& host, int32_t state, bool left); // 0x304701
    void finishedStopDriving(RetailPlayerHost& host);    // 0x301df9
    void initDriving(RetailPlayerHost& host, bool value);  // 0x301911
    void startDriving(RetailPlayerHost& host);           // 0x303ab9
    void onTargetReached(RetailPlayerHost& host);        // 0x3017b1
    // ScriptManager::moveObject 0x33f0f9 vehicle branch (ScriptManager.cpp:1888-1895).
    void moveIntoVehicle(RetailPlayerHost& host, RetailPlayerObjectWord vehicle);
    // OG-179: PlayerTest::teleportTo 0x304895 (PlayerTest.cpp:1147), the ScriptManager::moveObject
    // target that is not a vehicle; ResetPlayerTest 0x3013bd (PlayerTest.cpp:401);
    // PlayerTest::getVehicle 0x301231 (both interfaces' getVehicle reach it); and
    // Character::setNextAnimation(int, int, bool, bool, bool) 0x2f1f35 on these Character words.
    void teleportTo(RetailPlayerHost& host, const RetailPlayerTeleportTarget& destination);
    void resetPlayerTest(RetailPlayerHost& host);
    RetailPlayerObjectWord getVehicle(RetailPlayerHost& host) const;
    void setNextAnimation(int32_t id);
    // OG-466: Vehicle::disable 0x310fa9's PlayerTest statements for the car `car` being disabled (a retry's
    // Script::rewind, vt+0x78 at 0x339afa). Returns true when the caller owes CameraManager::enterMode(0, player,
    // 0.3f, 0) (0x3110c0: the player held the car without the seat bit, mid-exit).
    bool vehicleDisabled(RetailPlayerHost& host, RetailPlayerObjectWord car);
    // OG-545: the PlayerTest +368 (moveToTarget) writers a Vehicle reaches. PlayerTest::initMoveTo 0x300dc1 (`movs r3,
    // #0xb8; lsls r3, #1; str r1, [r0, r3]`: +368 = vehicle); PlayerTest::stopMoving 0x3019c9 (flags240 bit 2: setAnim(
    // getSpecificAnimation(198)), else bit 1: setAnim(getSpecificAnimation(212)), loop false, force true, mirror
    // false, speed 2.0f fast / 1.0f; then flags240 re-read and = (flags240 asr 8) lsl 8 | 1); and ~Vehicle 0x311674..
    // 0x31168e, the statements RetailVehicleHost::playerStopMovingTo stands for once the caller found +368 == the
    // destroyed car (0x3114ee): initMoveTo(0), stopMoving(false), flags240 &= 0xffffefff (moveToTargetFlag).
    void initMoveTo(RetailPlayerObjectWord vehicle);
    void stopMoving(RetailPlayerHost& host, bool fast);
    void stopMovingTo(RetailPlayerHost& host);
    // OG-594: the +368 consumer. PlayerTest::moveTo 0x302361 (PlayerTest.cpp:1073): picks the door (+324) the walk
    // goes to, starts the run (anim 188) toward it, or within 30 cm plays 165 and faces away from the door's front
    // row; no clear door falls back to initDriving(true). Returns what the original returns (true: arrived).
    // PlayerTest::onTargetCancelled 0x301569. updateMoveTo is PlayerTest::Update's move-to block 0x3052cc..0x305354
    // (PlayerTest.cpp:1897-1912), which precedes the +372 dispatch `update` runs; its moveTo call goes through
    // RetailPlayerHost::runMoveTo. OG-603: RetailPlayerObject::update runs this block (no second copy).
    bool moveTo(RetailPlayerHost& host, RetailPlayerObjectWord vehicle);
    void onTargetCancelled(RetailPlayerHost& host);
    void updateMoveTo(RetailPlayerHost& host);

    RetailPlayerObjectWord& nearVehicle() { return scriptState().nearVehicle; }
    RetailPlayerObjectWord& moveToTarget() { return scriptState().moveToTarget; }

private:
    RetailPlayerScriptState& scriptState();
    RetailPlayerObjectWord require(RetailPlayerObjectWord object, const char* callee) const;
};

// A native car-door animation, observed once per frame, feeding the original transitions.
// The native animation plays these clips in order; each phase is one original animation:
//   opening  = car_open_door_<side>          (PlayerTest anim 22 left / 23 right, +372 = 2)
//   entering = car_enter_car_<low|hi>_<side> (anims 9..12, +372 = 4)
//   closing  = car_close_door_from_inside_*  (anims 1..4, +372 = 4)
//   exiting  = car_exit_<low|hi>_<side>      (anims 13..16, +372 = 8)
enum class RetailPlayerDoorPhase { onFoot, opening, entering, closing, seated, exiting };

struct RetailPlayerDoorObservation {
    RetailPlayerDoorPhase phase = RetailPlayerDoorPhase::onFoot;
    RetailPlayerObjectWord vehicle;                  // the car the animation uses
    RetailPlayerDoor door = RetailPlayerDoor::none;  // the door the animation uses
    // GS3DStuff::checkVehicleProximity 0x2dc715: `vehicle` is the nearest car in range with a
    // clear door (and the player is not near a shop).
    bool vehicleInProximity = false;
    // OG-602: the walk to the door is PlayerTest's (the caller runs RetailPlayer::updateMoveTo, PlayerTest::Update's
    // move-to block, before this frame): the enter press is initDriving(true) alone, and the door animation starts from
    // updateCarInteraction case 1 after the walk's onTargetReached. False: the native door animation starts at the press
    // and the feed's onFoot step stands for the press and the walk (initDriving, onTargetReached, case 1 at once).
    bool walkToDoor = false;
    // OG-602 (walkToDoor only): COnFootControlHandler's car button reached handleEnterCarPressed 0x32e5d9 this frame.
    bool enterPressed = false;
    // OG-627: the caller runs GS3DStuff::checkVehicleProximity 0x2dc715 itself where GS3DStuff::update calls it
    // (0x2e0c00, after the physics loop), so the frame makes no end-of-frame +312 store of its own. PlayerTest::Update
    // 0x304ec9 stores no +312 (it only reads it, 0x304fec / 0x3052fe / 0x305336); the feed's tail store stands for
    // checkVehicleProximity's (0x2dc8a4 NULL, 0x2dc928 the car). vehicleInProximity must then be false (frame throws).
    // False (the default): the feed's frame ends with that store, as before.
    bool callerChecksVehicleProximity = false;
    // OG-636: PlayerTest::Update 0x304f92's test of +0xf0 bit 0x800 (hideMesh: sniping, or seated) as the caller models it
    // (CityPlayback::playerTestMeshHidden). Set, the hidden-mesh path goes on to CControlManager::update 0x304fc2 without
    // the +372 dispatch 0x305354 (updateCarInteraction 0x3054b2 / finishedStopDriving 0x30549e). The frame asks it at
    // each dispatch it runs, its in-frame catch-up dispatches included: the bit flips inside the frame (case 5's
    // enterCar -> startDriving -> hideMesh; the exit step's stopDriving -> showMesh). Empty (the default): every dispatch
    // runs, as before OG-636.
    std::function<bool()> meshHidden;
};

// OG-602: PlayerTest::orientTowards 0x302241's arithmetic, shared by the hosts that own the player's scene node (each
// applies the turn to its own node). `right` is GetRight (vt+0x38), `direction` the argument after
// vector3d::normalize 0x20a2d1, `unknown336` PlayerTest +336 (the seconds since the last Update, stored at 0x3051c2).
// dot = (r.x * n.x + r.y * n.y) + r.z * n.z; angle = dot * (700.0f * +336) (0x3022a6..0x3022b0) * -DEGTORAD
// (0xbc8efa35), the Z angle of the quaternion setRotation multiplies the node's rotation by; aligned = dot < 0.01f && dot > -0.01f
// (0x302312..0x302338), the return value.
struct RetailPlayerOrientTurn {
    float dot = 0.f;
    float angle = 0.f; // radians
    bool aligned = false;
};
RetailPlayerOrientTurn retailPlayerOrientTurn(const std::array<float, 3>& right, const std::array<float, 3>& direction,
                                              float unknown336);

// OG-622: PlayerTest::move 0x3026b9 (the stick's run) over its words and callees. PlayerTest is a Character at +4, so the
// ARM's PlayerTest offsets are Character's + 4 (+0xf0 is Character +0xec, movementFlags).
// OG-643: both PlayerTests run it: CityRender's (CityPlayerMoveHost) and the retail session's (RetailPlayerObject::move).
// Host inventory: K07 (the player's animation side; vulkan.cpp's CityRender answers it through CityPlayback).
class RetailPlayerMoveHost {
public:
    using Vector = std::array<float, 3>;
    virtual ~RetailPlayerMoveHost() = default;
    virtual int32_t currentAnimation() = 0;          // +0x80
    virtual int32_t carState() = 0;                  // +372
    virtual int32_t speedMultiplier() = 0;           // +0x9c, the int Character::setAnimation 0x2f1e14 multiplies too
    virtual void setAnimationRate(float rate) = 0;   // +0x94
    virtual bool groundIsWater() = 0;                // the PhysicInfo's buffer == PhysicAttributes::MATERIAL_TYPE_WATER
    virtual bool weaponIsRocket() = 0;               // getWeapon() && getWeaponType() == 7
    virtual bool targetLocked() = 0;                 // +0x162
    virtual std::optional<Vector> targetPosition() = 0; // +0x108's GetPosition; none: NULL (read again after setAnim)
    virtual Vector position() = 0;                   // GetPosition
    // GetPosition() - CameraManager::getPosition(), or target - GetPosition() with +0x108 set (locked or not).
    virtual Vector moveBasis() = 0;
    virtual Vector front() = 0;                      // LevelObject::GetFront 0x31782d
    virtual Vector right() = 0;                      // LevelObject::GetRight 0x317855
    // The scene math is the host's (retail_scene.h, retail_actor_heading.h, retail_vehicle.h: their headers need Box2D,
    // which this library is built without).
    // Scene node vt+0xac setRotation(vt+0xa8 getRotation() * quaternion(0, 0, radians)) (0x2185c9, 0x24eb35).
    virtual void turnNode(float radians) = 0;
    // quaternion(0, 0, radians) * GetFront() (0x2185c9, 0x251d99).
    virtual Vector turnedFront(float radians) = 0;
    virtual Vector normalize(const Vector& vector) = 0; // vector3d::normalize 0x20a2d1
    virtual int32_t specificAnimation(int32_t request) = 0; // Character::getSpecificAnimation 0x2f1a31
    // PlayerTest::setAnim 0x3018d1.
    virtual void setAnim(int32_t id, bool loop, bool rootMotion, bool mirror, float speed) = 0;
    virtual void playCurAnimFromStart() = 0;         // 0x3010d5: the cursor (+0x90) = 0
    virtual uint32_t& flags240() = 0;                // +0xf0
    virtual float& unknown308() = 0;                 // +308 (0x134): the camera offset's weight, up to 200 / 625
    virtual float unknown336() = 0;                  // +336 (0x150): the last Update's seconds
    virtual Vector& cameraOffset() = 0;              // +0x54
    virtual Vector& facing() = 0;                    // +0x3c
    // +0x165 (unknown357), cleared at 0x3026fe. Only the constructor stores to it besides and nothing reads it, so a host
    // without the word (CityRender's) lets the store go to this one.
    virtual bool& unknown357() { return ownUnknown357; }

private:
    bool ownUnknown357 = false;
};
// The stick's move: `direction` in radians (0 forward, counterclockwise), `magnitude` 0..1. False: 0x3026d4 / 0x3026e6
// returned before anything was stored (an animation canAnimationBeInterrupted refuses, or +372 14 / 15).
bool retailPlayerMove(RetailPlayerMoveHost& host, float direction, float magnitude);
// PlayerTest::stopMoving 0x3019c9's body, RetailPlayer::stopMoving's too (OG-545): `specific` is getSpecificAnimation,
// `setAnim` PlayerTest::setAnim (id, loop, root motion, mirror, speed).
void retailPlayerStopMoving(uint32_t& flags240, bool fast, const std::function<int32_t(int32_t)>& specific,
                            const std::function<void(int32_t, bool, bool, bool, float)>& setAnim);
// The mode byte store of stopMoving (0x3019e0) and Character::Stop 0x2f1d3d: +0xf0 = ((int)+0xf0 >> 8) << 8 | mode.
uint32_t retailPlayerMovementMode(uint32_t flags240, uint32_t mode);

// OG-643: the other PlayerTest animation bodies the two players share, over their own words.
using RetailPlayerSpecificAnimation = std::function<int32_t(int32_t)>; // Character::getSpecificAnimation 0x2f1a31
// Character::setAnimation 0x2f1d91 (vt+0xa0): id, speed, loop, root motion, directional; true when it accepted.
using RetailPlayerSetAnimation = std::function<bool(int32_t, float, bool, bool, bool)>;
// PlayerTest::setAnim 0x3018d1: setAnimation, then, when it accepted and the AnimationInfo has a root node (+0xac), the
// node's getPosition X / Y into the root cache (0x3018fa..0x301908). `cachedRoot` is Character +0x44..+0x4c, the word
// Character::updateAnimation 0x2f351c / 0x2f3526 measures the next root step from; Z stays. `rootPosition`: none for NULL.
void retailPlayerSetAnim(int32_t id, bool loop, bool rootMotion, bool directional, float speed,
                         const RetailPlayerSetAnimation& setAnimation,
                         const std::function<std::optional<std::array<float, 3>>()>& rootPosition,
                         std::array<float, 3>& cachedRoot);
// Character::Stop 0x2f1d3d: mode 1, then setAnimation(getSpecificAnimation(212)) without loop or root motion.
void retailCharacterStop(uint32_t& flags240, const RetailPlayerSpecificAnimation& specific,
                         const RetailPlayerSetAnimation& setAnimation);
// PlayerTest::switchAnim's cases for the ended 54 / 58 / 63 / 96 (0x303dcc) and the ended stop clips 190 / 193 / 198 / 204 /
// 207 / 212 (0x303eee), without the common tail 0x303cac: the idle getSpecificAnimation(165) and Character::ready
// 0x2f26ad(1.0f) with combatMode (+0x164) or, after a stop clip, targetLocked (+0x162).
void retailPlayerSwitchAnimToIdle(int32_t endedAnimation, bool combatMode, bool targetLocked,
                                  const RetailPlayerSpecificAnimation& specific,
                                  const RetailPlayerSetAnimation& setAnimation, const std::function<void(float)>& ready);
// PlayerTest::Respawn's tail 0x304bbc..0x304bd6: setAnimation(-1), setAnimation(165), +0xf8 = -1.
void retailPlayerRespawnAnimation(const RetailPlayerSetAnimation& setAnimation, int32_t& nextAnimation);

// One GS3DStuff::update 0x2e078d frame, in its order (GS3DStuff.cpp:2614-2644):
//   PlayerTest::Update: the +372 dispatch (update), then updateAnim -> switchAnim when an
//   animation ends (a phase change), then CControlManager::update input (initDriving on the
//   enter press, CDrivingControlHandler's stopDriving(6) on the exit press);
//   then checkVehicleProximity (+312) when +372 == 0 and the player is not in a vehicle (OG-627: not with
//   callerChecksVehicleProximity, whose caller runs it after its world step).
// OG-602: with walkToDoor the caller runs RetailPlayer::updateMoveTo (the move-to block, which precedes the dispatch)
// before each frame, so PlayerTest::moveTo 0x302361 walks the player to the door (a script ActorGetIn's +368 too);
// the enter press is CControlManager::update's initDriving(true) after updateAnim, and the onFoot -> opening change
// follows the arrival's onTargetReached and case 1 (+372 already set), so the feed issues no press of its own there.
// Without walkToDoor the native animation starts at the door, so moveTo is not run: the enter press is followed by
// onTargetReached at once (the legacy door feed). When one frame spans several phases, each phase change is one
// further frame with its own update.
class RetailPlayerDoorFeed {
public:
    void frame(RetailPlayer& player, RetailPlayerHost& host, const RetailPlayerDoorObservation& observed);
    // OG-179: a MoveTo(Player) to a target that is not a vehicle (ScriptManager::moveObject ->
    // PlayerTest::teleportTo). The player leaves a car through teleportTo's own transition, not the
    // exit-press one; the caller must also end the native door animation (teleportTo stores
    // +372 = 0), so the next frame observes the player on foot.
    void teleport(RetailPlayer& player, RetailPlayerHost& host, const RetailPlayerTeleportTarget& destination);
    // OG-458: PlayerTest::Respawn 0x3049e5 leaves a seated player on foot without an exit (flags240 = 0, then with
    // the vehicle word setVehicle(NULL) and +372 = 0): the caller has stored those, and the next frame observes the
    // player on foot, so no exit-press stopDriving is fed.
    void respawned() { fed = RetailPlayerDoorPhase::onFoot; }
    RetailPlayerDoorPhase phase() const { return fed; }

private:
    void step(RetailPlayer& player, RetailPlayerHost& host, const RetailPlayerDoorObservation& observed);
    RetailPlayerDoorPhase fed = RetailPlayerDoorPhase::onFoot;
};
