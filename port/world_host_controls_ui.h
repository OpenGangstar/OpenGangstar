#pragma once

// OG-215 (HOST_INVENTORY.md cluster K44, wave C): the K44 part of the RetailControlHost facade
// (world_host_controls.h, K25 is the facade owner): the ScriptManager / CHudManager / CameraManager /
// SoundManager / MenuManager / tutorial and development-key callees of the control code (retail_controls.h,
// CControlManager 0x32d1bd..0x32d72d, CDrivingControlHandler::onEvent 0x32da91, COnFootControlHandler
// 0x32e521..0x32ed5d, SniperControlHandler::onKeyboardEvent 0x32f201). RetailWorldControlsUi implements
// RetailControlUiPart; each method is the original call over the native owner of its words:
//
//   inCinematic            ScriptManager::getInstance 0x33d361 ->isInCinematic 0x33d04d: the session's
//                          ScriptManager (RetailSessionHost::inCinematic)
//   raceStarting           CDrivingControlHandler::onEvent 0x32daa2..0x32dad2: getRace 0x33d0a9 (+0x44) != NULL
//                          && Race::getState 0x33864d (+0x18) == 1: the session's RetailRace (unknown24)
//   tutorialsEnabled       CControlManager::enterSniping 0x32d2d8: ScriptManager +0x4e, the session's K32
//                          RetailWorldWantedHost::scriptTutorialsArmed (the ScriptManager ctor's 1)
//   skipCutscene           COnFootControlHandler::onEvent 0x32ed9a..0x32edce (CDrivingControlHandler::onEvent
//                          the same): SoundManager +0x8c = 1, playEx(214, NULL, false, 1.0f, 0, true, 1.0f,
//                          NULL) 0x352b69, +0x8c = 0 (the K12 RetailWorldSound::playBracketed), then
//                          ScriptManager::skipCutscene 0x33d3f1 and ScriptManager +0x18 (screenPressed) = 0
//   realTime               Application +0x24 device vt+0x38 getTimer, vt+0x8 getRealTime (CControlManager::
//                          enterCombat 0x32d4d0): the session's device timer
//   setPlayerCombatMode    CControlManager::exitCombat 0x32d1ed / enterCombat 0x32d4ee: GetPlayer() +0x164
//                          byte store (no NULL test): RetailPlayer::combatMode
//   hudWalking / hudDriving  Application +0x4c CHudManager::walking 0x323b01 / driving 0x323b35: the
//                          session's K11 RetailWorldHud
//   hudSniping             CHudManager::sniping 0x323abd: strict (see below)
//   minimapFollow          CControlManager::exitCar 0x32d51c..0x32d532 / enterCar 0x32d3e0..0x32d3f4:
//                          `if (CHudManager +0x88) MiniMap +0x44 = object`, object GetPlayer() ? GetPlayer()+4
//                          : NULL (player) or GetPlayer() vt+0x1c getVehicle (vehicle): the session's MiniMap
//                          followed object (RetailWorldSession::minimapFollowed; RetailHud always builds its
//                          MiniMap, so the NULL test is never taken)
//   cameraEnterMode        CameraManager::getInstance 0x332539 ->enterMode 0x3322bd(mode, object, transition,
//                          flags), object as minimapFollow: RetailCameraManager::enterMode with the OG-173 /
//                          K24 RetailPlayerCameraHost (the Player is retailPlayerCameraObject; the vehicle the
//                          bound K24 world's identity; NULL is retailCameraNull)
//   cameraUpdateUpVector   CameraManager::updateUpVector 0x332081: RetailCameraManager::updateUpVector
//   fpsZoom                SniperControlHandler::onKeyboardEvent 0x32f254..0x32f260: CameraManager +0x28
//                          FPSCamera::zoom(int) 0x333f59 (6 <= fov <= 50: CameraManager::setFOV 0x331d8d):
//                          RetailFpsCamera::zoom on the manager's camera node
//   fpsIncVerticalAngle    CameraManager +0x28 FPSCamera::incVerticalAngle 0x333db9: RetailFpsCamera
//   orientation            GS3DStuff::s_orientation 0x4b539c: the application RetailGS3DOrientation (OG-283a)
//   pauseAllSounds         SoundManager::getInstance 0x2d40cd ->pauseAllSounds 0x353349: RetailAudio
//   pushInGameMenu         StateMachine::getInstance 0x2d44c5 ->pushState<GSInGameMenu> 0x2d40ad: the
//                          application RetailApplicationStates (K42; it throws: GSInGameMenu is unported)
//   setTutorialIds         MenuManager::setTutorialIds 0x2e3e8d (+0x48 / +0x4c): the in-game tutorial owner
//                          RetailWorldWantedTutorial (K38 / K42), as K27 / K32
//   menuDepth / popAllMenus / pushMenu
//                          MenuManager::getDepth 0x2e465d, popAll 0x2e6461, push 0x2e64bd: the application
//                          RetailMenuManager
//   debugKey               the development keys (see below)
//
// Strict stops (each throws std::logic_error naming the original symbol and address):
//   * hudSniping: CHudManager::sniping 0x323abd swaps the active IHud to the sniper (+0x10) or camera (+0x14)
//     IHud by the Player's weapon type; RetailHud does not model them (K11; as RetailWorldCamera's fpsEnter).
//   * skipCutscene: ScriptManager::skipCutscene 0x33d3f1 has no public native owner (RetailScriptExecution's
//     private skipCutscene runs only inside tick(skipBlockingCommands) and omits hideSkipButton 0x33d195).
//     The SoundManager bracket before it runs; the screenPressed store after it is not reached.
//   * debugKey: the original development keys write the handlers' function-local statics (`car`, `path`,
//     `v`, `next`), spawn points, the Lock target, items and the vehicle tuning. They throw naming the key's
//     branch and callees, except the ones whose callees are all native: on-foot F22 / F23 (133 / 134,
//     Character getHealth / getMaxHealth and the +0xe0 health store) and sniper '3' (PlayerTest::hideMesh
//     0x300d85, Character::hide 0x2f31bd); sniper '4' runs PlayerTest::showMesh 0x301595 and stops at
//     Character::show 0x2f4659 (unported).

#include "world_host_controls.h"

#include <cstdint>

class RetailApplicationStates;
class RetailAudio;
class RetailCameraManager;
class RetailCharacterVehicle;
class RetailGS3DOrientation;
class RetailLevelObject;
class RetailMenuManager;
class RetailPlayerCameraHost;
class RetailPlayerObject;
class RetailScenePoolTimer;
class RetailSpawnSeatVehicles;
class RetailWorldHud;
class RetailWorldSession;
class RetailWorldSound;
class RetailWorldWantedTutorial;
struct RetailRace;

// The world owners of the K44 callees, read at every call (the originals are globals / singletons).
class RetailControlsUiOwners {
  public:
    virtual ~RetailControlsUiOwners() = default;
    // PlayerTest::GetPlayer 0x300dc9 (GS3DStuff::playerTest; NULL before world-load step 9).
    virtual RetailPlayerObject *player() = 0;
    // ScriptManager::getInstance 0x33d361: isInCinematic 0x33d04d, +0x4e and getRace 0x33d0a9 (+0x44; NULL
    // before loadMissions creates the Race).
    virtual bool inCinematic() = 0;
    virtual bool scriptTutorialsArmed() = 0;
    virtual const RetailRace *race() = 0;
    // Application +0x24 IrrlichtDevice vt+0x38 getTimer.
    virtual RetailScenePoolTimer &timer() = 0;
    // SoundManager::getInstance 0x2d40cd: the K12 view of the application's SoundManager.
    virtual RetailWorldSound &sound() = 0;
    // Application +0x4c CHudManager (K11).
    virtual RetailWorldHud &hud() = 0;
    // CHudManager +0x88 MiniMap +0x44 (followedObject).
    virtual void setMinimapFollowed(const RetailLevelObject *object) = 0;
    // K20: the Vehicle LevelObject behind the Player's Character vehicle seat (PlayerTest::getVehicle 0x301231
    // returns the Vehicle* itself).
    virtual RetailLevelObject &seatVehicle(RetailCharacterVehicle &seat) = 0;
    // CameraManager::getInstance 0x332539 and the RetailCameraHost of its calls over GS3DStuff::playerTest.
    virtual RetailCameraManager &camera() = 0;
    virtual RetailPlayerCameraHost &cameraHost() = 0;
    // StateMachine::getInstance 0x2d44c5 (Application +0x40).
    virtual RetailApplicationStates &states() = 0;
    // MenuManager::getInstance 0x2e4895 and the owner of its tutorial ids (+0x48 / +0x4c).
    virtual RetailMenuManager &menu() = 0;
    virtual RetailWorldWantedTutorial &tutorial() = 0;
    // GS3DStuff::s_orientation 0x4b539c (and b_isAutoOri): the application's RetailGS3DOrientation (OG-283a).
    virtual RetailGS3DOrientation &orientation() = 0;
};

// The production owners over the world session (K01): GS3DStuff::playerTest, the session host's ScriptManager
// (cinematic, Race), the K32 +0x4e answer, the session's device timer, K12 sound, K11 HUD and MiniMap followed
// object, the session host's RetailPlayerCameraHost and RetailApplicationStates, and the application's
// CameraManager / MenuManager / tutorial owner / K20 seat vehicles (borrowed by the session but not exposed)
// and GS3DStuff orientation statics (RetailGS3DOrientation, OG-283a).
class RetailWorldSessionControlsUiOwners final : public RetailControlsUiOwners {
  public:
    RetailWorldSessionControlsUiOwners(RetailWorldSession &session, RetailCameraManager &camera, RetailMenuManager &menu,
                                       RetailWorldWantedTutorial &tutorial, RetailSpawnSeatVehicles &seats,
                                       RetailGS3DOrientation &orientation)
        : s(session), cameraManager(camera), menuManager(menu), tutorialOwner(tutorial), seatVehicles(seats),
          gs3dOrientation(orientation) {}
    RetailPlayerObject *player() override;
    bool inCinematic() override;
    bool scriptTutorialsArmed() override;
    const RetailRace *race() override;
    RetailScenePoolTimer &timer() override;
    RetailWorldSound &sound() override;
    RetailWorldHud &hud() override;
    void setMinimapFollowed(const RetailLevelObject *object) override;
    RetailLevelObject &seatVehicle(RetailCharacterVehicle &seat) override;
    RetailCameraManager &camera() override;
    RetailPlayerCameraHost &cameraHost() override;
    RetailApplicationStates &states() override;
    RetailMenuManager &menu() override;
    RetailWorldWantedTutorial &tutorial() override;
    RetailGS3DOrientation &orientation() override { return gs3dOrientation; }

  private:
    RetailWorldSession &s;
    RetailCameraManager &cameraManager;
    RetailMenuManager &menuManager;
    RetailWorldWantedTutorial &tutorialOwner;
    RetailSpawnSeatVehicles &seatVehicles;
    RetailGS3DOrientation &gs3dOrientation;
};

class RetailWorldControlsUi final : public RetailControlUiPart {
  public:
    explicit RetailWorldControlsUi(RetailControlsUiOwners &owners) : o(owners) {}
    RetailWorldControlsUi(const RetailWorldControlsUi &) = delete;
    RetailWorldControlsUi &operator=(const RetailWorldControlsUi &) = delete;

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

  private:
    RetailPlayerObject &player(const char *callee);
    // The LevelObject* the control code passes to MiniMap::setFollowedObject / CameraManager::enterMode.
    RetailLevelObject *target(RetailControlCameraTarget, const char *callee);

    RetailControlsUiOwners &o;
};
