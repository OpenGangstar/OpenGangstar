#pragma once

// OG-223 (HOST_INVENTORY.md cluster K36, wave D): the K36 part of the RetailScriptHost facade, the Script VM
// (retail_script_vm.h) callees on the Player (PlayerTest), the controls (CControlManager), the camera
// (CameraManager), the screen, the WeaponManager and the Factions table. K33 is the facade owner of
// RetailScriptHost; the facade links only once the K33..K38 parts exist, so this file holds the K36 part as a
// plain class whose methods are the 19 K36 RetailScriptHost overrides (same names and signatures), each the
// original call over its native owner. The production RetailScriptHost is still the hook-based
// RetailMissionScriptHost (retail_mission.cpp, bound through the RetailMissionHooks / RetailTravelHooks
// std::functions of vulkan.cpp): it is the consolidation target this part replaces.
//
// RetailScriptObject is the original LevelObject*: the address of the RetailLevelObject base of a native
// level object (RetailWorldScriptGame::handle). Zero is NULL. PlayerTest::GetPlayer 0x300dc9 is
// GS3DStuff::playerTest; every PlayerTest method on a NULL Player throws (the original NULL dereference).
// Each method and its native owner:
//
//   sceneNodeVisible       WaitEscape 0x33a0cc..0x33a0da: LevelObject +0x14 (unknown20, the highlight node)
//                          non-NULL and its vt+0x48 ISceneNode::isVisible 0x272881 (+0x12c, the collada
//                          CSceneNode vtable 0x4a070c slot): RetailLevelObject::highlightNode() root visible()
//   playerFlags / setPlayerFlags  PlayerTest +0xf0 (Character +0xec movementFlags, flags240):
//                          RetailCharacter::movementState().movementFlags
//   playerAddPhotoTarget   PlayerTest::addPhotoTarget 0x300f49: the +0x1e4 irr::core::array<LevelObject*>
//                          push_back (NULL included): RetailPlayerObject::photoTargets
//   playerAttack           PlayerTest::attack 0x305a1d: the K25 RetailControlHost::attack (the same original
//                          callee the on-foot handler reaches; RetailWorldControlHost, OG-213)
//   playerCarState / setPlayerCarState  PlayerTest +372 (unknown372): RetailPlayer::carState
//   playerInitDriving      PlayerTest::initDriving 0x301911: RetailPlayerObject::initDriving (the Player's own
//                          CarHost; the same call as the K25 RetailWorldControlsFoot::initDriving, OG-213)
//   playerStopDriving      PlayerTest::stopDriving 0x304701: RetailPlayerObject::stopDriving
//   playerFinishedStopDriving  PlayerTest::finishedStopDriving 0x301df9: RetailPlayerObject::finishedStopDriving
//                          (RetailPlayer::finishedStopDriving over the Player's CarHost)
//   playerSwitchContext    PlayerTest::switchContext 0x301a75: RetailPlayerObject::switchContext
//   playerAmbientSound     PlayerTest::getAmbientSound 0x300e0d: RetailPlayerObject::getAmbientSound
//   cameraEnterMode        CameraManager::getInstance 0x332539 ->enterMode 0x3322bd: RetailCameraManager::
//                          enterMode with the OG-173 / K24 RetailPlayerCameraHost; the LevelObject target is
//                          its camera identity (the Player is retailPlayerCameraObject, another LevelObject
//                          the bound K24 world's), NULL is retailCameraNull
//   screenDimensions       Application::GetScreenDimensions 0x2d483d: the K30 RetailWorldMissionHost row
//                          (the video driver's screen size)
//   unlockWeapon           WeaponManager::unlockWeapon 0x331665 on Application +0x50: RetailWeaponManager
//   weaponLimitedTo        WeaponManager::getWeaponLimitedTo 0x3311d1 (the argument is unused; the Player's
//                          context indexes limitedTo +0x2c): RetailWeaponManager::getWeaponLimitedTo
//   setFactionAsEnemy      Factions::setFactionAsEnemy 0x2fbfcd: RetailFactions (Factions::s_factions)
//   controlLock / controlUnlock  CControlManager::lock 0x32d1bd / unlock 0x32d445 on Application +0x48:
//                          RetailControlManager::lock / unlock

#include "retail_script_vm.h"

#include <array>
#include <cstdint>

class RetailCameraManager;
class RetailControlHost;
class RetailControlManager;
class RetailFactions;
class RetailLevelObject;
class RetailPlayerCameraHost;
class RetailPlayerObject;
class RetailWeaponManager;
class RetailWorldSession;

// The world owners of the K36 callees, read at every call (the originals are globals / singletons).
class RetailScriptPlayerOwners {
  public:
    virtual ~RetailScriptPlayerOwners() = default;
    // PlayerTest::GetPlayer 0x300dc9 (GS3DStuff::playerTest; NULL before world-load step 9).
    virtual RetailPlayerObject *player() = 0;
    // Application +0x48: CControlManager.
    virtual RetailControlManager &controls() = 0;
    // The K25 RetailControlHost facade (PlayerTest::attack, as CControlManager reaches it).
    virtual RetailControlHost &controlHost() = 0;
    // CameraManager::getInstance 0x332539 and the RetailCameraHost of its calls over GS3DStuff::playerTest.
    virtual RetailCameraManager &camera() = 0;
    virtual RetailPlayerCameraHost &cameraHost() = 0;
    // Application +0x50: the WeaponManager, or NULL.
    virtual RetailWeaponManager *weapons() = 0;
    // Factions::s_factions.
    virtual RetailFactions &factions() = 0;
    // Application::GetScreenDimensions 0x2d483d: {width, height}.
    virtual std::array<std::int32_t, 2> screenDimensions() = 0;
};

// The production owners over the world session (K01): GS3DStuff::playerTest, the session host's
// CControlManager and its RetailControlHost (the K25 facade the session borrows), the application's
// RetailCameraManager (borrowed by the session but not exposed by it) with the session host's
// RetailPlayerCameraHost, the step-9 WeaponManager, the session's Factions table and the K30 mission host's
// screen size.
class RetailWorldSessionScriptPlayerOwners final : public RetailScriptPlayerOwners {
  public:
    RetailWorldSessionScriptPlayerOwners(RetailWorldSession &session, RetailCameraManager &camera)
        : s(session), cameraManager(camera) {}
    RetailPlayerObject *player() override;
    RetailControlManager &controls() override;
    RetailControlHost &controlHost() override;
    RetailCameraManager &camera() override;
    RetailPlayerCameraHost &cameraHost() override;
    RetailWeaponManager *weapons() override;
    RetailFactions &factions() override;
    std::array<std::int32_t, 2> screenDimensions() override;

  private:
    RetailWorldSession &s;
    RetailCameraManager &cameraManager;
};

class RetailWorldScriptPlayer {
  public:
    explicit RetailWorldScriptPlayer(RetailScriptPlayerOwners &owners) : o(owners) {}
    RetailWorldScriptPlayer(const RetailWorldScriptPlayer &) = delete;
    RetailWorldScriptPlayer &operator=(const RetailWorldScriptPlayer &) = delete;

    // ---- LevelObject
    bool sceneNodeVisible(RetailScriptObject object);
    // ---- PlayerTest
    std::uint32_t playerFlags();
    void setPlayerFlags(std::uint32_t flags);
    void playerAddPhotoTarget(RetailScriptObject target);
    void playerAttack(bool flag);
    std::int32_t playerCarState();
    void setPlayerCarState(std::int32_t state);
    void playerInitDriving(bool flag);
    void playerStopDriving(std::int32_t carState, bool instant);
    void playerFinishedStopDriving();
    void playerSwitchContext(std::int32_t context, bool flag);
    std::int32_t playerAmbientSound();
    // ---- Camera
    void cameraEnterMode(std::int32_t mode, RetailScriptObject target, float seconds, std::int32_t flag);
    // ---- Menu / HUD / text
    void screenDimensions(std::int32_t &width, std::int32_t &height);
    // ---- Weapons / factions / controls
    std::int32_t unlockWeapon(std::int32_t weapon);
    std::int32_t weaponLimitedTo(std::int32_t context);
    void setFactionAsEnemy(std::int32_t faction);
    void controlLock();
    void controlUnlock();

  private:
    RetailPlayerObject &player(const char *callee);
    RetailWeaponManager &weapons(const char *callee);

    RetailScriptPlayerOwners &o;
};
