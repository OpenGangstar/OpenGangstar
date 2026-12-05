#pragma once
// OG-350: the Character vehicle transitions of Character.cpp (CHARACTER.md "OG-350"), checked against the
// original ARM under unicorn (port/build/reviews/OG-350/og350_oracle.py, tests/retail_character_vehicle_original.inc):
//
//   Character::closeVehicleDoorFromInside(bool) 0x2f1921   retailCharacterCloseVehicleDoorFromInside
//   Character::positionAtDoor(bool)             0x2f3805   retailCharacterPositionAtDoor
//   Character::getInVehicle(bool)               0x2f390d   retailCharacterGetInVehicle
//   Character::throwOutDriver(bool)             0x2f4cf9   retailCharacterThrowOutDriver
//   Character::ejectFromVehicle(bool)           0x2f4e19   retailCharacterEjectFromVehicle
//   Character::getOutOfVehicle(bool, bool)      0x2f4ead   retailCharacterGetOutOfVehicle
//   Character::openVehicleDoor(bool)            0x2f4fed   retailCharacterOpenVehicleDoor
//   Character::enterVehicle(bool, bool, bool)   0x2f50c9   retailCharacterEnterVehicle
//   Character::exitVehicle(bool)                0x2f6001   retailCharacterExitVehicle
//   Character::hijacked()                       0x2f64b9   retailCharacterHijacked
//   Character::openVehicleDoorFromInside(bool)  0x2f4fa1   retailCharacterOpenVehicleDoorFromInside (OG-362)
//   Character::goToVehicle(Vehicle*, bool, bool, bool, bool) 0x2f2ed9
//                                                          retailCharacterGoToVehicle (OG-362, over the
//                                                          RetailCharacterVehicleApproach rows below)
//   Vehicle::get{Left,Right}{Thrown,Throw,Eject,Exit,CloseDoorFromInside,Enter}Animation 0x308f35..0x30902d
//                                                          retailVehicle*Animation (each calls isLowVehicle 0x308ef1,
//                                                          also the eject pair, whose clip is fixed)
//
// Each transition is a free function over the Character as these bodies reach it (RetailCharacterVehicleTransition:
// its own words and self calls, its Character +188 Vehicle, the Vehicle's +696 driver and the world). Calls between
// the ported bodies are direct, as in the original (enterVehicle -> openVehicleDoor / getInVehicle -> positionAtDoor,
// exitVehicle -> positionAtDoor). Every other callee is a required interface row naming its original; none has a
// default. The original reaches these bodies only from NPC code (OG-326 caller evidence: NPC::Update 0x30071a /
// 0x300970 enterVehicle / getOutOfVehicle, Character::switchMoveAnimation 0x2f661d the rest), so the production
// binding is the K19 RetailWorldNpcCombatBindings over a RetailNpc (world_host_npc_combat_binding.cpp).
#include "retail_actor_heading.h"
#include "retail_scene.h"
#include <cstdint>
#include <stdexcept>

class RetailLevelObject;

class RetailCharacterVehicleError : public std::logic_error {
  public:
    using std::logic_error::logic_error;
};

// The Character (`this`), its Character +188 Vehicle and the world, as the transitions read and call them.
// Offsets are evidence only. A Character identity (self(), a driver, the Player) is its LevelObject address; NULL
// is the original NULL. Rows the original reaches with a NULL it dereferences must throw.
class RetailCharacterVehicleTransition {
  public:
    using Object = RetailLevelObject *;
    using Quaternion = RetailActorHeadingQuaternion;
    virtual ~RetailCharacterVehicleTransition() = default;

    // ---- The Character itself.
    virtual Object self() = 0;
    virtual std::uint32_t &flags240() = 0;            // +236 movementFlags
    virtual void setExitPending(bool) = 0;            // byte +256 (unknown256)
    virtual bool exitMark() = 0;                      // byte +289 (unknown289), Character(int) 0x2f3231 stores 0
    virtual void setExitMark() = 0;                   // byte +289 = 1
    virtual void removeCollisions() = 0;              // Character::removeCollisions 0x2f2b69
    virtual void resetCollisions() = 0;               // Character::resetCollisions 0x2f3091
    // PhysicAttributes::SetPhysicInfo 0x31eb15 on the Character's PhysicAttributes (+24) with the +188 Vehicle's
    // PhysicAttributes (+24) PhysicInfo (+8) and 0.
    virtual void copyVehiclePhysicInfo() = 0;
    virtual RetailSceneMatrix sceneAbsolute() = 0;              // sceneNode (+16) vt+0x38 getAbsoluteTransformation
    virtual void sceneSetRotation(const Quaternion &) = 0;      // sceneNode (+16) vt+0xac setRotation
    virtual Quaternion getRotation() = 0;                       // vt+0x34 LevelObject::GetRotation
    virtual void setRotation(const Quaternion &) = 0;           // vt+0x48 LevelObject::SetRotation
    virtual void setBodyXForm(float x, float y, float angle) = 0; // b2Body::SetXForm 0x3f0cd9 of the +0xb4 body
    virtual void setTargetToVehicle() = 0;                      // vt+0xdc SetTarget(+188)
    virtual void clearVehicle() = 0;                            // vt+0xb8 setVehicle(NULL)
    virtual std::int32_t specificAnimation(std::int32_t id) = 0; // Character::getSpecificAnimation 0x2f1a31
    virtual std::int32_t driverBehavior() = 0;                  // +240 (unwritten by the ctor: throws)
    virtual std::int32_t category(Object) = 0;                  // LevelObject::s_type[+36] (NULL dereference throws)
    virtual std::int32_t category428() = 0;                     // NPC +428 (read for category 5 only)
    virtual Object target260() = 0;                             // Character +260
    virtual Object vehicleDriverOf(Object vehicle) = 0;         // Vehicle +696 of a category-3 object
    virtual void removeAi() = 0;                                // AIManager::getInstance ->removeAI 0x3407e5(this)
    virtual void addAi(std::int32_t state) = 0;                 // AIManager::getInstance ->addAI 0x340455(this, state)
    virtual void attackTarget(Object) = 0;                      // NPC::attackTarget(LevelObject*) 0x2fe339
    virtual void raiseNpcEvent(std::int32_t state) = 0;         // EventManager::raise 0x35494d(EvNPC(16, state, this))

    // ---- Characters: this one or the Vehicle's driver.
    virtual bool setAnimation(Object character, std::int32_t id, float speed, bool loop, bool rootMotion,
                              bool directional) = 0;           // vt+0xa0 (Character::setAnimation 0x2f1d91)
    virtual bool isPlayer(Object character) = 0;               // Character::isPlayer 0x2f1999 (NULL allowed)
    virtual Object player() = 0;                               // PlayerTest::GetPlayer 0x300dc9 + 4 (NULL stays NULL)
    virtual void show(Object character) = 0;                   // Character::show 0x2f4659
    virtual void positionInVehicle(Object character, bool left) = 0; // Character::positionInVehicle 0x2f4a79
    virtual void stopDriving(Object player, std::int32_t state, bool left) = 0; // PlayerTest::stopDriving 0x304701

    // ---- The world.
    virtual void lockControls() = 0;               // Application +0x48 CControlManager::lock 0x32d1bd
    virtual void unlockControls() = 0;             // CControlManager::unlock 0x32d445
    virtual std::int32_t lrand48() = 0;            // libc lrand48 (the application's stream)
    // SoundManager::getInstance 0x2d40cd ->playEx 0x352b69(id, NULL, false, 1.f, 0, true, 1.f, NULL) with
    // SoundManager +0x8c = 1 before and 0 after.
    virtual void playSound(std::int32_t id) = 0;

    // ---- The Character +188 Vehicle (rows reached with +188 NULL throw).
    virtual bool hasVehicle() = 0;                      // +188 != NULL
    virtual Object vehicleObject() = 0;                 // +188 as LevelObject
    virtual bool isDoorClosed(bool left) = 0;           // Vehicle::isDoorClosed 0x307e79
    virtual bool isDoorOpened(bool left) = 0;           // Vehicle::isDoorOpened 0x307e59
    virtual void openDoor(bool left) = 0;               // Vehicle::openDoor 0x313a7d
    virtual void openDoorFromInside(bool left) = 0;     // Vehicle::openDoorFromInside 0x3139f9
    virtual void closeDoor(bool left) = 0;              // Vehicle::closeDoor 0x30a58d
    virtual void immobilize() = 0;                      // Vehicle::immobilize 0x30a231
    virtual void mobilize() = 0;                        // Vehicle::mobilize 0x30a3e5
    virtual bool immobilized() = 0;                     // byte +1006
    virtual std::uint32_t &flags344() = 0;              // +344
    virtual Object driver() = 0;                        // Vehicle::getDriver (+696, re-read at every call)
    virtual void setDriver(Object character) = 0;       // Vehicle::setDriver 0x308e49 (NULL or a Character)
    virtual bool isLowVehicle() = 0;                    // Vehicle::isLowVehicle 0x308ef1
    virtual float entryAnimationScale() = 0;            // +308
    virtual float doorAnimationScale() = 0;             // +312
    virtual void hideHighlight() = 0;                   // LevelObject::showHighlight 0x316d09(-1) on the Vehicle
    virtual void stop() = 0;                            // vt+0x70 Vehicle::Stop 0x309ead
    virtual RetailSceneMatrix doorAbsolute(bool left) = 0; // door dummy +316 / +320 vt+0x38 getAbsoluteTransformation
};

// OG-362: the rows Character::goToVehicle 0x2f2ed9 reads (port/build/reviews/OG-362/og362_oracle.py). They are a
// separate interface because its only Character is the Player: the NPC vtable overrides slot 0xe0 with
// NPC::goToVehicle 0x2fe169 (retail_npc.cpp), so the NPC Transition never reaches it, while the Character and
// PlayerTest +4 vtables hold 0x2f2ed9 (world_host_script_npcs.cpp binds it over the Player). Rows reached with a
// NULL +188 (after setVehicle) must throw.
class RetailCharacterVehicleApproach {
  public:
    using Point = RetailActorHeadingPoint;
    virtual ~RetailCharacterVehicleApproach() = default;
    virtual void setVehicle() = 0;                     // vt+0xb8 setVehicle(the goToVehicle Vehicle* argument)
    virtual Point doorAbsolutePosition(bool left) = 0; // +188 re-read, door +316 / +320 vt+0xb8 getAbsolutePosition
    virtual Point vehicleRight() = 0;                  // +188 re-read, Vehicle vt+0x38 GetRight
    virtual void walkToLocation(const Point &) = 0;    // vt+0xd0
    virtual void runToLocation(const Point &) = 0;     // vt+0xd4
};

// ---- Vehicle animation selectors (each calls isLowVehicle first).
std::int32_t retailVehicleRightThrownAnimation(RetailCharacterVehicleTransition &); // 0x308f35: 33 / 31
std::int32_t retailVehicleLeftThrownAnimation(RetailCharacterVehicleTransition &);  // 0x308f4d: 32 / 30
std::int32_t retailVehicleRightThrowAnimation(RetailCharacterVehicleTransition &);  // 0x308f65: 29 / 27
std::int32_t retailVehicleLeftThrowAnimation(RetailCharacterVehicleTransition &);   // 0x308f7d: 28 / 26
std::int32_t retailVehicleRightEjectAnimation(RetailCharacterVehicleTransition &);  // 0x308f95: 8
std::int32_t retailVehicleLeftEjectAnimation(RetailCharacterVehicleTransition &);   // 0x308fa5: 7
std::int32_t retailVehicleRightExitAnimation(RetailCharacterVehicleTransition &);   // 0x308fb5: 16 / 14
std::int32_t retailVehicleLeftExitAnimation(RetailCharacterVehicleTransition &);    // 0x308fcd: 15 / 13
std::int32_t retailVehicleRightCloseDoorFromInsideAnimation(RetailCharacterVehicleTransition &); // 0x308fe5: 4 / 2
std::int32_t retailVehicleLeftCloseDoorFromInsideAnimation(RetailCharacterVehicleTransition &);  // 0x308ffd: 3 / 1
std::int32_t retailVehicleRightEnterAnimation(RetailCharacterVehicleTransition &);  // 0x309015: 12 / 10
std::int32_t retailVehicleLeftEnterAnimation(RetailCharacterVehicleTransition &);   // 0x30902d: 11 / 9

// ---- The transitions.
// 0x2f1921: +188 NULL returns; the side's isDoorOpened: setAnimation(close-door-from-inside clip, 1, false,
// false, false) then Vehicle::closeDoor(side).
void retailCharacterCloseVehicleDoorFromInside(RetailCharacterVehicleTransition &, bool left);
// 0x2f3805: +188 NULL returns; the door dummy's absolute transformation (left +316 / right +320); quaternion
// operator=(CMatrix4) 0x1c8db1, then quaternion::set(0, 0, 0x40490fdb) 0x2185c9 * it (operator* 0x24eb35); the
// scene node vt+0xac setRotation; b2Body::SetXForm(+0xb4, (m[12] / 100, m[13] / 100), 0) (y divided first).
void retailCharacterPositionAtDoor(RetailCharacterVehicleTransition &, bool left);
// 0x2f390d: +188 NULL or flags240 & 0x10000 returns; flags240 |= 0x10000, removeCollisions, immobilize; left:
// positionAtDoor(true), a driver: flags240 |= 0x20000, else setAnimation(left enter, +308, false, true, false) and
// setDriver(this); right: positionAtDoor(false), setAnimation(right enter, +308, false, true, false), then a driver:
// flags240 |= 0x40000, else setDriver(this).
void retailCharacterGetInVehicle(RetailCharacterVehicleTransition &, bool left);
// 0x2f4cf9: +188 or its driver NULL returns; SetPhysicInfo; the driver the Player (isPlayer(driver)): Vehicle Stop,
// setAnimation(left throw, 1, false, true, false), PlayerTest::stopDriving(14, true) on it; otherwise
// positionInVehicle(driver, left), show(driver); left: setAnimation(left throw, 1, false, true, false), the
// driver's setAnimation(left thrown, ...), setDriver(NULL); right: positionInVehicle(this, false), show(this),
// openDoorFromInside(true), the driver's setAnimation(left eject, 1, false, true, false), setDriver(this).
void retailCharacterThrowOutDriver(RetailCharacterVehicleTransition &, bool left);
// 0x2f4e19: +188 NULL returns; SetPhysicInfo, positionInVehicle(left), show; left: setAnimation(left eject, 1,
// false, true, false), openDoor(true); right: positionInVehicle(true), setAnimation(right eject, 1, false, true,
// false), openDoor(false); then setDriver(NULL).
void retailCharacterEjectFromVehicle(RetailCharacterVehicleTransition &, bool left);
// 0x2f4ead: +188 NULL returns; markExit: byte +289 = 1; showHighlight(-1) on the Vehicle; flags240 |= 0x10000;
// immobilize; byte +256 = 1; flags240 &= ~0x400; SetPhysicInfo; show; positionInVehicle(left);
// setAnimation(side exit, +312, false, true, false), openDoorFromInside(side); the driver this: setDriver(NULL).
void retailCharacterGetOutOfVehicle(RetailCharacterVehicleTransition &, bool left, bool markExit);
// 0x2f4fed: +188 NULL returns; immobilize; isPlayer(driver) (a NULL driver is the Player when there is none):
// CControlManager::lock; GetPlayer() + 4 == this: lock; the side's isDoorClosed: positionAtDoor(side),
// setAnimation(22 left / 23 right, 1, false, false, false), openDoor(side); a driver: positionInVehicle(driver,
// true), show(driver) (the driver re-read).
void retailCharacterOpenVehicleDoor(RetailCharacterVehicleTransition &, bool left);
// 0x2f50c9: Vehicle::isDoorClosed(left) of +188 (no NULL test): openVehicleDoor(left), then getIn: flags240 |=
// 0x60000, else waitForDoor: |= 0x100000; an open door with getIn: getInVehicle(left), flags240 |= 0x40000.
void retailCharacterEnterVehicle(RetailCharacterVehicleTransition &, bool left, bool getIn, bool waitForDoor);
// 0x2f6001: with +188: flags344 &= ~0x800; the driver this: setDriver(NULL); immobilized: mobilize, then
// isPlayer(driver) (re-read): CControlManager::unlock. Always: flags240 &= ~0x30400; setAnimation(
// getSpecificAnimation(165), 1, true, false, false); q = (0,0,0,1).rotationFromTo((0,0,1), the scene's absolute
// Z axis) 0x2f03a1, SetRotation(q * GetRotation()); positionAtDoor(left); resetCollisions; setVehicle(NULL);
// byte +256 = 0; s_type[this] == 5: +428 == 3: removeAI, addAI(8); else +289: addAI(8), then the +260 target
// category 3 with a +696 driver: attackTarget(driver), else attackTarget(target); else +428 <= 2 (unsigned):
// raise EvNPC(1).
void retailCharacterExitVehicle(RetailCharacterVehicleTransition &, bool left);
// 0x2f64b9: flags240 &= ~0x10400; setAnimation(164, 1, false, false, false); the exitVehicle rotation; with
// +188: SetPhysicInfo, resetCollisions, SetTarget(+188), setVehicle(NULL); not the Player: lrand48() % 2 == 1:
// sound +240 == 0 ? 61 : 90, else +240 == 0 ? 235 : 233 (SoundManager +0x8c bracket), flags240 |= 0x40000000.
void retailCharacterHijacked(RetailCharacterVehicleTransition &);
// 0x2f4fa1 (no NULL test: Vehicle::isDoorClosed reads +188): positionInVehicle(this, left), show(this); the
// side's isDoorClosed: openDoor(side). The original has no caller (no bl, vtable or GOT reference in
// libsanangeles.so; only its .dynsym / .symtab entries), so no binding reaches it.
void retailCharacterOpenVehicleDoorFromInside(RetailCharacterVehicleTransition &, bool left);
// 0x2f2ed9: setVehicle(vehicle); door = the side's door absolute position (+188 re-read, read first), right =
// GetRight (+188 re-read), each component negated (`adds rN, #0x80000000`) when !left; target = 75 * right + door
// per axis (`__aeabi_fmul` by 0x42960000, then `__aeabi_fadd`); run: runToLocation(target), else
// walkToLocation(target). The fourth and fifth bools are unread.
void retailCharacterGoToVehicle(RetailCharacterVehicleApproach &, bool left, bool run, bool, bool);
