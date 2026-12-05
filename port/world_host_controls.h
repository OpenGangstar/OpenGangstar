#pragma once

// OG-213 (HOST_INVENTORY.md cluster K25): the production RetailControlHost, the facade of the
// CControlManager / control-handler world callees (retail_controls.h), and its K25 part.
// HOST_INVENTORY.md "Implementation pattern": K25 is the RetailControlHost facade owner.
//
//   RetailWorldControlsFoot   the K25 method bodies (world_host_controls_foot.cpp): the on-foot,
//                             combat and weapon callees of COnFootControlHandler 0x32e521..0x32ed5d,
//                             CDrivingControlHandler::onEvent 0x32da91, SniperControlHandler::
//                             onKeyboardEvent 0x32f201 and CControlManager 0x32d1bd..0x32d72d over
//                             the native Player (RetailPlayerObject, GS3DStuff::playerTest), the
//                             WeaponManager, the K03 targets and the K14 PlayerTest::switchWeapon part
//   RetailControlDrivePart    K26 (world_host_controls_drive.cpp): driving / vehicle / radio callees
//   RetailControlUiPart       K44 (world_host_controls_ui.cpp): ScriptManager / CHudManager /
//                             CameraManager / SoundManager / MenuManager / tutorial / debug callees
//   RetailWorldControlHost    `final : RetailControlHost`: each override forwards to the part that
//                             owns its row (bodies in world_host_controls_foot.cpp)
//
// The K26 and K44 parts are interfaces, not defaults: their clusters implement them in their own
// files (a class deriving the part, built by the application with the K25 part as a dependency when
// it needs the Player or the RetailControlObject identities). The facade only needs the three parts.
//
// RetailControlObject identities. The control code passes a Vehicle pointer (PlayerTest::getVehicle
// 0x301231); the native Player's vehicle identity is its object word (OG-255, RetailPlayer::vehicle, the
// Character +0xbc store every RetailPlayerHost / K06 vehicle callee takes). playerVehicle() answers
// the identity of that word: one per word, stable for the K25 part's life, never 0 (0 is the
// original NULL). vehicleWord() resolves it back for the K26 part (its Vehicle callees).
//
// Precise blockers (each throws std::logic_error naming the original symbol and address; see
// port/build/reviews/OG-213/notes.md):
//   * attack (OG-276): PlayerTest::attack 0x305a1d is the K05 RetailWorldPlayerAttack::attack
//     (world_host_player_attack.h, the playerAttack owner); an unbound owner throws.
//
// OG-253: exitVehicleToSidewalk (the no-door exit) runs its original statements over the native owners:
// PhysicAttributes::GetRandomDestination 0x31aa5d is RetailRandomPosition::randomDestination, and
// PhysicAttributes::Init 0x3200f9 / GetHeight 0x31ff49 of the Player's +0x1c are the K09
// RetailSpawnPhysicCallees (RetailWorldVehiclePhysics::init / height).

#include "retail_controls.h"
#include "retail_player_object_word.h"

#include "retail_physic_material_types.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class RetailCharacterVehicle;
class RetailPlayerCombatSource;
class RetailPlayerObject;
class RetailPlayerTargetHost;
class RetailPlayerWeaponHost;
class RetailRandomPosition;
class RetailSpawnPhysicCallees;
class RetailWeaponManager;

// ------------------------------------------------------------------ other-cluster parts
// K26 (HOST_INVENTORY.md): the driving / vehicle / radio callees. A RetailControlObject argument is a
// K25 identity (RetailWorldControlsFoot::vehicleWord resolves it).
class RetailControlDrivePart {
  public:
    virtual ~RetailControlDrivePart() = default;
    virtual void setRadioToggle(bool toggled) = 0;                  // radioToggle->toggled; radio +84 bit 0
    virtual bool radioToggleToggled() = 0;                          // radioToggle +64
    virtual bool vehicleRadioOn(RetailControlObject) = 0;           // Vehicle flags344 & 0x800000
    virtual void setVehicleRadioOn(RetailControlObject, bool) = 0;
    virtual void vehicleAccelerate(RetailControlObject, float) = 0; // Vehicle::accelerate 0x307d31
    virtual void vehicleBrake(RetailControlObject, float) = 0;      // Vehicle::brake 0x307d49
    virtual void vehicleTurn(RetailControlObject, bool positive, float amount) = 0; // Vehicle::turn 0x307d61
    virtual void vehicleShoot(RetailControlObject) = 0;
    virtual void setVehicleControl(RetailControlObject, std::int32_t index, float value) = 0; // +984/+988/+992
    virtual bool vehicleExitBlocked(RetailControlObject) = 0;       // +510
    virtual bool vehicleCanExit(RetailControlObject, bool left) = 0; // LevelObject::canGoToPoint 0x318be5
    virtual void playRadio(std::int32_t station) = 0;               // SoundManager::playRadio 0x352f21
    virtual void stopRadio() = 0;                                   // SoundManager::stopRadio 0x353389
    virtual void nextRadioStation() = 0;                            // SoundManager::nextRadioStation 0x353a55
};

// K44: the ScriptManager / CHudManager / CameraManager / SoundManager / MenuManager / tutorial and
// development-key callees (retail_controls.h names each).
class RetailControlUiPart {
  public:
    virtual ~RetailControlUiPart() = default;
    virtual bool inCinematic() = 0;                                 // ScriptManager::isInCinematic 0x33d04d
    virtual bool raceStarting() = 0;                                // getRace() && Race::getState() == 1
    virtual bool tutorialsEnabled() = 0;                            // ScriptManager +78
    virtual void skipCutscene() = 0;                                // ScriptManager::skipCutscene 0x33d3f1
    virtual std::uint32_t realTime() = 0;                           // device->getTimer()->getRealTime()
    virtual void setPlayerCombatMode(bool) = 0;                     // PlayerTest +0x164 store
    virtual void hudWalking() = 0;                                  // CHudManager::walking 0x323b01
    virtual void hudDriving() = 0;                                  // CHudManager::driving 0x323b35
    virtual void hudSniping() = 0;                                  // CHudManager::sniping 0x323abd
    virtual void minimapFollow(RetailControlCameraTarget) = 0;      // MiniMap::setFollowedObject
    virtual void cameraEnterMode(std::int32_t mode, RetailControlCameraTarget, float transition,
                                 std::int32_t flags) = 0;           // CameraManager::enterMode 0x3322bd
    virtual void cameraUpdateUpVector(float angle) = 0;             // CameraManager::updateUpVector 0x332081
    virtual void fpsZoom(std::int32_t fov) = 0;                     // FPSCamera::zoom 0x333f59
    virtual void fpsIncVerticalAngle(float) = 0;                    // FPSCamera::incVerticalAngle 0x333db9
    virtual std::int32_t orientation() = 0;                         // GS3DStuff::s_orientation
    virtual void pauseAllSounds() = 0;                              // SoundManager::pauseAllSounds 0x353349
    virtual void pushInGameMenu() = 0;                              // StateMachine::pushState<GSInGameMenu>
    virtual void setTutorialIds(std::int32_t text, std::int32_t title) = 0;
    virtual std::int32_t menuDepth() = 0;
    virtual void popAllMenus(bool) = 0;
    virtual void pushMenu(const char *name, bool) = 0;
    virtual void debugKey(RetailControlHandlerKind handler, std::int32_t key, bool pressed) = 0;
};

// ------------------------------------------------------------------ K25: the part
// The owners the K25 part borrows; all outlive it. The session parts that exist only from world-load
// step 9 (the Player, its WeaponManager and K03 targets) are resolved at each call, as the original
// resolves GS3DStuff::playerTest / Application +0x50 / CameraManager::getInstance per call.
struct RetailWorldControlsFootOwners {
    std::function<RetailPlayerObject *()> player;          // PlayerTest::GetPlayer 0x300dc9 (NULL before step 9)
    std::function<RetailWeaponManager *()> weapons;        // Application +0x50 WeaponManager
    std::function<RetailPlayerTargetHost *()> playerTargets; // K03 RetailWorldPlayerTargets (CameraManager mode,
                                                           // Character::goToCombatIdle on the Player)
    std::function<RetailPlayerWeaponHost &()> playerWeapons; // K14 RetailWorldPlayerWeaponHost (switchWeapon)
    RetailPlayerCombatSource &playerCombat;                // K05: the Player's combat view (Character::ready)
    // OG-253, the no-door exit (CDrivingControlHandler::onEvent 0x32e20c..0x32e2ee):
    // the CDrivingControlHandler +8 Vehicle of a vehicle word (K04 RetailPlayerObjectHost::vehicleObject);
    // NULL throws (the original dereferences it for vt+0x30 GetPosition).
    std::function<std::shared_ptr<RetailCharacterVehicle>(RetailPlayerObjectWord)> vehicleObject;
    // PhysicAttributes' static navigation tables and the shared lrand48 (GetRandomDestination 0x31aa5d).
    std::function<RetailRandomPosition &()> randomDestinations;
    RetailSpawnPhysicCallees &physics; // K09: PhysicAttributes::Init 0x3200f9 / GetHeight 0x31ff49 of +0x1c
    // PhysicAttributes::MATERIAL_TYPE_SIDEWALK (GOT 0x970), read at each call: the world session's
    // runtime table (LoadArrays); unbound, the .data image.
    const RetailPhysicMaterialTypes *materialTypes = &retailPhysicMaterialTypeDefaults();
    // OG-276: PlayerTest::attack 0x305a1d on GetPlayer() (K05 RetailWorldPlayerAttack::attack); unbound throws.
    std::function<bool(bool first)> playerAttack;
};

class RetailWorldControlsFoot {
  public:
    explicit RetailWorldControlsFoot(const RetailWorldControlsFootOwners &owners) : o(owners) {}
    RetailWorldControlsFoot(const RetailWorldControlsFoot &) = delete;
    RetailWorldControlsFoot &operator=(const RetailWorldControlsFoot &) = delete;

    // ---- PlayerTest / Character reads
    bool playerExists();                            // PlayerTest::GetPlayer() != NULL
    std::uint32_t playerFlags240();                 // PlayerTest +0xf0 (Character +236 movementFlags)
    std::int32_t playerHealth();                    // Character vt+0x50 getHealth 0x2f1475
    bool playerIsDown();                            // Character::isDown 0x2f1581
    bool playerTargetLocked();                      // PlayerTest +0x162
    bool playerCombatMode();                        // PlayerTest +0x164
    std::int32_t playerWeaponType();                // PlayerTest vt+0x20 getWeapon 0x301745 ->getWeaponType
    std::int32_t currentWeaponType();               // WeaponManager::getCurrentWeapon 0x3314b9 ->getWeaponType
    RetailControlObject playerVehicle();            // PlayerTest::getVehicle 0x301231 (identity; 0 = NULL)
    // ---- PlayerTest / Character calls
    void goFromCombatToIdle();                      // Character::goFromCombatToIdle 0x2f27c9
    void goToCombatIdle();                          // Character::goToCombatIdle 0x2f2581
    void startDriving();                            // PlayerTest::startDriving 0x303ab9
    void setMovementKey(std::int32_t index, bool value); // PlayerTest +378 + index byte store
    void stopMoving(bool fast);                     // PlayerTest::stopMoving 0x3019c9
    void resumeAttacking();                         // PlayerTest::resumeAttacking 0x3015b9
    void move(float direction, float magnitude);    // PlayerTest::move 0x3026b9
    void attack(bool first);                        // PlayerTest::attack 0x305a1d
    void toggleLock();                              // PlayerTest::toggleLock 0x301359
    void initDriving(bool value);                   // PlayerTest::initDriving 0x301911
    void switchWeapon(bool unarmed);                // PlayerTest::switchWeapon 0x3016b5
    bool hasClosestShop();                          // PlayerTest +320 != NULL
    void triggerClosestShop();                      // (PlayerTest +320)->trigger(true)
    void stopDriving(std::int32_t state, bool left); // PlayerTest::stopDriving 0x304701
    void exitVehicleToSidewalk(RetailControlObject vehicle); // CDrivingControlHandler::onEvent 0x32e20c..0x32e2ee
    void rotatePlayer(float angleRadians);          // SniperControlHandler::onKeyboardEvent 0x32f2f4..0x32f328

    // ---- RetailControlObject identities (see the header comment)
    // The Player's object word (OG-255) of a playerVehicle() identity; 0 or an identity this part never
    // answered throws.
    RetailPlayerObjectWord vehicleWord(RetailControlObject) const;
    std::size_t identities() const { return words.size(); }

  private:
    RetailPlayerObject &player(const char *callee);
    RetailWeaponManager &weapons(const char *callee);
    RetailPlayerTargetHost &targets(const char *callee);

    RetailWorldControlsFootOwners o;
    std::vector<RetailPlayerObjectWord> words; // identity i + 1 is words[i]
};

// ------------------------------------------------------------------ the facade
class RetailWorldControlHost final : public RetailControlHost {
  public:
    RetailWorldControlHost(RetailWorldControlsFoot &foot, RetailControlDrivePart &drive, RetailControlUiPart &ui)
        : foot(foot), drive(drive), ui(ui) {}

    // ---- K44
    bool inCinematic() override;
    bool raceStarting() override;
    bool tutorialsEnabled() override;
    void skipCutscene() override;
    std::uint32_t realTime() override;
    void setPlayerCombatMode(bool) override;
    void hudWalking() override;
    void hudDriving() override;
    void hudSniping() override;
    void minimapFollow(RetailControlCameraTarget) override;
    void cameraEnterMode(std::int32_t mode, RetailControlCameraTarget, float transition, std::int32_t flags) override;
    void cameraUpdateUpVector(float angle) override;
    void fpsZoom(std::int32_t fov) override;
    void fpsIncVerticalAngle(float) override;
    std::int32_t orientation() override;
    void pauseAllSounds() override;
    void pushInGameMenu() override;
    void setTutorialIds(std::int32_t text, std::int32_t title) override;
    std::int32_t menuDepth() override;
    void popAllMenus(bool) override;
    void pushMenu(const char *name, bool) override;
    void debugKey(RetailControlHandlerKind handler, std::int32_t key, bool pressed) override;
    // ---- K25
    bool playerExists() override;
    std::uint32_t playerFlags240() override;
    std::int32_t playerHealth() override;
    bool playerIsDown() override;
    bool playerTargetLocked() override;
    bool playerCombatMode() override;
    std::int32_t playerWeaponType() override;
    std::int32_t currentWeaponType() override;
    RetailControlObject playerVehicle() override;
    void goFromCombatToIdle() override;
    void goToCombatIdle() override;
    void startDriving() override;
    void setMovementKey(std::int32_t index, bool value) override;
    void stopMoving(bool fast) override;
    void resumeAttacking() override;
    void move(float direction, float magnitude) override;
    void attack(bool first) override;
    void toggleLock() override;
    void initDriving(bool value) override;
    void switchWeapon(bool value) override;
    bool hasClosestShop() override;
    void triggerClosestShop() override;
    void stopDriving(std::int32_t state, bool left) override;
    void exitVehicleToSidewalk(RetailControlObject vehicle) override;
    void rotatePlayer(float angleRadians) override;
    // ---- K26
    void setRadioToggle(bool toggled) override;
    bool radioToggleToggled() override;
    bool vehicleRadioOn(RetailControlObject) override;
    void setVehicleRadioOn(RetailControlObject, bool) override;
    void vehicleAccelerate(RetailControlObject, float) override;
    void vehicleBrake(RetailControlObject, float) override;
    void vehicleTurn(RetailControlObject, bool positive, float amount) override;
    void vehicleShoot(RetailControlObject) override;
    void setVehicleControl(RetailControlObject, std::int32_t index, float value) override;
    bool vehicleExitBlocked(RetailControlObject) override;
    bool vehicleCanExit(RetailControlObject, bool left) override;
    void playRadio(std::int32_t station) override;
    void stopRadio() override;
    void nextRadioStation() override;

  private:
    RetailWorldControlsFoot &foot;
    RetailControlDrivePart &drive;
    RetailControlUiPart &ui;
};
