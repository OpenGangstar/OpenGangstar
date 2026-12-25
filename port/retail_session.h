#pragma once

// OG-159: the application session host. RetailSessionHost is a RetailWorldLoadHost whose
// GS3DStuff::load steps 7, 8 and 11..13 run on the ported owners:
//
//   step 0   (OG-167) GS3DStuff::loadPerformanceProfile (retail_performance_profile) over the
//            session's s_perfConfig, which the Android build never changes from its .bss 0
//   step 7   CustomSkyBoxSceneNode (RetailSkyBox, retail_sky)
//   step 8   the sun glow billboard (retailCreateSunGlow)
//   step 11  ScriptManager::debugOn, loadMissions (Race, Mission, Mission::load), loadScript (the
//            Script VM over the loaded program and its opcode-4 setState loop),
//            LevelObject::loadHighlights and Character::loadBloodObjects (retail_world_resources)
//   step 12  BulletTraceManager (RetailBulletTraceManager), TrailMgr ctor + Init(4, 60, 0, 600, 25, 0.15) (RetailTrailManager), the fog and the
//            orientation the driver receives, WantedLevelManager::getInstance (RetailWantedState,
//            constructed on its first getInstance)
//   step 13  SoundManager::allocBuffers over RetailAudio's classified table, ScriptManager::
//            isInCinematic, CameraManager::setTouchScreenInputs (RetailCameraManager),
//            Application::SetDrawAll, CControlManager init / isLocked / unlock
//            (RetailControlManager over the session's RetailEventManager), MenuManager::
//            getPlaylist (Widgets::Volumes::s_playlist) and the SoundManager iPod bodies.
//
// Every other RetailWorldLoadHost method is bound to `frontier`, the host of the rest of steps 0..6, 9 and
// 10 (WORLD_LOAD.md "OG-159" and "OG-151"). OG-173 owns step 11's CameraManager::enterMode
// (RetailPlayerCameraHost over GS3DStuff::playerTest). OG-151 owns MainMenu::GameContinue (RetailMainMenuState) and
// ScriptManager::s_playerTest here; OG-168 owns step 0's addMaterialRenderer (the driver's
// RetailMaterialRendererRegistry, MATERIAL_RENDERERS.md). OG-170: the step-10 GS3DStuff::CleanNode
// is retailCleanNode here (the step-9 PlayerTest ctor's _SetTarget / Factions::init and
// switchContext's scene preparation run natively inside RetailPlayerObject, reached through the
// frontier's createPlayer / switchPlayerContext0). The callees inside the owned steps that are renderer or still unported are the
// required RetailSessionBoundary methods. Nothing here is a default or a stub.

#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_material_renderer.h"
#include "retail_mission.h"
#include "retail_mission_lifecycle.h"
#include "retail_performance_profile.h"
#include "retail_player_camera.h"
#include "retail_script_vm.h"
#include "retail_sky.h"
#include "retail_trail.h"
#include "retail_weapon_effects.h"
#include "retail_wanted.h"
#include "retail_world_load.h"
#include "retail_world_resources.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// OG-278: what WantedLevelManager::onEvent 0x343141 reads of the IEvent the EventManager delivers.
// 0x34314a..0x343156: getEventID (IEvent vt+8). The switch (0x343158 EvNPCVehicle 0x13, 0x34315c
// EvPlayer 0x16, 0x343160 EvNPC 0x10) then reads, for EvNPCVehicle, the +8 type (0x3431e6); for
// EvPlayer, the +8 state (0x3431d4); for EvNPC, the NPC at +12 and its +428 word first (0x3431b0..
// 0x3431b6: `ldr r3, [r5, #0xc]`, `ldr r3, [r3, r2 = 0x1ac]`), then the +8 state (0x343214). Any other
// id takes the switch default (0x343164) and no payload word is read: only `id` is meaningful then.
// The native producers raise all three as RetailAiEvent {value +8, subject +12} (retail_ai.h); an
// EvNPC subject is the raising NPC (NPC::* methods, and Character::* raises guarded by s_type 5 or
// !isPlayer), whose +428 is RetailCharacter::npcCategory428. A payload that is not a RetailAiEvent,
// a NULL EvNPC subject or a subject that is not a Character throws.
RetailWantedEvent retailWantedEventFields(const RetailEvent &event);

// OG-278: the WantedLevelManager singleton as the IEventReceiver it is (vtable slot +8 onEvent
// 0x343141): its constructor attaches it for EvPlayer 22, EvNPC 16 and EvNPCVehicle 19; every
// delivery runs RetailWantedLevelManager::onEvent with the fields above over the bound host.
class RetailWantedEventReceiver final : public RetailEventReceiver {
  public:
    explicit RetailWantedEventReceiver(RetailWantedState &state) : wanted(state) {}
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        wanted.onEvent(retailWantedEventFields(event));
    }

  private:
    RetailWantedState &wanted;
};

// The values GS3DStuff::load step 12 passes to IVideoDriver::setFog (vt+0xe8):
// setFog(SColor(255, 255, 218, 160), EFT_FOG_LINEAR (1), profile+4 - 13000, profile+4 + 10000,
// 1e-5f, false, false).
struct RetailSessionFog {
    std::uint32_t color = 0;
    std::uint8_t fogType = 0;
    float start = 0, end = 0, density = 0;
    bool pixelFog = false, rangeFog = false;
};
RetailSessionFog retailSessionFog(std::int32_t performanceProfileWord4);

// Race::Race 0x3387c9: the ScriptManager +0x44 object loadMissions creates (+4..+0x24).
struct RetailRace {
    std::int32_t unknown4 = 0, unknown8 = 0, unknown12 = -1, unknown16 = 0, unknown20 = 0, unknown24 = 0,
                 unknown28 = 0, unknown32 = 0, unknown36 = 0;
};

// Callees inside the owned steps that belong to the renderer / scene graph or to owners that are
// not ported. Required; each names its original call.
class RetailSessionBoundary {
  public:
    virtual ~RetailSessionBoundary() = default;
    // ---- steps 7 / 8
    virtual std::uint64_t texture(const char *path) = 0;        // driver->getTexture(path) (vt+0x54)
    virtual RetailBillboardPoint sunPosition() = 0;              // step-4 sunNode->getPosition() (vt+0xb0)
    // The scene statements after the sky ctor, skyBoxTexture and setOption(16, true) (the latter
    // goes to the frontier's driver option word, OG-186): root addChild,
    // setRotation(quaternion::set(-pi/2, 0, 0)), drop.
    virtual void attachSkyBox(RetailSkyBox &) = 0;
    // smgr->addBillboardSceneNode(0, (10, 10), (0, 0, 0), -1, white, white) (vt+0x58).
    virtual void addSunGlowBillboard() = 0;
    // The glow node's material calls, setSize, the sun node's getPosition / normalize,
    // setPosition, setRenderingLayer, setVisible and the active camera's addChild, with the
    // values retailCreateSunGlow computed. OG-391: the node is the session's glow (its render 0x252759 writes the
    // billboard's vertices), so the boundary keeps it mutable.
    virtual void attachSunGlow(RetailSunGlow &) = 0;
    // ---- step 11
    // OG-171: ScriptManager::loadGame 0x33ef25 / resetGame 0x33ed95 run in the session
    // (retailScriptManagerLoadGame over its ScriptManager, Mission and WantedLevelManager). Their
    // callees outside those owners: the GOM list, minimap, scene nodes, Shop, PlayerTest, the
    // tutorial / cutscene statics, WeaponManager, AchievementManager and the SaveGame file.
    virtual RetailScriptGameWorld &scriptGameWorld() = 0;
    // ScriptManager::missionIdle 0x33d2e1 -> Mission::idle 0x3365a5: its MenuManager / CHudManager
    // / condition callees.
    virtual RetailMissionHost &missionHost() = 0;
    virtual std::int32_t playerContext() = 0;                   // PlayerTest::GetPlayer() +428
    // ---- step 12
    virtual void createTrailMesh(const RetailTrail &) = 0;             // Trail::CreateMeshSceneNode 0x348cfd
    virtual void applyFog(const RetailSessionFog &) = 0;         // driver->setFog (vt+0xe8)
    virtual void applyOrientation(std::int32_t orientation3D, std::int32_t ortho) = 0; // vt+0x1a4, vt+0x19c
    // ---- WantedLevelManager callees outside WantedLevelManager.cpp: the session binds its
    // RetailWantedState to this host for all of them (OG-240), including the EventManager raise /
    // attach / detach (over the session's events() and wantedReceiver()) and ScriptManager::
    // isInCinematic / +0x4e. Production: the K32 RetailWorldWantedHost (world_host_wanted.h).
    virtual RetailWantedHost &wantedWorld() = 0;
    // ---- step 13
    virtual void decodePreloadSound(int id) = 0;                 // SoundManager::_getSoundData 0x352f4d
    // ---- step 12: BulletTraceManager
    // The ctor's material and its eight impact scenes: CColladaDatabase::constructScene(
    // "./beretta_flash.bdae", true, &DefaultFactory), setVisible(false), root addChild.
    virtual void createBulletImpacts() = 0;
    virtual RetailBulletTraceHost &bulletTraceHost() = 0;       // the impact scenes, lrand48, render
    virtual void attachBulletManager(RetailBulletTraceManager &) = 0; // root addChild(manager), drop
};

// OG-151: Menus::MainMenu, the MenuManager "MainMenu" state that step 11 reads through
// MenuManager::getState("MainMenu"). Only its +0x68 byte is read (MainMenu::GameContinue 0x2e738d:
// `ldrb r0, [r0, #0x68]`). MainMenu::MainMenu 0x2e7dd0 stores 0. MainMenu::Notify 0x2ea478 stores 1
// when the pressed button (Widgets::MainMenu::GetPressedButton) is 0, the Continue button, and then
// starts the load. New Game (button 1) leaves the byte unchanged, whether or not the save exists.
// No original code clears the byte afterwards. The application menu runtime writes it when its
// Continue entry starts the game.
struct RetailMainMenuState {
    bool gameContinue = false; // +0x68
};

class RetailPlayerObject;

// Owners the session borrows: they outlive it.
struct RetailSessionOwners {
    FileSystemBase &files;               // ResStream
    RetailScenePoolManager &pools;       // SceneNodeManager
    RetailScenePoolFactory &gameFactory; // CGameFactory::getInstance
    RetailCharacterGlobals &character;   // Character::b_isBloodOn / s_bloodpuddle
    RetailCharacterCombatGlobals &combat; // Character::s_bloodsplash
    RetailAudio &audio;                  // SoundManager (constructed at application start)
    RetailCameraManager &camera;         // CameraManager
    RetailControlHost &controlHost;      // CControlManager's world callees
    RetailWorldLoadHost &frontier;       // every RetailWorldLoadHost method the session does not own
    RetailSessionBoundary &boundary;
    // OG-151.
    const RetailMainMenuState &mainMenu; // MenuManager::getState("MainMenu")
    // GS3DStuff::playerTest: the slot the frontier's step-9 createPlayer fills
    // (retailWorldLoadCreatePlayer, OG-158).
    const std::shared_ptr<RetailPlayerObject> &playerTest;
    // OG-168: the video driver's material-renderer registry (createMaterialRenderers and the
    // GameSWF render handler have run) and Application::s_materialRenderer (Application::Init).
    RetailMaterialRendererRegistry &materialRenderers;
    const std::shared_ptr<RetailMaterialRenderer> &applicationMaterialRenderer;
    // OG-358: Application +0x68 (the application's one "draw the scene" byte, RetailApplication::drawAllWord).
    // NULL: setDrawAll / drawAllNodes throw (no application bound).
    bool *applicationDrawAll = nullptr;
};

class RetailSessionHost final : public RetailWorldLoadHost {
  public:
    // Application start: the EventManager, then CControlManager::CControlManager (handlers + init).
    explicit RetailSessionHost(const RetailSessionOwners &);
    ~RetailSessionHost() override;
    RetailSessionHost(const RetailSessionHost &) = delete;
    RetailSessionHost &operator=(const RetailSessionHost &) = delete;

    // ---- owned: step 0 (OG-167)
    // GS3DStuff::loadPerformanceProfile 0x2db549 into GS3DStuff::s_phonePerformanceProfile.
    void loadPerformanceProfile(const char *path) override { retailLoadPerformanceProfile(o.files, path, performance); }
    // ---- owned: step 0 (OG-168)
    // step 0's driver->addMaterialRenderer(Application::GetMaterialRenderer(), 0).
    void addMaterialRenderer() override {
        retailGS3DStuffAddMaterialRenderer(o.materialRenderers, o.applicationMaterialRenderer);
    }
    // ---- frontier (the rest of steps 0..6, 9 and 10 except CleanNode)
    void setDriverOption(std::int32_t option, bool value) override { o.frontier.setDriverOption(option, value); }
    std::uint32_t realTime() override { return o.frontier.realTime(); }
    void setTargetFrameRate(std::int32_t value) override { o.frontier.setTargetFrameRate(value); }
    void loadCityVisual(const RetailWorldDescriptor &d) override { o.frontier.loadCityVisual(d); }
    void buildCity() override { o.frontier.buildCity(); }
    void createAllSpawnInstances(RetailGameObjectManager &m) override { o.frontier.createAllSpawnInstances(m); }
    void setCameraFarValue(float value) override { o.frontier.setCameraFarValue(value); }
    void createNeighborTris(const char *path) override { o.frontier.createNeighborTris(path); }
    void loadArrays(const char *path) override { o.frontier.loadArrays(path); }
    b2ContactListener &contactListener() override { return o.frontier.contactListener(); }
    b2ContactFilter &contactFilter() override { return o.frontier.contactFilter(); }
    void allocateVisibilityArrays() override { o.frontier.allocateVisibilityArrays(); }
    std::uint8_t createPlayer(b2World &world) override { return o.frontier.createPlayer(world); }
    void initWeaponManager() override { o.frontier.initWeaponManager(); }
    void setWeaponManagerPlayer() override { o.frontier.setWeaponManagerPlayer(); }
    bool hasMinimap() override { return o.frontier.hasMinimap(); }
    void followPlayerOnMinimap() override { o.frontier.followPlayerOnMinimap(); }
    void switchPlayerContext0() override { o.frontier.switchPlayerContext0(); }
    std::int32_t itemValue88(RetailLevelObject &x) override { return o.frontier.itemValue88(x); }
    void registerForMapTracking(RetailLevelObject &x, bool f) override { o.frontier.registerForMapTracking(x, f); }
    void addWeapon(RetailLevelObject &x) override { o.frontier.addWeapon(x); }
    // ---- owned: step 10 (OG-170)
    void cleanNode(RetailActorScene *scene) override { retailCleanNode(scene); } // GS3DStuff::CleanNode 0x2dc2cd
    // ---- owned: step 11 (OG-173)
    // CameraManager::getInstance, enterMode0x3322bd(0, GS3DStuff::playerTest, 0, 0) on the
    // application RetailCameraManager over the Player's context scene and PhysicAttributes
    // (RetailPlayerCameraHost, retail_player_camera.h).
    void cameraEnterPlayerMode() override { playerCamera->enterPlayerMode(); }
    // The RetailCameraHost over GS3DStuff::playerTest that the session's camera calls use.
    RetailPlayerCameraHost &playerCameraHost() { return *playerCamera; }
    // GS3DStuff::unload 0x2de9f4: CameraManager::getInstance()->clean() (RetailCameraManager::clean,
    // releasing the FollowCamera +0x24 attributes in this world's terrain context). The session's
    // destructor runs it too: the session ends with the world it loaded, and the attributes must
    // be released before that world's terrain and b2World (CAMERA.md "OG-173" lifetime).
    void unloadCamera() { o.camera.clean(); }

    // ---- owned: step 11 (OG-151)
    // MenuManager::getInstance, getState("MainMenu"), MainMenu::GameContinue 0x2e738d: the +0x68 byte.
    bool mainMenuGameContinue() override { return o.mainMenu.gameContinue; }
    // ScriptManager::s_playerTest = GS3DStuff::playerTest (a plain pointer store; GS3DStuff keeps
    // the ownership).
    void setScriptPlayer() override { scriptPlayerTest = o.playerTest.get(); }

    // ---- owned: step 7 / 8
    void createSkyBox(const char *texturePath) override;
    void createSunGlow(const char *texturePath) override;
    // ---- owned: step 11
    void setScriptDebug(bool value) override { debugOn = value; } // ScriptManager::debugOn
    void loadMissions(const char *path) override;                  // 0x33e91d
    void loadScript(const char *path, bool continuing) override;   // 0x33ef8d
    void loadHighlights(const char *path) override;                // 0x316a85
    void loadBloodObjects(const char *puddle, const char *particle) override; // 0x2f18b5
    // ---- owned: step 12
    void createBulletManager() override; // new BulletTraceManager 0x2f0d1d -> GS3DStuff::s_bulletManager
    void createTrailManager() override;  // TrailMgr ctor 0x348f95, Init 0x349189
    void setFog() override; // reads GS3DStuff::s_phonePerformanceProfile +4 (OG-167)
    void setOrientation() override;
    void wantedLevelManager() override { wantedInstance(); } // WantedLevelManager::getInstance
    // ---- owned: step 13
    void allocSoundBuffers() override;                     // SoundManager::allocBuffers 0x353051
    bool inCinematic() override;                           // ScriptManager::isInCinematic 0x33d04d
    // ScriptManager::areBlockingCommandsSkipped 0x33d03d (+0x14 > 0): the Script VM's command cursor once loadScript
    // built the Script table; before it the ScriptManager ctor's 0 (0x33cfd6) answers false (K07 / K10).
    bool areBlockingCommandsSkipped() const;
    void setCameraTouchScreenInputs(bool value) override { o.camera.setTouchScreenInputs(value); }
    // Application::SetDrawAll 0x2d3c95: strb Application +0x68 (the application's byte, applicationDrawAll).
    void setDrawAll(bool value) override { applicationDrawAll("Application::SetDrawAll 0x2d3c95") = value; }
    void initControls() override { controls->init(); }          // CControlManager::init 0x32d201
    bool controlsLocked() override { return controls->isLocked(); } // 0x32d1e9
    void unlockControls() override { controls->unlock(); }      // 0x32d445
    std::int32_t playlist() override { return volumesPlaylist; } // MenuManager::getPlaylist 0x2e3ef1
    // GS3DStuff::load step 13 (MenuManager::getPlaylist > -2, i.e. after Menus::OptionVolumes wrote
    // Widgets::Volumes::s_playlist through SetPlaylist 0x2ebf11): SoundManager::getInstance, then the
    // SoundManager iPod calls on the application SoundManager, RetailAudio. In this Android library they are
    // the no-media-library bodies (`bx lr`; canUseIPod 0x352811 answers 0, getPlaylistCount 0x352821 -1), so
    // RetailAudio keeps its flags and radio state (retail_radio ops 15..17 against the original).
    void initIPod() override { o.audio.initIPod(); }                    // SoundManager::initIPod 0x352815
    void useIPodRadio() override { o.audio.useIPodRadio(); }            // SoundManager::useIPodRadio 0x352801
    void setPlaylist(std::int32_t list) override { o.audio.setPlaylist(list); } // SoundManager::setPlaylist 0x35283d

    // WantedLevelManager::getInstance 0x2dba05: the first call runs the ctor 0x342b09 (attach
    // EvPlayer 22, EvNPC 16, EvNPCVehicle 19 on the session's EventManager). Item::Load (step 5)
    // reaches it first in the retail world load.
    RetailWantedLevelManager &wantedInstance();
    // WantedLevelManager::_processWantedLevel 0x342e05 on the session's manager and the boundary's
    // wanted world (OG-209: RetailWorldAiOwners::processWantedLevel).
    void processWantedLevel();
    // OG-254: GS3DStuff::update 0x2e0a62..0x2e0a76: WantedLevelManager::getInstance 0x2dba05 (the first
    // call runs the ctor, as wantedInstance), then vt+0xc WantedLevelManager::update(double) 0x342fc9
    // (RetailWantedLevelManager::update) with __aeabi_ui2d(elapsed), over the boundary's wanted world
    // (the K32 RetailWorldWantedHost after OG-240).
    void updateWantedLevel(double elapsedMs);
    // OG-254: ScriptManager::getInstance 0x33d360 ()->update(elapsed) 0x33f511 (GS3DStuff::update 0x2e0a40 /
    // 0x2e0a46) on the session's ScriptManager: RetailScriptManager::update over its Script VM (+0 / +8,
    // loaded by step 11's loadScript) and `world`, the ScriptManager::update callees outside the VM (the
    // world session's K29 RetailWorldScriptManagerHost). Throws before loadScript (no Script table: the
    // world load always runs it before GS3DStuff::update).
    void updateScripts(RetailScriptManagerHost &world, std::int32_t elapsed);
    // ScriptManager::update's own state (pause flag, vehicle-name timer, achievement timer, s_failure).
    const RetailScriptManager &scriptManagerState() const { return scriptManager; }
    // OG-326: ScriptManager::getInstance 0x33d361 for the world hosts that call into it (K07 ScriptManager::
    // playerDrives 0x33d141): the same instance updateScripts runs. OG-284: also the application's
    // RetailWorldScriptManagerInstanceBinding (ScriptManager::pause 0x33d105 / resume 0x33cffd / s_failure).
    RetailScriptManager &scriptManagerInstance() { return scriptManager; }
    // OG-192: WantedLevelManager::s_bTutoWantedLevel 0x4baa6c, a class static (stored without
    // getInstance), held by the manager state as RetailWantedLevelManager::tutorialShown.
    bool &wantedTutorialShown() { return wantedState.manager().tutorialShown; }

    // OG-171: ScriptManager::loadGame(reset) 0x33ef25 and ScriptManager::resetGame(bool, int)
    // 0x33ed95 on the session's ScriptManager (loadScript calls loadGame(!continuing)).
    void loadGame(bool reset);
    void resetGame(bool skipAutomaticScripts, std::int32_t scriptId);

    // OG-190: the session-owner calls of PlayerTest::switchContext 0x301a75 (K04,
    // world_host_player.h). ScriptManager::freezeRunningScripts(0, context) 0x33e9c1 and
    // unlockFrozenScripts 0x33ecc1 on the session's ScriptManager: both loop over its loaded
    // count (+8), which the ctor 0x33cfb9 zeroes and loadScript sets, so before loadScript the
    // loops run zero times. `playerContext` is PlayerTest::GetPlayer() +428, which the AnyContext
    // target (freeze) and Script::setState / the unlock filter read.
    void freezeRunningScripts(std::int32_t context, std::int32_t playerContext);
    // OG-702: the K33 facade every script of this session runs on (RetailScriptVm::setOwner). loadScript hands it to the
    // Script table before the first script starts, so every later entry point (update, freeze, unlock, rewind, reset, the
    // save's setState) runs on it. RetailWorldSessionScriptFlowOwners binds it when the world session composes its script
    // hosts. Without one (tests/retail_world_load.cpp loads a session host alone) the Script table runs on
    // RetailScriptExecution's hook host. Throws once the scripts are loaded: they already hold objects of their host.
    void bindScriptHost(RetailScriptHost &host);
    void unlockFrozenScripts(std::int32_t playerContext);
    // WantedLevelManager::getInstance 0x2dba05 ()->resetWantedLevel 0x342f7d.
    void resetWantedLevel();
    // GS3DStuff::getSkyBox 0x2dad09: s_skyBox (NULL before step 7's createSkyBox).
    RetailSkyBox *skyBoxNode() { return sky ? &*sky : nullptr; }

    // ---- state views
    RetailEventManager &events() { return eventManager; }
    RetailControlManager &controlManager() { return *controls; }
    RetailEventReceiver &wantedReceiver();
    const std::optional<RetailSkyBox> &skyBox() const { return sky; }
    const RetailSkyTextureState &skyTextureState() const { return skyTexture; }
    std::uint64_t skyBoxTexture() const { return skyBoxTextureValue; } // GS3DStuff::skyBoxTexture
    const std::optional<RetailSunGlow> &sunGlow() const { return glow; }
    // OG-391 review: TEST SEAM, not an original call site. ISceneNode::setVisible 0x27305c (vt+0x50) on
    // GS3DStuff::sunGlow (0x4b6990). The original never hides the glow in a session: the symbol's only GOT slot
    // (0x4b29c0, offset 0x2978) is read from the literal pools at 0x2dde08 (GS3DStuff::updateVisibility, which pushes
    // sunGlow + 4) and 0x2e0200 (GS3DStuff::load step 8, whose only setVisible is (true), 0x2e0186), and GS3DStuff has
    // no sunGlow getter. Tests use this to reach CBillboardSceneNode::OnRegisterSceneNode 0x2521f1's hidden branch
    // (0x2521fe) on the session's own glow. Throws before step 8.
    void setSunGlowVisibleTestSeam(bool visible);
    bool scriptDebug() const { return debugOn; }
    RetailPlayerObject *scriptPlayer() const { return scriptPlayerTest; } // ScriptManager::s_playerTest
    const std::optional<RetailRace> &race() const { return raceObject; }
    const RetailMission *mission() const { return missionObject.get(); }
    // OG-195: ScriptManager::getMission 0x33d08d (+0x3c) for the callers that run Mission code on it
    // (ScriptManager::message 0x33e8c1).
    RetailMission *mission() { return missionObject.get(); }
    const RetailMissionTextState &missionText() const { return text; }
    RetailMissionTextState &missionText() { return text; }
    const RetailScriptExecution *scripts() const { return scriptExecution.get(); }
    // OG-198: the same ScriptManager for its writers (the K10 ScriptManager::taggedKilled 0x33cfed).
    RetailScriptExecution *scripts() { return scriptExecution.get(); }
    std::int32_t scriptUnknown92() const { return unknown92; } // ScriptManager +0x5c
    std::int32_t cinematicState() const { return cinematic; } // ScriptManager +0x10
    // OG-327: the +0x10 store of ScriptManager::setState 0x33f1ed (0x33f218), its one writer (the K29
    // RetailWorldScriptManagerHost::setManagerState).
    void setCinematicState(std::int32_t state) { cinematic = state; }
    const RetailLevelObjectHighlights &highlights() const { return highlightTables; }
    // GS3DStuff::s_TrailMgr (GS3DStuff::GetTrailMgr: the vehicles' RetailVehicleHost::trailManager).
    RetailTrailManager *trailManager() { return trails.get(); }
    const RetailTrailManager *trailManager() const { return trails.get(); }
    // OG-380: GS3DStuff::tearDown 0x2df4ee..0x2df508: when s_TrailMgr is set, TrailMgr::CleanUp 0x349149, delete
    // (vt+4) and s_TrailMgr = NULL; trailManager() then reads NULL, as GetTrailMgr does.
    void deleteTrailManager();
    // OG-486: ScriptManager::unload 0x33fcb0 after its four AnimObject SetAnim(-1) calls (the K29 host's, which the
    // world session runs first), in the original's order:
    //   0x33fce0..0x33fcf4 s_playerTest (vt+8, its D0) when set, then s_playerTest = NULL: the pointer only (see
    //            retail_session.cpp: the Player itself is the world session's playerTest slot);
    //   0x33fcf6..0x33fd04 delete Race +0x44 (vt+4, Race D0 0x338691: operator delete only), +0x44 = NULL;
    //   0x33fd02..0x33fd12 delete Mission +0x3c (vt+4, Mission D0 0x335f91: Mission::clearConditions 0x335c65 runs
    //            each condition's D0 through `host`, slots 0..n-1, count = 0; then its arrays, +0x78 and two
    //            AnimObjects), +0x3c = NULL;
    //   0x33fd10..0x33fd44 SafeDelete<Script> 0x33e955 of every loaded script (+8 of them), delete[] +0, +0 = NULL;
    //   0x33fd46..0x33fd76 +8 = 0, s_me = 0, s_fadeIntensity = s_fadeTime = -999, s_failure = s_failureTime =
    //            s_raceTimer = s_raceTimeSeconds = 0.
    // Before loadMissions / loadScript the pointers are NULL and the deletes are skipped, as the original's NULL
    // tests do. Throws RetailMissionError when the conditions and the Mission's count disagree.
    void unloadScriptManager(RetailMissionHost &host, const RetailMissionConditions &conditions);
    // OG-757: +0x54 / +0x58, the animations of the cinematic bars that the last Dialog chose (Script VM); before loadScript
    // the ones that it will start with. unload and loadScript leave them alone in the original.
    std::array<std::int32_t, 2> barAnimations() const;
    void setBarAnimations(const std::array<std::int32_t, 2> &value) { firstBarAnimations = value; }
    const RetailBulletTraceManager *bulletManager() const { return bullets.get(); }
    const std::optional<RetailSessionFog> &fog() const { return fogValue; }
    // GS3DStuff::s_perfConfig / s_phonePerformanceProfile (OG-167).
    const RetailPerformanceProfileState &performanceProfile() const { return performance; }
    const RetailWantedState &wanted() const { return wantedState; }
    // OG-240: the RetailWantedHost the session's WantedLevelManager is bound to (the boundary's
    // wantedWorld()).
    RetailWantedHost &wantedHost() { return wantedState.host(); }
    bool wantedConstructed() const { return wantedBuilt; }
    bool drawAllNodes() const { return applicationDrawAll("Application +0x68"); }
    std::int32_t volumes() const { return volumesPlaylist; }

  private:
    struct ScriptGame; // OG-171: the RetailScriptGameManager over the fields below
    bool &applicationDrawAll(const char *callee) const {
        if (!o.applicationDrawAll)
            throw std::logic_error(std::string(callee) + ": no Application (+0x68 draw-the-scene byte) is bound to "
                                                         "this session host.");
        return *o.applicationDrawAll;
    }
    RetailSessionOwners o;
    RetailEventManager eventManager;              // Application+0x38
    std::unique_ptr<RetailControlManager> controls; // Application+0x48
    // ScriptManager (ctor 0x33cfb9 values).
    bool debugOn = true;                          // ScriptManager::debugOn (.data 1)
    RetailPlayerObject *scriptPlayerTest = nullptr; // ScriptManager::s_playerTest (.bss)
    std::int32_t cinematic = 0;                   // +0x10
    std::int32_t unknown92 = 0;                   // +0x5c
    std::array<std::int32_t, 2> firstBarAnimations{1, 0}; // +0x54 / +0x58 (ctor 0x33cfb9)
    std::optional<RetailRace> raceObject;         // +0x44
    RetailMissionTextState text;
    std::unique_ptr<RetailMission> missionObject; // +0x3c
    RetailScriptHost *scriptHost = nullptr;                 // OG-702: bindScriptHost
    std::unique_ptr<RetailScriptExecution> scriptExecution; // +0 scripts / +4 count / +8 loaded
    // OG-254: ScriptManager::update 0x33f511's paused flag, timers and ScriptManager::s_failure.
    RetailScriptManager scriptManager;
    RetailLevelObjectHighlights highlightTables;
    // GS3DStuff statics.
    RetailPerformanceProfileState performance; // s_perfConfig (.bss 0), s_phonePerformanceProfile
    std::optional<RetailSkyBox> sky;
    RetailSkyTextureState skyTexture;
    std::uint64_t skyBoxTextureValue = 0;
    std::optional<RetailSunGlow> glow;
    std::unique_ptr<RetailTrailManager> trails;
    std::unique_ptr<RetailBulletTraceManager> bullets;
    std::optional<RetailSessionFog> fogValue;
    std::int32_t volumesPlaylist = -2;            // Widgets::Volumes::s_playlist (.data -2)
    RetailWantedState wantedState;
    bool wantedBuilt = false;
    std::unique_ptr<RetailWantedEventReceiver> receiver; // OG-278: the manager's IEventReceiver
    std::unique_ptr<RetailPlayerCameraHost> playerCamera; // OG-173, over o.camera / o.playerTest
    std::unique_ptr<ScriptGame> scriptGame;
};
