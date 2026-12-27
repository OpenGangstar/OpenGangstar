#pragma once

// OG-186 (cluster K01, HOST_INVENTORY.md): the production world session. RetailWorldSession owns
// the owners of GSLoading::update 0x2e2c09 / GS3DStuff::load 0x2dfb15 that no other cluster owns,
// the RetailSessionHost (OG-159) over them, and the session's frontier host: the RetailWorldLoadHost
// methods of steps 0..6, 9 and 10 that RetailSessionHost forwards to `frontier`. It also owns the
// production CGameFactory / CCarFactory (RetailLevelObjectFactory) and the device clock
// (RetailScenePoolTimer). Every K01 method is bound to a native owner (WORLD_LOAD.md "OG-186"):
//
//   step 1   IVideoDriver::setOption       the application's RetailVideoDriverOptions (CCommonGLDriver::
//                                          setOption 0x2c5a51); step 7's setOption(16, false / true) too
//            device->getTimer()->getRealTime  RetailDeviceTimer (the same clock as the scene pools)
//            Application +0x58 store          the application's target frame rate word
//   step 3   GS3DStuff::loadCityVisual     the decoded city parts (city_assets loadCityAssets)
//   step 4   the city build                retailVisibilityCityWorld, retailBatchCityStream / RetailBatchGrid,
//                                          RetailVisibilityOctTree(roots, 20)
//   step 5   SpawnPoint::CreateAllSpawnInstances  RetailSpawnPointSystem (bound after step 2)
//            CameraManager camera setFarValue    RetailCameraNode::farValue of the application camera
//   step 6   CreateNeighborTris / LoadArrays  RetailHeightSceneBinding + loadCityNavigation + RetailHeightTerrain,
//                                          the session's PhysicAttributes MATERIAL_TYPE_* table
//            InitWorld's ContactListener / ContactFilter  RetailContactListener / RetailContactFilter
//            the visibility arrays            RetailVisibilityPass (its five arrays)
//   step 9   PlayerTest(b2World*)          retailWorldLoadCreatePlayer (RetailPlayerObject, OG-158)
//            WeaponManager::init / setPlayer  RetailWeaponManager
//            HudManager->minimap            the application RetailHud's RetailMiniMap; its +0x44 followed
//                                          object is held by the session (RetailMiniMap has no such field)
//            PlayerTest::switchContext(0, false)  RetailPlayerObject::switchContext
//            the Player's RetailPlayerObjectHost  RetailWorldPlayerHost (K04, OG-190, world_host_player.h)
//                                          over RetailWorldPlayerContext, the K03 RetailWorldPlayerTargets
//                                          (Lock::s_lock = the session's RetailLockInstance), the session's
//                                          K11 RetailWorldPlayerHud and K13 RetailWorldAchievements, the K05
//                                          RetailWorldPlayerFrame (OG-203, world_host_player_frame.h) and the
//                                          borrowed K06/K07/K12 parts
//   step 10  Item +88, MiniMap::registerForMapTracking, WeaponManager::addWeapon
//                                          RetailItem::itemType, RetailMiniMap, RetailWeaponManager
//   GSLoading MenuManager::setText(8, ...) the application RetailMenuManager
//            TouchScreenBase::clear       the application TouchScreenBase (the original TouchScreenBase.cpp)
//
// OG-249 (STATE_MACHINE.md): GSLoading and GS3DStuff are states of the application StateMachine
// (Application +0x40, RetailWorldSessionOwners::stateMachine). enterLoading() is
// switchState<GSLoading> 0x2e7479 over this session (RetailGSLoading); update() is one
// StateMachine::update of that machine; RetailLoadingHost::enterGame is switchState<GS3DStuff>
// 0x2e2be9 (RetailGS3DStuff over the session's parts); the K27 shop menus' pushState<GS*Menu> go
// through the same machine (RetailApplicationStates; the menu states are unported and throw).
//
// OG-250 (STATE_MACHINE.md "GS3DStuff::update"): GS3DStuff::update 0x2e078d is RetailGS3DStuff::update over
// the session's GameStateHost: GS3DStuff::s_vehicle (held here, doorVehicle()), the scene pools, the device
// clock and the loader's lastTime, the application CameraManager, the spawn system, the loader's
// GameObjectManager lists and LevelObject::s_type, the K45 vehicle vector and the session's pickables vector,
// the Player, the physics leaf (RetailWorldUpdate over s_world, the K45 vector and worldStep()), the
// TrailMgr and the session host's EventManager.
//
// Precise blockers (they throw, naming the unported original; WORLD_LOAD.md "OG-186"):
//   * GS3DStuff::update's unported callees (OG-250; Vehicle::initializeDriver 0x30a8bd is complete, OG-649):
//     GS3DStuff::checkForDespawn 0x2dd0c1 (a non-empty list 0), checkVehicleProximity 0x2dc715,
//     checkPickableProximity 0x2deba1. GS3DStuff::draw's Lock::render 0x2fd291 is native (OG-347). OG-254 routes
//     ScriptManager::update 0x33f511 (updateScripts), WantedLevelManager::update 0x342fc9
//     (RetailSessionHost::updateWantedLevel) and GS3DStuff::updateVisibility 0x2dd7e1 (updateVisibility);
//     the Script VM runs on the session's K33 facade (OG-280b); for the visibility pass, a CreateStaticBodies
//     0x2ddf79 CollisionBodyDef whose transform node composed a not-updated ancestor matrix (OG-279,
//     RetailGs3dCollisionBodies) is its remaining strict stop.
//   * RetailLevelObjectFactory::constructNode with CCarFactory: the CarFactory composition of one SNode
//     subtree (no caller). The CGameFactory construction is ported (OG-247, RetailActorScene::constructNode).
//   * The particle, force, light and billboard node limits of RetailActorScene (ACTOR_SCENE.md,
//     OG-231): a bound PForce or a light throws when animated / drawn, not at construction.
//   * CCommonGLDriver::setOption(0x80, false)'s GL branch (not reached by the load).
//
// The session boundary (K02, OG-191) is the session's RetailWorldSessionBoundary (world_host_boundary.h).
// OG-239: the session also composes the finished production parts of the other clusters, one
// instance each, fed to every part that takes them (WORLD_LOAD.md "OG-239"):
//   K03  RetailWorldLevelObjectTargets (the loader's targets / highlights) and RetailLockExplosionTargets,
//        both over the session's Lock::s_lock
//   K08  RetailWorldVehicleScene (OG-193): the K08 rows of the RetailVehicleHost facade
//   K09  RetailWorldVehiclePhysics: the K22 spawn host's vehicle / physic callees
// OG-196: K45  RetailWorldVehicleAttributes (a Vehicle's PhysicAttributes over the step-6 terrain: the
//        RetailVehicleHost::createPhysicAttributes row, the K09 height-owner lookup and the
//        ContactFilter's SetCurrentJumpShape of a Vehicle) and RetailWorldEligibleVehicles
//        (GS3DStuff::update's vehicle vector, the RetailWorldVehicles of the physics step)
//   K10  RetailWorldVehicleWorld (OG-198): the K10 rows of the RetailVehicleHost facade (PlayerTest
//        statistics, ScriptManager, EventManager, Explosion, the AI target) over the session's Player,
//        K13 state, EventManager, ScriptManager and Explosion statics, the application Randomizer, the
//        borrowed K15 explosion host and the K21 owner
//   K11  RetailWorldHud over the application's CHudManager (RetailHud), and its K04 adapter
//        RetailWorldPlayerHud (the Player host's HUD part)
//   K13  RetailAchievementState (bound to the loader's GSLoading::s_bGameLoaded word) and
//        RetailWorldAchievements (the K04 Player host's and the K28 world's AchievementManager)
//   K22  RetailWorldSpawnHost (OG-201)
//   K27  RetailWorldKindsHost (OG-195) over the application's CameraManager / CHudManager MiniMap /
//        MenuManager, the session's ScriptManager, Mission, WantedLevelManager, Player and K13 part (the
//        canonical creators' RetailLevelObjectKindsHost)
//   K28  RetailWorldScriptGame over RetailWorldSessionScriptGameOwners (the K02 boundary's script game)
//   K30  RetailWorldMissionHost (OG-217) over the session's K11 HUD, ScriptManager, WantedLevelManager,
//        Player and K13 state (the K02 boundary's missionHost)
//   K32  RetailWorldWantedHost (OG-219) over the session's K11 / K13 parts (the K02 boundary's wanted world)
// OG-254: ScriptManager::update 0x33f511's world callees, composed in the OG-259 order:
//   K31  RetailWorldScriptManagerSetupObjects (the adapter: the ScriptManager::setup objects of K29, resolved
//        per call), RetailWorldRewardHost (CHudManager +0xb4 Reward: the K30 host's reward / rewardHost),
//        RetailWorldReviveHost and RetailWorldMissionManagerHost (the ScriptManager +0x40 Revive slot owner)
//   K29  RetailWorldScriptManagerHost (ScriptManager::setup 0x33ea88's objects; its Revive slot is the K31
//        RetailWorldMissionManagerHost; the single owner of the ScriptManager +0x4e byte K32 / K27 / K41 read)
//   K41  RetailWorldSave (OG-228): the K30 host's SaveGame::SampleAndSave source over the K28 owners
// OG-210: K14  RetailWorldWeaponHost / RetailWorldWeaponManagerHost / RetailWorldPlayerWeaponHost (every
//        RetailWeaponHost / RetailWeaponManagerHost / RetailPlayerWeaponHost row; their K11 / K13 rows
//        are the session's parts, K12 playSound is the session's RetailWorldSound)
// OG-212: K16  RetailWorldRocketHost (world_host_rocket.h): every RetailRocketObjectHost row (and, through
//        RetailRocketObject's Bridge, every RetailRocketHost row) over the K14 weapon host, the physics
//        world, the height terrain, the Player and the session's K12 RetailWorldSound (playSound); the
//        canonical creators' Rocket host
// OG-199: K12  RetailWorldSound (world_host_sound.h) over the application's RetailAudio (owners.audio): the
//        one SoundManager view of the world, fed to the K14 weapon hosts, the K08 vehicle scene, the K04
//        Player host, the K30 mission host (and, per call, the application's K21 AI and K17 NPC hosts)
// OG-202: K24  RetailWorldCamera (world_host_camera.h): the camera callees' world owners (Vehicle,
//        FPSCamera / PlayerTest, CControlManager, MenuManager, TouchScreenBase, lrand48, the Explosion
//        shake timer, the K12 listener), bound into the session host's OG-173 RetailPlayerCameraHost
// OG-211: K15  RetailWorldExplosion (world_host_explosion.h): the production RetailExplosionHost over
//        the session's s_world, LevelObject::s_type, GameObjectManager lists, SpawnPoint pool, Player, root, DefaultFactory
//        animator database and the K03 Lock rows; the application's K15 facade forwards every row to it
// OG-280: the session also composes (one instance each, borrowers declared after their owners):
//   K08  VehicleHost: the production RetailVehicleHost facade over every row of the K08 / K09 / K10 / K12 /
//        K13 / K45 parts (vehicleHost())
//   K17  RetailWorldNpcHost (OG-194) over RetailWorldSessionNpcView, the application K21 AI owner
//        (AIManager::getInstance resolved per call), the K19 bindings / combat, the NpcSeatPart (Character::
//        copyVehiclePhysicInfo; enterVehicle / getOutOfVehicle throw), the NpcScriptPart (K10 taggedKilled),
//        the K12 sound and the K13 achievements (resolved per call): the RetailNpcHost / RetailCharacterHost
//   K18  RetailWorldCharacterCombat (OG-206), K19 RetailWorldNpcCombat / RetailWorldNpcCombatBindings
//        (OG-207; combatWeapon is the K17 host's weaponState)
//   K20  RetailWorldNpcVehicles (OG-208): the K20 seats of the K21 AI, the K22 spawn, K29 and K18 / K19
//   K21  RetailWorldLevelObjectSight (OG-271): LevelObject::canSeeLevelObject / CastRay of the AI sight;
//        RetailWorldSessionAiParts is the application K21 AI owner's dependencies over this session
//   K06  RetailWorldPlayerVehicle (OG-204): the Player host's vehicle part and GS3DStuff::s_vehicle
//   K25 / K26 / K44  RetailWorldControlsFoot / Drive / Ui under RetailWorldControlHost (OG-213 / OG-214 /
//        OG-215): the session host's CControlManager RetailControlHost
// OG-280b: phase B:
//   K33  RetailWorldScriptHost (OG-270 / OG-292), the Script VM's RetailScriptHost over the K33 RetailWorldScriptObjects,
//        K34 RetailWorldScriptVehicles (the K09 part's callees), K35 RetailWorldScriptNpcs (the application K21
//        owner's RetailWorldAiScriptNpcsOwners), K36 RetailWorldScriptPlayer, K38 RetailWorldScriptUi (the K29
//        host's +0x28 / +0x38 AnimObjects) and K37 RetailWorldScriptFlow (over RetailScriptFlowFacadeWorld,
//        bindFlow); updateScripts binds it to the Script VM for each ScriptManager::update
//   K33  RetailWorldSessionMissionTargets: the K30 Mission conditions' targets
//   K38 / K42  RetailWorldSessionTutorial: MenuManager::setTutorialIds and (OG-351) pushState<GSBlockingTutorial>
// The facades whose other methods are unported (K15, K23, K27) forward the rows of these parts to the
// accessors below. The facades, the unported dependencies of these parts (K04 Respawn) and the
// application owners are borrowed through RetailWorldSessionOwners. Nothing here is a default or a stub.

#include "TouchScreenBase.h"
#include "game_assets.h"
#include "navigation_loader.h"
#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_actor_animation_host.h"
#include "retail_actor_graph.h"
#include "retail_batch_grid.h"
#include "retail_collada_animator.h"
#include "retail_contacts.h"
#include "retail_gs_blocking_tutorial.h"
#include "retail_gs_busted_menu.h"
#include "retail_gs_failure.h"
#include "retail_height.h"
#include "retail_menu.h"
#include "retail_minimap.h"
#include "retail_physic_material_types.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_randomizer.h"
#include "retail_scene.h"
#include "retail_session.h"
#include "retail_state_machine.h"
#include "retail_visibility.h"
#include "retail_world.h"
#include "retail_world_load.h"
#include "world_host_achievements.h"
#include "world_host_ai.h"
#include "world_host_boundary.h"
#include "world_host_contacts.h"
#include "world_host_controls.h"
#include "world_host_controls_drive.h"
#include "world_host_controls_ui.h"
#include "world_host_hud.h"
#include "world_host_kinds.h"
#include "world_host_mission.h"
#include "world_host_mission_flow.h"
#include "world_host_npc.h"
#include "world_host_npc_combat.h"
#include "world_host_npc_combat_binding.h"
#include "world_host_npc_vehicle.h"
#include "world_host_player.h"
#include "world_host_rocket.h"
#include "world_host_save.h"
#include "world_host_script_facade.h"
#include "world_host_script_manager.h"
#include "world_host_player_attack.h"
#include "world_host_player_frame.h"
#include "world_host_player_vehicle.h"
#include "world_host_player_script.h"
#include "world_host_script_game.h"
#include "world_host_camera.h"
#include "world_host_explosion.h"
#include "world_host_gs3d.h"
#include "world_host_sound.h"
#include "world_host_spawn.h"
#include "world_host_targets.h"
#include "world_host_vehicle_attributes.h"
#include "world_host_vehicle_physics.h"
#include "world_host_vehicle_scene.h"
#include "world_host_vehicle_world.h"
#include "world_host_visibility.h"
#include "world_host_wanted.h"
#include "world_host_weapon.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class RetailWorldSideMissions;

// ---------------------------------------------------------------- device clock
// Application::GetDevice()->getTimer()->getRealTime(): unsigned milliseconds of one clock epoch.
// The original is os::Timer::getRealTime 0x1e0910: gettimeofday wall-clock milliseconds as a u32
// (an epoch of 1970). The Windows runtime's single clock is std::chrono::steady_clock
// (WORLD_UPDATE.md "Clock and host integration contract"), so the native value is the
// milliseconds since this timer was built, truncated to 32 bits (it wraps). Only differences of
// these values are meaningful; the absolute value differs from the original's by its epoch.
// OG-335: a non-NULL source replaces the steady_clock (a deterministic test clock); it must outlive the timer.
class RetailDeviceTimer final : public RetailScenePoolTimer {
  public:
    explicit RetailDeviceTimer(RetailScenePoolTimer *source = nullptr)
        : epoch(std::chrono::steady_clock::now()), source(source) {}
    std::uint32_t getRealTime() override;

  private:
    std::chrono::steady_clock::time_point epoch;
    RetailScenePoolTimer *source;
};

// ---------------------------------------------------------------- video driver options
// CNullDriver +0x100, the option word IVideoDriver::setOption (vt+0x1d4) writes. The CNullDriver
// ctor 0x2c19a5 stores 0x12 (0x2c1a86); the CCommonGLDriver ctor does not change it.
class RetailVideoDriverOptions {
  public:
    static constexpr std::uint32_t initialOptions = 0x12;
    // CCommonGLDriver::setOption 0x2c5a51: CNullDriver::setOption 0x2bf775 (value: a nonzero
    // option & 0xf first clears bits 0..3, then options |= option; !value: options &= ~option),
    // then, only for (option & 0x80) && !value, the driver's vt+0x1d8 call and the +0x544 test
    // that sets 0x80 again. That branch is GL renderer state with no native owner: it throws.
    // The world load passes (128, true) at step 1 and (16, false), (16, true) at step 7
    // (RetailSessionHost::createSkyBox, 0x2e001e for the latter). It is application-lifetime state
    // (the video driver), borrowed by the session.
    void setOption(std::uint32_t option, bool value);
    // OG-381: CNullDriver::setOption 0x2bf775 alone (the session boundary's CCommonGLDriver::setOption owns the
    // flush tail: RetailWorldSessionBoundary::driverSetOption) and CNullDriver::getOption 0x2bf761 ((word & option)
    // != 0).
    void setNullDriverOption(std::uint32_t option, bool value);
    bool getOption(std::uint32_t option) const { return (word & option) != 0; }
    std::uint32_t options() const { return word; }

  private:
    std::uint32_t word = initialOptions;
};

// ---------------------------------------------------------------- CGameFactory / CCarFactory
// CColladaDatabase::constructScene(name, factory) 0x297ddd over one CResFileManager load per
// name (the shared RetailActorLoadedResource), one fresh RetailActorScene per call.
//   * CGameFactory (getInstance 0x2db9a9) differs from DefaultFactory only in createNode 0x2dbf59:
//     an SNode whose `billboard` property atoi's to 1 becomes a CustomBillboardSceneNode. OG-402: its
//     vtable 0x4a8ae8 keeps CColladaFactory's createSkin / createSkinNode / createMorph, so every
//     scene gets the DefaultFactory RetailActorDeformationPipeline (unregistered), whose ownership
//     the returned reference shares; skin registration and render 0x2b26c9 read it.
//   * CCarFactory (getInstance 0x3081b5) composes the car skin / morph nodes: every scene gets
//     the CarFactory RetailActorDeformationPipeline (the eager CCarMorphingMesh,
//     ACTOR_DEFORMATION.md), registered with the session's RetailVehicleSceneBindings
//     (retail_collada_animator.h) for RetailVehicleHost::rootRecord. The returned reference shares
//     ownership with that composition, so the scene and its composition die together.
//   * OG-235: constructScene(name, factory) always passes true to constructScene(bool) 0x297e18, so
//     every construction ends with the animator tail on the session's DefaultFactory database
//     (RetailColladaAnimatorDatabase::attachSceneAnimator: both factories inherit
//     CColladaFactory::createAnimator 0x29d395): the root carries the resource's
//     CSceneNodeAnimator when it has one, none otherwise. Both factories run it (OG-246: the
//     CGameFactory pool scenes' colour 21..25 and CFloat emitter 28..46 track classes are
//     RetailColladaAnimator's; WORLD_LOAD.md "Factory animator tail").
class RetailColladaSceneFactory final : public RetailLevelObjectFactory {
  public:
    enum class Kind { gameFactory, carFactory };
    RetailColladaSceneFactory(FileSystemBase &, RetailColladaAnimatorDatabase &animators, Kind,
                              RetailVehicleSceneBindings *carBindings = nullptr);
    ~RetailColladaSceneFactory() override;
    RetailColladaSceneFactory(const RetailColladaSceneFactory &) = delete;
    RetailColladaSceneFactory &operator=(const RetailColladaSceneFactory &) = delete;

    std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override;
    // CColladaDatabase::constructNode(scene, node, factory) 0x2971c9 (OG-247): one SNode subtree under a
    // fresh root, without the animator tail (RetailActorScene::constructNode). CCarFactory throws.
    std::shared_ptr<RetailActorScene> constructNode(const std::string &scene, const std::string &node) override;
    // The live construction that owns `scene`, or null for a scene this factory did not build.
    std::shared_ptr<RetailActorScene> owner(const RetailActorScene &scene) const;
    Kind kind() const { return factoryKind; }

  private:
    FileSystemBase &files;
    RetailColladaAnimatorDatabase &animators;
    Kind factoryKind;
    RetailVehicleSceneBindings *bindings;
    std::map<std::string, std::shared_ptr<RetailActorLoadedResource>> loaded;
    std::map<const RetailActorScene *, std::weak_ptr<RetailActorScene>> built;
};

// ---------------------------------------------------------------- borrowed owners
// OG-199: the K30 mission host's other-cluster owners except its K12 sound, which is the session's
// RetailWorldSound (the session builds the host's RetailWorldMissionDependencies from both). OG-254: its
// K41 save source and K31 Reward are the session's (RetailWorldSave, RetailWorldRewardHost); these are the
// application owners the session's K29 / K31 hosts read. OG-280b: the K33 targets are the session's
// (RetailWorldSessionMissionTargets, missionTargets()).
struct RetailWorldSessionMissionOwners {
    // CHudManager +0x20 "./huds.bsprite" (Application::Init): the Reward / Revive / skip-button sprite.
    const RetailSprite &hudSprite;
    // Application::GetScreenDimensions 0x2d483d: the video driver's screen size {width, height} (also the
    // CCameraSceneNode aspect of GS3DStuff::updateVisibility's view frustum).
    std::function<std::array<std::int32_t, 2>()> screenDimensions;
    // MenuManager::hideDialogArrow 0x2e41a9's RenderFX::SetVisible("dialogArrow", false): MenuRuntime::
    // setDialogArrow (the K31 RetailWorldMissionFlowMenuBinding; an empty function throws there).
    std::function<void(bool)> setDialogArrow;
};

// OG-239: what the session borrows. The application owners are application-lifetime state of the
// original (Application::Init, class statics); the rest are the facades and the parts of the
// clusters that have no production owner yet, each a constructor dependency (no defaults). The
// production parts of K03 / K09 / K11 / K13 / K22 / K28 are the session's own (see the class).
struct RetailWorldSessionOwners {
    // ResStream / CResFileManager, and SaveGame::GetDefaultFilename's save directory (K28 LoadAndApply).
    ResourceFileSystem &files;
    // ---- application owners
    std::int32_t windowWidth;                 // sWindowWidth at step 4 (retailBatchCityStream)
    RetailVideoDriverOptions &driverOptions;  // the video driver's CNullDriver +0x100 option word
    std::int32_t &targetFrameRate;            // Application +0x58 (set by step 1)
    // SoundManager (application lifetime; OG-151: vulkan.cpp CityRender::audio). The session's K12
    // RetailWorldSound and the K02 session host (step 13) are views of it.
    RetailAudio &audio;
    RetailCameraManager &camera;              // CameraManager
    const RetailMainMenuState &mainMenu;      // MenuManager::getState("MainMenu")
    RetailMaterialRendererRegistry &materialRenderers;
    const std::shared_ptr<RetailMaterialRenderer> &applicationMaterialRenderer;
    RetailMenuManager &menu;                  // MenuManager::getInstance
    TouchScreenBase &touchScreen;             // Application::GetTouchScreen (Application +0x2c)
    // CHudManager (Application +0x4c, Application::Init): its MiniMap (+0x88) and the Map singleton
    // (Map::getInstance 0x2dbb59) are RetailHud::minimap() / map(). The session's K11 RetailWorldHud
    // binds it (hud()).
    RetailHud &hud;
    bool &hudInCutscene;                      // bIsInCutscene 0x4b67b0 (CHudManager::show clears it)
    RetailWorldHudControls &hudControls;      // CHudManager +36 AnalogStick / CControlManager +8 (K25)
    RetailIrrlichtRandomizer &randomizer;     // the application's irr::os::Randomizer
    RetailRandom48 &random;                   // the application's lrand48 stream
    RetailFailureCutsceneStatics &failureCutscenes; // GSFailure::s_bCutscene* (.bss, K28 setFlag / LoadAndApply)
    // ---- facades of other clusters (HOST_INVENTORY.md); their production parts are the session's.
    // OG-280: the K08 RetailVehicleHost facade, the K17 RetailNpcHost / RetailCharacterHost and the K25
    // RetailControlHost are the session's own (vehicleHost(), npcHost(), controlHost()).
    RetailWeaponReloadSound &reloadSound;       // Character::checkForWeaponReload's sound
    RetailExplosionHost &explosionHost;         // K15 (its K03 Lock rows: lockExplosionTargets())
    // K23 (OG-200): the session composes RetailWorldContactHost / RetailWorldVisibilityHost and (OG-274)
    // their parts: RetailWorldContactCharacters (Character +196 / PlayerTest +372, also the K09
    // notifyHitNPCofDespawn words) and RetailWorldVisibilityNodes (Explosion::s_explosion over the K15
    // part, Character::m_bloodSplash over the session's K18 RetailWorldCharacterCombat since OG-280).
    // ---- unported dependencies of the session's parts
    // K21 (OG-209): the AIManager::getInstance 0x2dbae9 owner and the AI views (the K09 / K22 spawn
    // bindings). Built by the application before the session (it outlives the session's
    // EventManager); the session runs its GS3DStuff::unload clean. OG-280: its other-cluster
    // dependencies are the session's parts (RetailWorldSessionAiParts forwards to them).
    RetailWorldAi &ai;
    RetailVehicleSceneTextureFiltering &vehicleTextureFiltering; // K04 texture filters: SetMaterialFiltering (K08)
    // K04 (OG-190): the Player host's other-cluster parts (its K11 part is the session's HUD adapter, its
    // K06 part the session's RetailWorldPlayerVehicle since OG-280).
    RetailPlayerCombatSource &playerCombat;     // K05: the Player's combat view (K03 targets, K14 Character::ready)
    // K28 (OG-192): ScriptManager::loadGame / resetGame's other-cluster callee. Its K14 PlayerTest::switchWeapon
    // callees are the session's playerWeaponHost() (OG-210).
    RetailPlayerRespawn &playerRespawn;         // K04: PlayerTest::Respawn 0x3049e5
    // K02 (OG-191): the session builds its RetailWorldSessionBoundary over these.
    RetailVideoDriverState &driver;             // the video driver's textures, fog and orientation
    // OG-283a: GS3DStuff::s_orientation 0x4b539c / b_isAutoOri, the application's one RetailGS3DOrientation
    // (next to its RetailVideoDriverState); OG-280: lent to the session's K44 RetailWorldControlsUi.
    RetailGS3DOrientation &orientation;
    // K30 (OG-217): the session composes RetailWorldMissionHost; these are its application owners (the
    // CHudManager sprite, the screen size and the dialog arrow). Its K31 Reward host, K41 SaveGame source, K12
    // sound and (OG-280b) K33 targets are the session's.
    RetailWorldSessionMissionOwners mission;
    // OG-280b: the tutorial owner of K32 / K27 / K44 / K33 / K38 (MenuManager::setTutorialIds +
    // pushState<GSBlockingTutorial>, K38 / K42) is the session's RetailWorldSessionTutorial over `menu`.
    // OG-249: the application StateMachine (Application +0x40 = StateMachine::getInstance(), Application::Init
    // 0x2d566c). GSLoading / GS3DStuff run on it; the K27 host's Shop::trigger pushState<GS*Menu> (K42, formerly
    // the borrowed kindsMenus) push onto it through the session's RetailApplicationStates.
    StateMachine &stateMachine;
    // OG-249: GSLoading's application callees (TouchScreenBase disable / enable / clear, MenuManager::setText,
    // m_background "./splash.bsprite" and GSLoading::draw's video driver calls).
    RetailLoadingScreen &loadingScreen;
    // OG-335: the clock behind the session's device timer (RetailDeviceTimer). NULL (the application) is the
    // steady_clock; a test passes a clock it advances itself, so the elapsed time GS3DStuff::update hands to the
    // list-1 objects (SpawnPoint timers), scripts and physics does not depend on how long the load took.
    RetailScenePoolTimer *deviceClock = nullptr;
    // OG-358: Application +0x68, the "draw the scene" byte (RetailApplication::drawAllWord): Application::SetDrawAll
    // 0x2d3c95 (load step 13) writes it through the session host and Application::_Draw 0x2d4fe1 reads it. NULL (no
    // application): the session host's setDrawAll throws.
    bool *applicationDrawAll = nullptr;
    // OG-367: irr::os::Timer's virtual timer (RetailVirtualTimer), borrowed. Its statics are process-global and
    // CIrrDeviceStub's ctor (initTimer 0x1e095c, reached from appInit 0x2d2758's createDevice 0x2d27ce) starts it once
    // at device creation, before Application::InitWin32 / Init; it runs for the device's life, so a later session
    // continues its time rather than restarting it at 0. The application owns it over the device clock
    // (startup_loop.cpp presentImages); a test injects its own. NULL: RetailWorldSession::virtualTimer() throws.
    RetailVirtualTimer *virtualTimer = nullptr;
    // OG-398: ScriptManager +0x4e's application owner (RetailApplication::scriptManagerTutorials), handed to the K29
    // host. NULL (no application): the K29 host holds its own word.
    RetailScriptManagerTutorials *scriptManagerTutorials = nullptr;
    // OG-407: Application +0x44, the application's one StringManager (RetailApplication::strings, retail_text.h). The
    // session binds it to its readers of Application +0x44: the HUD touch input's StringManager::formatAmount 0x34b3c5
    // (Cash::drawCash 0x327a71, RetailWorldHudInput::bindStrings) and the K40 side missions' StringManager::getString
    // 0x34bb5d (RetailWorldSideMissions::bindStrings). NULL (no application): both throw naming the StringManager.
    RetailStringManager *strings = nullptr;
    // OG-479: AchievementManager::s_achievementManager, the application-lifetime manager (Application::Init) the menus
    // kept (MenuRuntime::achievementManager). The session's K13 AchievementManager is a copy of it reading the loader's
    // GSLoading::s_bGameLoaded word, so the menu's progress carries into the game (the reverse of OG-478's
    // MenuRuntime::adoptAchievements). NULL (no application): a fresh manager over the retail catalogue.
    const RetailAchievementState *achievements = nullptr;
    // OG-515: DIAGNOSTIC ONLY (OPENGANGSTAR_OG515_UNSORTED_480=1, vulkan.cpp): an sWindowWidth for the runtime
    // CCustomSceneManager::drawAll 0x2d87a9's `> 800` sort gate (retailDrawAllSortGate, 0x2d88e4..0x2d88ec and the
    // transparent pass) other than `windowWidth`. Unset in every normal run: the gate reads `windowWidth` (854 at the
    // default: both lists sort, the actor entries through their SMaterial word images, retailActorMaterialWords /
    // RetailWorldSessionBoundary::actorMaterialWords). OG-508's PORT DEVIATION (the gate kept at 480) is gone; the
    // diagnostic shows which pins the sorted drawAll moves. The step-4 compile stream always reads `windowWidth`.
    std::optional<std::int32_t> diagnosticDrawAllWindowWidth;
};

class RetailWorldSession;

// OG-280: the K21 RetailWorldAi's other-cluster dependencies (RetailWorldAiDependencies) over a world
// session's production parts. The application builds RetailWorldAi before the session (it outlives the
// session's EventManager), so each row resolves the session at the call (`resolve`; NULL throws, naming the
// row) and forwards to its part:
//   characters (K17)      combat: RetailWorldNpcHost::combat (the NPC's RetailNpcCombatBinding);
//                         getOutOfVehicle: RetailWorldNpcHost (its K20 seat part: Character::getOutOfVehicle
//                         0x2f4ead, the OG-350 retail_character_vehicle.h body over the K19 bindings); show:
//                         Character::show 0x2f4659 is the NPC's RetailCharacter::show (OG-349)
//   npcVehicles / seats   the session's K20 RetailWorldNpcVehicles
//   playerHost (K04)      the session's step-9 RetailWorldPlayerHost
//   vehicleAttributes     the session's K45 RetailWorldVehicleAttributes
//   sight                 the session's K21 RetailWorldLevelObjectSight (OG-271)
//   sound (K12)           the session's RetailWorldSound
class RetailWorldSessionAiParts final : public RetailWorldAiCharacterCallees,
                                        public RetailWorldAiSeats,
                                        public RetailSpawnSeatVehicles,
                                        public RetailWorldAiVehicleAttributes,
                                        public RetailWorldAiSight,
                                        public RetailWorldAiSound {
  public:
    explicit RetailWorldSessionAiParts(std::function<RetailWorldSession *()> resolve);
    RetailWorldSessionAiParts(const RetailWorldSessionAiParts &) = delete;
    RetailWorldSessionAiParts &operator=(const RetailWorldSessionAiParts &) = delete;
    RetailWorldAiDependencies dependencies();

    RetailNpcCombatContext combat(RetailNpc &) override;
    void show(RetailNpc &) override;
    void getOutOfVehicle(RetailNpc &, bool, bool) override;
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) override;
    RetailVehicle &vehicle(RetailCharacterVehicle &) override;
    RetailHeightController &heightController(RetailVehiclePhysicAttributes &) override;
    bool canSeeLevelObject(RetailLevelObject &self, RetailLevelObject &other, RetailAiPoint &point) override;
    bool castRay(RetailLevelObject &self, const RetailAiPoint &start, const RetailAiPoint &direction,
                 RetailAiPoint &point, RetailAiPoint &normal, RetailLevelObject *&object, bool detailed) override;
    void playCombatSfx(std::int32_t id) override;

  private:
    RetailWorldSession &session(const char *row);
    std::function<RetailWorldSession *()> current;
};

// OG-280b (K38 / K42): the in-game tutorial owner of the K32 wanted host, the K27 kinds host, the K44 controls,
// the K33 facade's world rows and the K38 script UI part, over the application's MenuManager:
//   setTutorialIds        MenuManager::setTutorialIds 0x2e3e8d: +0x48 = first, +0x4c = second
//                         (RetailMenuManager::setTutorialIds)
//   pushBlockingTutorial  StateMachine::getInstance 0x2d44c5 ->pushState<GSBlockingTutorial> 0x3391f1
//                         (OG-351 retailPushGSBlockingTutorial, retail_gs_blocking_tutorial.h) on the application
//                         StateMachine over the GSBlockingTutorial host: ctor 0x2e0cf5 (TouchScreenBase::clear,
//                         ScriptManager::pause, CHudManager::lock, MenuManager popAll / getDepth / hideTexts /
//                         push("BlockingTutorial")), update 0x2e0c89 (popState once the menu is dismissed), dtor
//                         0x2e0cd1 (showTexts, CHudManager::unlock, ScriptManager::resume)
// It records the live GSBlockingTutorial states (set when a state is created, before _pushState; cleared by its
// destructor): the session pops the application StateMachine until none is left. The original pushes another
// state for each call (the host holds no per-state object), so several may be live.
class RetailWorldSessionTutorial final : public RetailWorldWantedTutorial {
  public:
    RetailWorldSessionTutorial(RetailMenuManager &menu, StateMachine &machine, RetailGSBlockingTutorialHost &host)
        : manager(menu), sm(machine), stateHost(host) {}
    void setTutorialIds(std::int32_t first, std::int32_t second) override;
    void pushBlockingTutorial() override;

    // The topmost live GSBlockingTutorial of this owner (or NULL) and their count.
    RetailGSBlockingTutorial *blockingTutorialState() const { return live->empty() ? nullptr : live->back(); }
    std::size_t blockingTutorialCount() const { return live->size(); }

  private:
    RetailMenuManager &manager;
    StateMachine &sm;
    RetailGSBlockingTutorialHost &stateHost;
    std::shared_ptr<std::vector<RetailGSBlockingTutorial *>> live =
        std::make_shared<std::vector<RetailGSBlockingTutorial *>>();
};

// OG-280b (K33): the K30 Mission's condition targets (RetailMissionConditionSlots::Frame::findTarget) over this
// session. The original condition objects keep the LevelObject* that ScriptManager::missionRegisterCondition
// 0x33e869's opcode passed; the native conditions keep its LevelObject +0x1c name (RetailWorldScriptFlow). The
// object is GameObjectManager::GetGameObjectByName 0x315069 of that name on s_gom (lists 0, 2, 1; no respawn),
// nullopt when no object has it, and its state is what the condition evaluates read:
//   position      LevelObject vt+0x30 GetPosition (MissionConditionStayWithin::evaluate 0x33820d, StayBetween)
//   dead          LevelObject vt+0x54 isDead (MissionConditionProtectNPC::evaluate 0x337931, ProtectCar 0x3376b9)
//   exploded      Vehicle +0x1a5 (ProtectCar 0x3376ce): the K34 vehicleExploding read; false for another class
//   photographed  LevelObject vt+0x68 isPhotographed (MissionConditionPhotographQuickly::evaluate 0x337477): the
//                 K33 isPhotographed read
// Throws before GameObjectManager::Setup (no s_gom).
class RetailWorldSessionMissionTargets final : public RetailWorldMissionTargets {
  public:
    explicit RetailWorldSessionMissionTargets(RetailWorldSession &session) : s(session) {}
    std::optional<RetailMissionTargetState> target(std::string_view name) override;

  private:
    RetailWorldSession &s;
};

class RetailWorldSession {
  public:
    explicit RetailWorldSession(const RetailWorldSessionOwners &);
    ~RetailWorldSession();
    RetailWorldSession(const RetailWorldSession &) = delete;
    RetailWorldSession &operator=(const RetailWorldSession &) = delete;

    // OG-486: which GS3DStuff teardown the destructor runs. tearDown (the default): GS3DStuff::tearDown 0x2df419, as
    // Application::Quit 0x2d4d1c calls it (no ScriptManager::unload; ScriptManager::tearDown 0x33fda9 frees the
    // Mission after GameObjectManager::Clear, with no update between). unload: GS3DStuff::unload 0x2de919, as
    // Menus::Map::Update's quit to the main menu calls it (0x2ebc2a): ScriptManager::unload 0x33fcb0 (call 0x2de94c)
    // deletes the Mission, its conditions and the scripts between AIManager::clean 0x2de944 and Clear 0x2de958.
    // beginUnload selects unload; ApplicationWorld::quitToMainMenu calls it right before it releases the session.
    enum class Teardown { tearDown, unload };
    void beginUnload() { teardown = Teardown::unload; }
    Teardown teardownPath() const { return teardown; }
    // OG-486: the GameObjectManager destroy guard (RetailGameObjectManager::setDestroyGuard, bound by
    // bindManagerOwners). Throws std::logic_error when `object` is a Vehicle that a live MissionConditionDriveWell of
    // this session's Mission still reads, unless the GS3DStuff::tearDown Clear has begun (there the original's
    // conditions keep a dangling Vehicle* that nothing reads again; the port's adapter then throws at any read,
    // OG-472). The original frees a Vehicle only in that Clear, in SpawnPoint::ClearAllSpawnInstances after it, or in
    // GS3DStuff::unload's Clear after ScriptManager::unload deleted every condition.
    void levelObjectDestroyGuard(RetailLevelObject &object);
    // OG-486: whether a live (not yet deleted) MissionConditionDriveWell slot of the K30 Mission reads `vehicle`.
    bool driveWellHeld(const RetailVehicle &vehicle);

    // OG-249: StateMachine::switchState<GSLoading> 0x2e7479 on the application StateMachine: a
    // RetailGSLoading over this session's loader (operator new + GSLoading() first, then _switchState:
    // the states below run their dtor and are deleted, then GSLoading::ctor 0x2e2ce5). Throws while a
    // GSLoading or GS3DStuff of this session is on the machine.
    void enterLoading();
    // OG-249: one Application::_Update state-machine step, StateMachine::update(elapsedMs) 0x2d6369 on the
    // application StateMachine (the top state's update: GSLoading::update 0x2e2c09 while loading, then
    // GS3DStuff::update 0x2e078d); after it, the owners that exist only after GameObjectManager::Setup
    // (step 2) are bound once (RetailSpawnPointSystem, RetailWeaponGameObjects). Returns true on the
    // update whose GSLoading switched to GS3DStuff.
    bool update(double elapsedMs);
    void releaseGoneVehicle(); // OG-701, called by update(): a car without a scene leaves +192 and the MiniMap's +0x44
    // OG-701: a diagnostic for automated runs, off unless OPENGANGSTAR_CONTROL_WATCH=<frames> is set. The session prints
    // one line to stderr when the player has had no way on for that many frames in a row while no cinematic, menu,
    // tutorial or failure is up: the controls locked, a car interaction (+372) unfinished, or health 0 without a failure.
    struct ControlWatch {
        struct Frame {
            bool busy = false, locked = false, dead = false;
            std::int32_t carState = 0;
        };
        int limit = 0; // 0: off
        int locked = 0, dead = 0, inCar = 0;
        std::string frame(const Frame &now); // the line to print, or empty
    };

    // ---- state views
    RetailWorldLoader &loader() { return *worldLoader; }
    // GSLoading +4 / +8 (RetailGSLoadingOwners::state: held here, they outlive the GSLoading).
    const RetailLoadingState &loading() const { return loadingState; }
    RetailGSLoading *loadingStateObject() const { return gsLoading; } // the live GSLoading of this session
    RetailGS3DStuff *gameState() const { return gs3dStuff; }         // the live GS3DStuff of this session
    RetailApplicationStates &applicationStates() { return appStates; }
    RetailSessionHost &host() { return *sessionHost; }
    RetailWorldSessionBoundary &boundary() { return *boundaryHost; } // K02 (OG-191)
    RetailWorldLoadHost &frontier();
    RetailLoadingHost &loadingHost();
    RetailActorGraph &graph() { return actorGraph; }
    RetailScenePoolManager &pools() { return *scenePools; }
    RetailLevelObjectTables &tables() { return levelTables; }
    RetailPhysicAttributesWorld &physics() { return physicsWorld; }
    RetailDeviceTimer &timer() { return deviceTimer; }
    // OG-358: irr::os::Timer (RetailVirtualTimer): appRun 0x2d26cc ticks it before Application::Update, and
    // CCustomSceneManager::update 0x2d7179 reads getTime 0x1e088c. OG-367: the device's timer
    // (RetailWorldSessionOwners::virtualTimer), not the session's; throws when the owners passed none.
    RetailVirtualTimer &virtualTimer();
    RetailColladaSceneFactory &gameFactory() { return *cGameFactory; }
    RetailColladaSceneFactory &carFactory() { return *cCarFactory; }
    RetailVehicleSceneBindings &vehicleSceneBindings() { return *vehicleBindings; }
    RetailColladaAnimatorDatabase &animatorDatabase() { return *animators; }
    RetailCanonicalGameObjectFactory &creators() { return *canonicalCreators; }
    RetailActorAnimationGlobals &animation() { return *animationGlobals; }
    RetailCharacterGlobals &characterGlobals() { return character; }
    RetailCharacterCombatGlobals &combatGlobals() { return combat; }
    RetailNpcGlobals &npcGlobals() { return npc; }
    RetailLevelObjectKindsGlobals &kindGlobals() { return kinds; }
    // OG-258: libc lrand48's one stream, the application's RetailRandom48 (RetailWorldSessionOwners::random).
    RetailRandom48 &random() { return o.random; }
    RetailExplosionGlobals &explosionGlobals() { return explosion; }
    RetailPlayerGlobals &playerGlobals() { return playerStatics; }
    RetailFactions &factions() { return factionTable; }
    std::int32_t &playerContext() { return contextWord; } // PlayerTest +428
    RetailWeaponAmmo &ammo() { return weaponAmmo; }
    RetailVideoDriverOptions &driverOptions() { return o.driverOptions; }
    std::int32_t targetFrameRate() const { return o.targetFrameRate; } // Application +0x58
    // PhysicAttributes::MATERIAL_TYPE_* (step 6). Character, NPC, Player and canonical vehicles are
    // bound to it by the session, and so are the session's side missions (sideMissions(), OG-281).
    const RetailPhysicMaterialTypes &materialTypes() const { return materialTypeTable; }
    std::uint32_t lastTime() const { return worldLoader->lastTime(); }
    const CityAssets *city() const { return cityAssets.get(); }
    std::size_t visualParts() const { return visualPartCount; }
    const RetailVisibilityWorld *visibilityWorld() const { return visibility.get(); }
    // OG-373: the live city scene nodes (step 3's first part on); NULL before.
    const RetailCityScene *cityScene() const { return cityScenePart.get(); }
    const RetailBatchCityStream *batchStream() const { return batches.get(); }
    const RetailBatchGrid *batchGrid() const { return grid.get(); }
    // OG-286: the renderer's drawAll (CBatchGridSceneNode::OnRegisterSceneNode / render, RetailBatchGrid::frame)
    // updates the compiled grid node's per-frame records (CityStaticBatches' session-fed constructor).
    RetailBatchGrid *batchGrid() { return grid.get(); }
    RetailVisibilityOctTree *octTree() { return tree.get(); }
    RetailVisibilityPass *visibilityPass() { return pass.get(); }
    // OG-279: GS3DStuff::CreateStaticBodies 0x2ddf79's CollisionBodyDefs (step 4; NULL before).
    RetailGs3dCollisionBodies *collisionBodies() { return collisionBodiesPart.get(); }
    const CityScene *heightmapScene() const { return heightmap ? &heightmap->source() : nullptr; }
    // OG-325: the scene constructScene built for CreateNeighborTris 0x31cc69; its globalHeightmap()
    // is the node retained as s_heightmap (ground_height01-mesh, with its loaded absolute translation).
    const RetailHeightSceneBinding *heightmapBinding() const { return heightmap.get(); }
    const CityNavigation &navigation() const { return worldNavigation; }
    RetailHeightTerrain *terrain() { return heightTerrain.get(); }
    RetailContactListener &contactListener() { return *listener; }
    // K23 (OG-200): the listener's game bindings and GS3DStuff::updateVisibility's scene host.
    RetailWorldContactHost &contactHost() { return *contactHostPart; }
    RetailWorldVisibilityHost &visibilityHost() { return *visibilityHostPart; }
    RetailWorldContactCharacters &contactCharacters() { return *contactCharactersPart; } // OG-274
    RetailContactFilter &contactFilter() { return *filter; }
    RetailSpawnPointSystem *spawnPoints() { return spawnSystem.get(); }
    RetailWorldSpawnHost &spawnHost() { return *spawnHostObject; } // K22 (OG-201)
    RetailWeaponGameObjects *weaponObjects() { return weaponGameObjects.get(); }
    RetailWeaponManager *weaponManager() { return weapons.get(); }
    const std::shared_ptr<RetailPlayerObject> &player() const { return playerTest; } // GS3DStuff::playerTest
    RetailPhysicsOwnerState &playerOwner() { return playerPhysicsOwner; }
    // MiniMap +0x44 (followedObject). RetailMiniMap takes it as an update() argument, so the
    // session holds it for the minimap's owner.
    const RetailLevelObject *minimapFollowed() const { return followed; }
    // The one MiniMap +0x44 store (MiniMap::setFollowedObject) for every writer outside the session's own
    // GS3DStuff hosts: GSFailure::update's minimapFollowPlayer (OG-266) and CControlManager::exitCar
    // 0x32d532 / enterCar 0x32d3f4 (OG-215, K44: it uses this setter and adds none).
    void setMinimapFollowed(const RetailLevelObject *object) { followed = object; }
    // OG-190: Lock::s_lock, the world's one K03 RetailLockInstance (built by the constructor over the
    // session's owners). Every Lock consumer shares it: the Player's RetailWorldPlayerTargets, and the
    // K03 RetailWorldLevelObjectTargets / RetailLockExplosionTargets the session composes (OG-239).
    // The original deletes s_lock with Lock::clean 0x2fd055 at GS3DStuff::unload (call 0x2dea0c) and
    // GS3DStuff::tearDown (0x2df4c6), the world's teardown; natively it dies with the session.
    RetailLockInstance &lock() { return *lockInstance; }
    // The rest of the step-9 Player host composition (null before step 9's createPlayer).
    RetailWorldPlayerContext *playerContextHost() { return playerContextPart.get(); }
    RetailWorldPlayerHost *playerHost() { return playerHostFacade.get(); }
    RetailWorldPlayerTargets *playerTargets() { return playerTargetHost.get(); }
    // OG-284: the K05 RetailWorldPlayerFrame (null before step 9), the frame part of the application's
    // RetailWorldPlayerCombat (RetailWorldSessionOwners::playerCombat, built over this session's parts).
    RetailWorldPlayerFrame *playerFrame() { return playerFramePart.get(); }
    // OG-693: the host GSFailure runs over. A test calls its respawnPlayer (PlayerTest::Respawn 0x3049e5), the row that a
    // death or an arrest reaches, without the state's HUD and media.
    RetailGSFailureHost &failureHost();
    // OG-355: PlayerTest::attack 0x305a1d / Vehicle::shoot 0x310909, the CControlManager handlers' attack callees. The
    // step-9 part; a call before step 9 throws naming `callee`.
    RetailWorldPlayerAttack &playerAttack(const char *callee);
    // OG-326 + OG-284: the K07 player script part (Character::positionInVehicle 0x2f4a79) the application's
    // RetailWorldPlayerCombat routes to; null before GS3DStuff::load builds the player parts.
    RetailWorldPlayerScript *playerScript() { return playerScriptPart.get(); }
    const std::string &loadingText() const { return loadingTextBuffer; }
    // ---- OG-239: the session's production parts (built by the constructor)
    // K03 over lock(): the RetailLevelObjectWorld targets / highlights of the world loader, and the
    // RetailExplosionHost Lock rows (lockTarget / lockClearTarget) the K15 facade forwards.
    RetailWorldLevelObjectTargets &levelObjectTargets() { return *levelTargetHost; }
    RetailLockExplosionTargets &lockExplosionTargets() { return *lockExplosionHost; }
    // K15 (OG-211): the production RetailExplosionHost (every row; its Lock rows are lockExplosionTargets()).
    RetailWorldExplosion &explosionHost() { return *explosionHostPart; }
    // K09: the K22 spawn callees and the K09 rows of the K08 RetailVehicleHost facade.
    RetailWorldVehiclePhysics &vehiclePhysics() { return *vehiclePhysicsPart; }
    // K45 (OG-196): RetailVehicleHost::createPhysicAttributes (the K08 facade forwards it) over the
    // step-6 terrain and s_world, the K09 height owner and the Vehicle jump shapes of the filter.
    RetailWorldVehicleAttributes &vehicleAttributes() { return *vehicleAttributesPart; }
    // K45 (OG-196): GS3DStuff::update's eligible vehicle vector (RetailWorldUpdate's RetailWorldVehicles).
    RetailWorldEligibleVehicles &eligibleVehicles() { return eligibleVehiclesPart; }
    // OG-250: GS3DStuff::update's other function-local static, std::vector<Item*> pickables (.bss 0x4b6a74):
    // the list-0 objects with a visible scene node and LevelObject +4 bit 3, in list order (weak: the
    // GameObjectManager owns them; the original's Item* would dangle).
    const std::vector<std::weak_ptr<RetailLevelObject>> &pickables() const { return pickableObjects; }
    // OG-250: GS3DStuff::s_vehicle (.bss 0x4b69dc), the GS3DStuff static PlayerTest's door code writes
    // (RetailPlayerHost::setDoorVehicle / clearDoorVehicle) and GS3DStuff::update reads. OG-280: its one word
    // is the session's K06 RetailWorldPlayerVehicle's (the Player host's vehicle part).
    RetailPlayerObjectWord doorVehicle() const { return playerVehiclePart->doorVehicle(); }
    // OG-250: Application +0x60 accumulator / +0x64 counter (Application() 0x2d5220..0x2d5260 zeroes them),
    // the RetailWorldStepState of GS3DStuff::update's physics leaf. Documented deviation: held by the
    // session (vulkan.cpp does not drive the session yet, OG-151); GS3DStuff::wakeup / resume do not reset it.
    RetailWorldStepState &worldStep() { return worldStepState; }
    // K08 (OG-193): the K08 rows of the RetailVehicleHost facade (scene, material, sound teardown).
    RetailWorldVehicleScene &vehicleScene() { return *vehicleScenePart; }
    // K10 (OG-198): the K10 rows of the RetailVehicleHost facade (Player statistics, ScriptManager,
    // EventManager, Explosion, the AI target).
    RetailWorldVehicleWorld &vehicleWorld() { return *vehicleWorldPart; }
    // K11: CHudManager over the application's RetailHud. Its WeaponManager (Application +0x50) is
    // bound at step 9 when the session builds it. Native deviation: the WeaponManager dies with the
    // session (see `weapons`), so the application's RetailHud must not draw a weapon of a world
    // that is gone (Ammo +0x38 keeps the last RetailWeaponState switchWeapon stored).
    RetailWorldHud &hud() { return *worldHud; }
    RetailWorldPlayerHud &playerHud() { return *playerHudPart; } // the K04 Player host's K11 part
    // K13: AchievementManager (one state for the world; it reads the loader's s_bGameLoaded word).
    RetailWorldAchievements &achievements() { return *worldAchievements; }
    RetailAchievementState &achievementState() { return *achievementStatePart; }
    // K28: the K02 boundary's RetailScriptGameWorld.
    RetailWorldScriptGame &scriptGame() { return *scriptGamePart; }
    // K32 (OG-219): WantedLevelManager's callees, the K02 boundary's wantedWorld().
    RetailWorldWantedHost &wantedHost() { return *wantedHostObject; }
    // ---- OG-254: ScriptManager::update's world callees and the K41 save source
    // K29: ScriptManager::setup's objects, ScriptManager::update's callees and the +0x4e byte.
    RetailWorldScriptManagerHost &scriptManagerHost() { return *scriptManagerHostPart; }
    // K31: the ScriptManager +0x40 Revive slot owner (respawnFromBustedOrDie), the Revive and the Reward.
    RetailWorldMissionManagerHost &missionManagerHost() { return *missionManagerHostPart; }
    RetailWorldReviveHost &reviveHost() { return *reviveHostPart; }
    RetailWorldRewardHost &rewardHost() { return *rewardHostPart; }
    // K41 (OG-228): SaveGame::SampleAndSave's source (the K30 host's sampleAndSave).
    RetailWorldSave &saveSource() { return *saveSourcePart; }
    // GS3DStuff::update 0x2e0a46: ScriptManager::update(elapsed) 0x33f511 on the session host's ScriptManager
    // with the K29 host (RetailSessionHost::updateScripts).
    void updateScripts(std::int32_t elapsed);
    // GS3DStuff::update 0x2e0a8e: GS3DStuff::updateVisibility(elapsed) 0x2dd7e1, RetailVisibilityPass::update
    // over the K23 visibilityHost() with the camera's view-frustum box (visibilityBox). Throws before step 6's
    // visibility arrays.
    const RetailVisibilityFrame &updateVisibility(std::uint32_t elapsedMs);
    // 0x2dd82a..0x2dd854: CameraManager::getCamera 0x331dd5 vt+0x150 getViewFrustum, its boundingBox (+0x6c..
    // +0x80): viewFrustum's box.
    RetailVisibilityBox visibilityBox();
    // OG-363: CameraManager::getInstance 0x332539 ->getCamera 0x331dd5 (+8) vt+0x150 getViewFrustum 0x256369, the
    // whole SViewFrustum (planes and box). LevelObject::isVisibleOnScreen 0x31696d reads it through the K19
    // RetailWorldNpcCombat owner; `caller` names the original reader in the strict stop.
    // OG-369 / OG-377: the value is the camera's ViewArea (+0x178) as its last CCameraSceneNode::OnRegisterSceneNode
    // 0x256fbd stored it (RetailWorldSessionBoundary::cameraViewFrustum; CCustomSceneManager::drawAll 0x2d8832 calls
    // it on every drawn frame with Application +0x68 set). recalculateViewArea 0x256e3d writes +0x178 only from that
    // call, deserializeAttributes and onChangedSceneManager (the ctors do not call it), so the read lags one draw,
    // as the original's: updateVisibility (0x2e0a8e) runs after CameraManager::update moved the node and reads the
    // previous draw's box; isVisibleOnScreen's callers (input dispatch, GS3DStuff::update before CameraManager::update
    // 0x2e0a5a) read the previous draw's frustum, so a setUpVector / setFOV since that draw is not in it. Before the
    // first OnRegisterSceneNode the read throws: the original holds the SViewFrustum ctor 0x25662c's value
    // (cameraPosition.Y never written) before load step 5, then the one load step 5's onChangedSceneManager 0x257169
    // stored with recalculateViewArea (OG-382 review), which is not modelled.
    RetailVisibilityFrustum viewFrustum(const char *caller);
    // K14 (OG-210): Weapon.cpp / WeaponManager.cpp's callees (the canonical Weapon objects, the
    // WeaponManager and K28's PlayerTest::switchWeapon borrow them).
    RetailWorldWeaponHost &weaponHost() { return *weaponHostPart; }
    RetailWorldWeaponManagerHost &weaponManagerHost() { return *weaponManagerHostPart; }
    RetailWorldPlayerWeaponHost &playerWeaponHost() { return *playerWeaponHostPart; }
    // K16 (OG-212): Rocket.cpp's callees, the canonical creators' RetailRocketObjectHost.
    RetailWorldRocketHost &rocketHost() { return *rocketHostPart; }
    // K30 (OG-217): Mission.cpp's callees, the K02 boundary's missionHost().
    RetailWorldMissionHost &missionHost() { return *missionHostObject; }
    // OG-281 (K39 / K40): SideMissionManager's statics and their production RetailSideMissionHost over this
    // session's parts. Retail never calls SideMissionManager::init / update / start / draw / clean, so the
    // session adds no caller (world_host_side_mission_session.h).
    RetailWorldSideMissions &sideMissions() { return *sideMissionsPart; }
    // K27 (OG-195): the Item / Checkpoint / Shop / Path callees, the host of every canonical kind object.
    RetailWorldKindsHost &kindsHost() { return *kindsHostPart; }
    // K12 (OG-199): the SoundManager part over owners.audio (the facade owners' K12 rows forward to it;
    // the application's K21 AI and K17 NPC hosts reach it per call).
    RetailWorldSound &sound() { return *soundPart; }
    // K24 (OG-202): the camera callees' world part, bound into host().playerCameraHost().
    RetailWorldCamera &camera() { return *cameraPart; }

    // ---- OG-280: session composition II (the facades and the actor clusters' production parts)
    // K08 facade: every RetailVehicleHost row forwarded to the part that owns it (K08 vehicleScene(), K09
    // vehiclePhysics(), K10 vehicleWorld(), K12 sound(), K13 achievements(), K45 vehicleAttributes()). The
    // canonical CCarFactory creators and the K06 Player vehicle part borrow it.
    RetailVehicleHost &vehicleHost();
    // K17 (OG-194): RetailNpcHost and RetailCharacterHost (the canonical NPC creators, the Player's
    // RetailCharacterWorld and the K03 level targets borrow it).
    RetailWorldNpcHost &npcHost() { return *npcHostPart; }
    // K18 (OG-206) / K19 (OG-207): the Character and NPC combat worlds; K19's combatWeapon resolves through
    // npcHost().weaponState.
    RetailWorldCharacterCombat &characterCombat() { return *characterCombatPart; }
    RetailWorldNpcCombat &npcCombat() { return *npcCombatPart; }
    RetailWorldNpcCombatBindings &npcCombatBindings() { return *npcCombatBindingsPart; }
    // K20 (OG-208): the Vehicle seat views (the K09 / K21 / K22 / K27 / K29 / K44 seat lookups).
    RetailWorldNpcVehicles &npcVehicles() { return npcVehiclesPart; }
    // GS3DStuff::update's K23 callees (OG-272): s_vehicle->initializeDriver 0x30a8bd (OG-649) among them.
    RetailWorldGs3d &gs3d() { return *gs3dPart; }
    // K21 (OG-271): LevelObject::canSeeLevelObject 0x317381 / CastRay 0x3179d5 (the AI's and K18's sight).
    RetailWorldLevelObjectSight &levelObjectSight() { return *levelObjectSightPart; }
    // K25 facade (OG-213) over its K25 / K26 / K44 parts; the session host's CControlManager borrows it.
    RetailWorldControlHost &controlHost() { return *controlHostPart; }
    RetailWorldControlsFoot &controlsFoot() { return *controlsFootPart; }
    RetailWorldControlsDrive &controlsDrive() { return *controlsDrivePart; }
    RetailWorldControlsUi &controlsUi() { return *controlsUiPart; }
    // K06 (OG-204): the Player host's vehicle part; it holds GS3DStuff::s_vehicle (doorVehicle()).
    RetailWorldPlayerVehicle &playerVehicle() { return *playerVehiclePart; }

    // ---- OG-280b: session composition II, phase B (the Script VM's world and its tutorial / target owners)
    // K38 / K42: MenuManager::setTutorialIds + pushState<GSBlockingTutorial> (K32, K27, K44, K33, K38 borrow it).
    RetailWorldSessionTutorial &tutorial() { return *tutorialPart; }
    // K33: the K30 Mission conditions' targets.
    RetailWorldSessionMissionTargets &missionTargets() { return *missionTargetsPart; }
    // K33 facade (OG-270 / OG-292): the RetailScriptHost of the Script VM over the K33..K38 parts (K37 bound
    // through RetailScriptFlowFacadeWorld). updateScripts binds it to the session host's Script VM for each
    // ScriptManager::update.
    RetailWorldScriptHost &scriptHost() { return *scriptHostPart; }
    RetailWorldScriptObjects &scriptObjects() { return *scriptObjectsPart; }   // K33
    RetailWorldScriptVehicles &scriptVehicles() { return *scriptVehiclesPart; } // K34
    RetailWorldScriptNpcs &scriptNpcs() { return *scriptNpcsPart; }             // K35
    RetailWorldScriptPlayer &scriptPlayer() { return *scriptPlayerPart; }       // K36
    RetailWorldScriptFlow &scriptFlow() { return *scriptFlowPart; }             // K37
    RetailScriptFlowFacadeWorld &scriptFlowFacade() { return *scriptFlowWorld; } // K37's world (OG-475: DriveWell)
    RetailWorldScriptUi &scriptUi() { return *scriptUiPart; }                   // K38

    // ---- OG-266: GSFailure / GSBustedMenu (OG-256) on the application StateMachine
    // StateMachine::getInstance()->pushState<GSFailure> 0x33e775 / <GSBustedMenu> 0x338bc9 over this
    // session's two state hosts (the K31 RetailWorldMissionFlowStateMachine; the ScriptManager s_failure
    // block and Revive::update push through it). It records the live state of each kind; the destructor pops
    // the application StateMachine until neither is left (they sit above GS3DStuff).
    RetailWorldMissionFlowStateMachine &missionFlowStates() { return *missionFlowStatesPart; }
    RetailGSFailure *failureState() const { return missionFlowStatesPart->failureState(); }
    RetailGSBustedMenu *bustedMenuState() const { return missionFlowStatesPart->bustedMenuState(); }
    // OG-351: the topmost live GSBlockingTutorial the session's tutorial owner pushed (or NULL).
    RetailGSBlockingTutorial *blockingTutorialState() const { return tutorialPart->blockingTutorialState(); }
    // The application ScriptManager rows of the two hosts (ScriptManager::pause / resume / getFailureCause,
    // respawnFromBustedOrDie, getCinematicsHudSprite): the ScriptManager (RetailScriptManager with the K29
    // and K31 hosts) is the application's, not composed by the session (OG-259 follow-up), so the
    // application binds it (nullptr unbinds; a row reached unbound throws, naming the callee). The binding
    // must outlive every GSFailure / GSBustedMenu of this session.
    void bindScriptManager(RetailWorldScriptManagerInstance *instance) { scriptManagerInstance = instance; }
    // GSFailure's +4 AnimObject (null while none) and its +0x28 sprite; GSFailure::draw2d's driver draws
    // since the last take.
    const RetailAnimObject *failureAnimation() const;
    std::vector<RetailGSFailureDraw> takeFailureDraws();

  private:
    struct Frontier;
    struct Loading;
    struct WantedWorld;
    struct PlayerRespawn;
    struct StayBetweenEvents;
    struct LoadingCallees;
    struct GameStateHost;
    struct ShopMenus;
    struct VehicleHost;
    struct NpcSeatPart;
    struct NpcScriptPart;
    struct FailureStateHost;
    struct BustedMenuStateHost;
    struct BlockingTutorialStateHost;
    void bindManagerOwners();
    // OG-486: ScriptManager::unload 0x33fcb0 (GS3DStuff::unload 0x2de94c), run by the destructor on the unload path.
    void unloadScriptManager();
    RetailWorldScriptManagerInstance &scriptManager(const char *callee);
    Teardown teardown = Teardown::tearDown; // OG-486: beginUnload
    bool tearDownClearBegun = false;        // OG-486: the GS3DStuff::tearDown Clear has begun (levelObjectDestroyGuard)

    RetailWorldSessionOwners o;
    // OG-249: pushState<GS*Menu> on the application StateMachine; the K27 host's Shop menus forward here.
    RetailApplicationStates appStates{o.stateMachine};
    std::unique_ptr<ShopMenus> shopMenus;
    // OG-280b: the tutorial owner (borrows the application MenuManager) and the K33 Mission targets (resolve the
    // session per call); released after every part that borrows them (K27, K44, K30, K32, the K33 facade).
    // OG-351: the GSBlockingTutorial callees over the session's owners (resolved per call); the destructor pops
    // every live GSBlockingTutorial before the members go.
    std::unique_ptr<BlockingTutorialStateHost> blockingTutorialStateHost;
    std::unique_ptr<RetailWorldSessionTutorial> tutorialPart;
    std::unique_ptr<RetailWorldSessionMissionTargets> missionTargetsPart;
    // ---- scene graph, pools, tables (WORLD_LOAD.md "Ownership" 1)
    RetailActorGraph actorGraph;
    RetailDeviceTimer deviceTimer{o.deviceClock};
    std::unique_ptr<RetailScenePoolManager> scenePools;
    RetailLevelObjectTables levelTables;
    // ---- the anim_ingame catalogue (2): outlives every Character and binding
    std::unique_ptr<RetailActorAnimationGlobals> animationGlobals;
    // ---- PhysicAttributes::s_world (3) and its listener / filter (they outlive the b2World)
    RetailPhysicsOwnerState playerPhysicsOwner{8, 0, 0, 0}; // the Player's identity (s_type[254] = 8)
    // OG-280 (K20): the Vehicle seat views; built first and released last of the parts that look seats up
    // (the K23 contact parts below, K09, K18, K19, K21, K22, K27, K29, K44; the AI's views share its views).
    RetailWorldNpcVehicles npcVehiclesPart;
    // K23 (OG-274): Character +196 / PlayerTest +372; outlives the contact host and the K09 part.
    std::unique_ptr<RetailWorldContactCharacters> contactCharactersPart;
    std::unique_ptr<RetailWorldContactHost> contactHostPart; // K23: outlives the listener (OG-200)
    std::unique_ptr<RetailContactListener> listener;
    std::unique_ptr<RetailContactFilter> filter;
    RetailPhysicAttributesWorld physicsWorld;
    // ---- class statics (5)
    RetailPhysicMaterialTypes materialTypeTable; // PhysicAttributes::MATERIAL_TYPE_* (.data image)
    RetailCharacterGlobals character;
    RetailCharacterCombatGlobals combat;
    RetailNpcGlobals npc;
    RetailLevelObjectKindsGlobals kinds;
    RetailExplosionGlobals explosion;
    RetailPlayerGlobals playerStatics;
    RetailFactions factionTable;
    std::int32_t contextWord = 0; // PlayerTest +428 (the ctor's Context0)
    RetailWeaponAmmo weaponAmmo{contextWord};
    // ---- OG-280: the facades and the actor parts. Each resolves the session's other owners per call; they
    // are released after every borrower: the canonical creators and the loader's manager (whose Vehicles,
    // NPCs and Characters call them from their destructors), the K03 level targets, the Player's
    // RetailCharacterWorld and the session host (its CControlManager).
    std::unique_ptr<VehicleHost> vehicleHostPart;                          // K08 facade
    std::unique_ptr<RetailWorldLevelObjectSight> levelObjectSightPart;     // K21 sight
    std::unique_ptr<RetailWorldCharacterCombat> characterCombatPart;       // K18
    std::unique_ptr<RetailWorldNpcCombat> npcCombatPart;                   // K19
    std::unique_ptr<RetailWorldNpcCombatBindings> npcCombatBindingsPart;   // K19
    std::unique_ptr<NpcSeatPart> npcSeatPart;                              // K17's K20 part
    std::unique_ptr<NpcScriptPart> npcScriptPart;                          // K17's K29 part
    std::unique_ptr<RetailWorldSessionNpcView> npcSessionView;             // K17's session owners
    std::unique_ptr<RetailWorldNpcHost> npcHostPart;                       // K17
    std::unique_ptr<RetailWorldControlsFoot> controlsFootPart;             // K25
    std::unique_ptr<RetailWorldControlsDrive> controlsDrivePart;           // K26
    std::unique_ptr<RetailWorldSessionControlsUiOwners> controlsUiOwners;  // K44 owners
    std::unique_ptr<RetailWorldControlsUi> controlsUiPart;                 // K44
    std::unique_ptr<RetailWorldControlHost> controlHostPart;               // K25 facade
    // ---- factories (4)
    std::unique_ptr<RetailColladaAnimatorDatabase> animators;
    std::unique_ptr<RetailVehicleSceneBindings> vehicleBindings;
    std::unique_ptr<RetailColladaSceneFactory> cGameFactory, cCarFactory;
    // Lock::s_lock (OG-190): borrows the animators, graph, timer and tables above; released after the
    // Player and the hosts that borrow it (Lock::clean at the world's teardown, see lock()).
    std::unique_ptr<RetailLockInstance> lockInstance;
    // OG-239: the K03 parts over Lock::s_lock (the loader's level world borrows the targets).
    std::unique_ptr<RetailWorldLevelObjectTargets> levelTargetHost;
    std::unique_ptr<RetailLockExplosionTargets> lockExplosionHost;
    // OG-211: K15 over the owners above (s_explosion's scene is its own; the root edge is the graph's).
    std::unique_ptr<RetailWorldExplosion> explosionHostPart;
    // OG-239: K11 CHudManager over the application's RetailHud. Its Player read resolves the step-9
    // Player host at the read (the host borrows the K04 adapter below).
    std::unique_ptr<RetailWorldHudSessionPlayer> hudPlayer;
    std::unique_ptr<RetailWorldHud> worldHud;
    // OG-141: the TouchScreenBase / EventManager / SoundManager the application RetailHud's touch components
    // (VirtualButton, ToggleButton +0x68, Radio +0x6c) call; bound to it for the session's lifetime.
    // Unbinds on destruction too, so a constructor that throws after the bind leaves no dangling input bound.
    struct HudInputBinding {
        RetailHud *hud = nullptr;
        std::unique_ptr<RetailWorldHudInput> input;
        // OG-141b: CHudManager::update's MenuManager reads (RetailWorldHud::bindMenu).
        std::unique_ptr<RetailWorldHudMenuBinding> menu;
        ~HudInputBinding() {
            if (hud) {
                hud->bindInput(nullptr);
                hud->bindReward(nullptr); // OG-141b: the K31 Reward host (rewardHostPart)
            }
        }
    } hudInput;
    std::unique_ptr<RetailWorldPlayerHud> playerHudPart;
    // OG-196: K45, built before the K09 part that borrows it (it reads the terrain per call). The
    // attributes it builds live in the Vehicles (released with the loader's manager, before the
    // terrain and s_world below them in this list).
    std::unique_ptr<RetailWorldVehicleAttributes> vehicleAttributesPart;
    RetailWorldEligibleVehicles eligibleVehiclesPart;
    // OG-250: GS3DStuff::update's pickables vector, GS3DStuff::s_vehicle and the Application physics words.
    std::vector<std::weak_ptr<RetailLevelObject>> pickableObjects;
    RetailWorldStepState worldStepState;
    // OG-280 (K06): the Player host's vehicle part (it holds GS3DStuff::s_vehicle); borrows the K08 facade
    // and the K45 controllers above.
    std::unique_ptr<RetailWorldPlayerVehicle> playerVehiclePart;
    // OG-239: K09 (the K22 host borrows it; it reads the session host, the Player and the clock per call).
    std::unique_ptr<RetailWorldVehiclePhysics> vehiclePhysicsPart;
    // OG-199 (K12): the SoundManager view; built before, and released after, every part that borrows it
    // (K14, K08, K04, K30). Its K11 HUD / ScriptManager / K08 reads resolve the session per call.
    std::unique_ptr<RetailWorldSound> soundPart;
    // OG-210 (K14): built before the creators that borrow the Weapon host and released after the
    // loader's manager (whose Weapon objects call it from ~Weapon) and the WeaponManager. The scenes
    // it holds die before the graph and the animator database above.
    std::unique_ptr<RetailWorldWeaponHost> weaponHostPart;
    std::unique_ptr<RetailWorldWeaponManagerHost> weaponManagerHostPart;
    std::unique_ptr<RetailWorldPlayerWeaponHost> playerWeaponHostPart;
    // OG-212 (K16): built after the K14 host it borrows and before the creators; released after the
    // loader's manager, whose Rockets' PhysicAttributes unregister from it.
    std::unique_ptr<RetailWorldRocketHost> rocketHostPart;
    // OG-193: K08 (outlives the loader, whose manager's ~Vehicle reaches it; reads the session host,
    // the factories and the Player per call).
    std::unique_ptr<RetailWorldVehicleScene> vehicleScenePart;
    // OG-198: K10 (reads the session host, the Player and the K13 state per call).
    std::unique_ptr<RetailWorldVehicleWorld> vehicleWorldPart;
    // OG-195 (K27): built before the creators whose kind objects call it, released after the loader's manager
    // (~Shop reaches its MiniMap). Its session rows resolve the session per call.
    std::unique_ptr<RetailWorldKindsSessionBinding> kindsSessionPart;
    std::unique_ptr<RetailWorldKindsHost> kindsHostPart;
    // OG-336: Vehicle::disable 0x310fa9's callees (world_host_script_objects.h), bound into every Vehicle the
    // creators make; released after the loader's manager (its Vehicles keep the binding).
    std::unique_ptr<RetailVehicleDisableHost> vehicleDisablePart;
    std::unique_ptr<RetailCanonicalGameObjectFactory> canonicalCreators; // (6)
    // ---- step 1
    // ---- steps 3, 4, 6: the city, its build and the terrain
    std::unique_ptr<CityAssets> cityAssets;
    std::size_t visualPartCount = 0;
    // OG-373: the city scene nodes (GS3DStuff::city and its subtree), live from step 3's first part; it borrows
    // cityAssets (declared before it) and the boundary (declared after it, released first) borrows it.
    std::unique_ptr<RetailCityScene> cityScenePart;
    std::unique_ptr<RetailVisibilityWorld> visibility;
    std::unique_ptr<RetailBatchCityStream> batches;
    std::unique_ptr<RetailBatchGrid> grid;
    std::unique_ptr<RetailVisibilityOctTree> tree;
    std::unique_ptr<RetailVisibilityPass> pass;
    std::unique_ptr<RetailWorldVisibilityNodes> visibilityNodesPart; // K23 (OG-274): s_explosion / m_bloodSplash
    // OG-279: borrows PhysicAttributes::s_world (physicsWorld, declared before it: it outlives the bodies).
    std::unique_ptr<RetailGs3dCollisionBodies> collisionBodiesPart;
    std::unique_ptr<RetailWorldVisibilityHost> visibilityHostPart; // K23 (OG-200): resolves the session per call
    // Declared before heightTerrain: the terrain borrows the binding's s_heightmap node and mesh.
    std::unique_ptr<RetailHeightSceneBinding> heightmap;
    CityNavigation worldNavigation; // PhysicAttributes' arrays (the spawn system borrows it from step 2)
    std::unique_ptr<RetailHeightTerrain> heightTerrain;
    // ---- the session host and its frontier, the loader (7)
    std::unique_ptr<Frontier> frontierHost;
    std::unique_ptr<Loading> loadingHostObject;
    // OG-239: K28, the boundary's script game (outlives the boundary). Its owners resolve the
    // session's owners per call, including the K13 part built after the loader.
    std::unique_ptr<RetailWorldSessionScriptGameOwners> scriptGameOwners;
    std::unique_ptr<RetailWorldScriptGame> scriptGamePart;
    // OG-693: PlayerTest::Respawn as GSFailure::update and SaveGame::LoadAndApply call it (over o.playerRespawn).
    std::unique_ptr<RetailPlayerRespawn> playerRespawnPart;
    std::unique_ptr<WantedWorld> wantedWorld; // K32: the boundary's wantedWorld (resolves wantedHostObject)
    // ---- OG-254: K41 and K31 (built before the K30 host that borrows the save source and the Reward; the K31
    // session rows resolve the session per call, the adapter resolves the K29 host built after the session host)
    std::unique_ptr<RetailWorldSave> saveSourcePart;
    std::unique_ptr<RetailWorldMissionFlowSessionBinding> missionFlowSessionPart;
    std::unique_ptr<RetailWorldMissionFlowMenuBinding> missionFlowMenuPart;
    // OG-266: GSFailure / GSBustedMenu callees over the session's owners (they resolve them per call) and the K31
    // push hook over them (it records the live states; the destructor pops them before the other states).
    std::unique_ptr<FailureStateHost> failureStateHost;
    std::unique_ptr<BustedMenuStateHost> bustedMenuStateHost;
    std::unique_ptr<RetailWorldMissionFlowStateMachine> missionFlowStatesPart;
    std::unique_ptr<RetailWorldScriptManagerSetupObjects> scriptManagerObjectsPart;
    std::unique_ptr<RetailWorldRewardHost> rewardHostPart;
    std::unique_ptr<RetailWorldReviveHost> reviveHostPart;
    std::unique_ptr<RetailWorldMissionManagerHost> missionManagerHostPart;
    // OG-217 (K30): the boundary's missionHost, over the K11 HUD above; its session rows (ScriptManager,
    // WantedLevelManager, Player, K13 state) resolve the session per call. Outlives the boundary.
    std::unique_ptr<RetailWorldMissionSessionBinding> missionSessionPart;
    // OG-694: the session's EventManager as the Mission's StayBetween conditions attach to it.
    std::unique_ptr<RetailStayBetweenEvents> stayBetweenEventsPart;
    std::unique_ptr<RetailWorldMissionHost> missionHostObject;
    std::unique_ptr<RetailWorldSessionBoundary> boundaryHost; // K02 (OG-191): outlives the session host
    std::unique_ptr<RetailSessionHost> sessionHost;
    // OG-254 (K29): built after the session host (its skip VirtualButton raises on the host's EventManager)
    // and the K31 slot owner it borrows; released before both.
    std::unique_ptr<RetailWorldScriptManagerSessionBinding> scriptManagerSessionPart;
    std::unique_ptr<RetailWorldScriptManagerHost> scriptManagerHostPart;
    // OG-280b: the K33 RetailScriptHost facade and its K33..K38 parts, after the K29 host the K37 / K38 parts
    // borrow (released before it). The owners resolve the session per call. The facade borrows the parts
    // (declared before it); K37 borrows the facade through RetailScriptFlowFacadeWorld (bindFlow).
    std::unique_ptr<RetailWorldSessionScriptObjectsOwners> scriptObjectsOwners;
    std::unique_ptr<RetailWorldScriptObjects> scriptObjectsPart;   // K33
    std::unique_ptr<RetailWorldScriptVehicles> scriptVehiclesPart; // K34
    std::unique_ptr<RetailWorldAiScriptNpcsOwners> scriptNpcsOwners;
    std::unique_ptr<RetailWorldScriptNpcs> scriptNpcsPart;         // K35
    std::unique_ptr<RetailWorldSessionScriptPlayerOwners> scriptPlayerOwners;
    std::unique_ptr<RetailWorldScriptPlayer> scriptPlayerPart;     // K36
    std::unique_ptr<RetailWorldSessionScriptUiOwners> scriptUiOwners;
    std::unique_ptr<RetailWorldScriptUi> scriptUiPart;             // K38
    std::unique_ptr<RetailWorldSessionScriptHostOwners> scriptHostOwners;
    std::unique_ptr<RetailWorldScriptHost> scriptHostPart;         // K33 facade
    std::unique_ptr<RetailScriptFlowFacadeWorld> scriptFlowWorld;
    std::unique_ptr<RetailWorldSessionScriptFlowOwners> scriptFlowOwners;
    std::unique_ptr<RetailWorldScriptFlow> scriptFlowPart;         // K37
    // OG-202 (K24): bound into sessionHost's RetailPlayerCameraHost after both exist; the destructor
    // unbinds it, and it is released before the session host.
    std::unique_ptr<RetailWorldCamera> cameraPart;
    std::unique_ptr<RetailWorldLoader> worldLoader;
    // OG-239: K13 AchievementManager. The state reads GSLoading::s_bGameLoaded at each completion
    // (RetailWorldLoader::gameLoadedWord), so it is built after, and released before, the loader.
    std::unique_ptr<RetailAchievementState> achievementStatePart;
    std::unique_ptr<RetailWorldAchievements> worldAchievements;
    // OG-239 (K32, OG-219): RetailWorldWantedHost over the session's HUD and achievements, built
    // after them and released before them. The boundary (built before the loader, which the K13
    // state reads) borrows it through `wantedWorld`, which resolves it per call.
    std::unique_ptr<RetailWorldWantedSessionBinding> wantedSessionPart;
    std::unique_ptr<RetailWorldWantedHost> wantedHostObject;
    // OG-281: the side missions, built last in the constructor over the K09 / K11 / K12 / K30 parts above (and,
    // per call, the loader, the K13 state, the session host and the bound ScriptManager); released before them.
    std::unique_ptr<RetailWorldSideMissions> sideMissionsPart;
    RetailLoadingState loadingState;
    std::string loadingTextBuffer;
    // OG-249: GSLoading / GS3DStuff callees over the owners above, and the states this session put on the
    // application StateMachine (the machine owns them; their destructors clear these pointers). The
    // session's destructor pops the machine until neither is left (Application::Quit 0x2d4cd0's loop).
    std::unique_ptr<LoadingCallees> loadingCallees;
    std::unique_ptr<GameStateHost> gameStateHost;
    // OG-272: GS3DStuff::update's list-0 / proximity callees (checkForDespawn, checkVehicleProximity,
    // checkPickableProximity, s_vehicle->initializeDriver) over the owners above; they resolve per call.
    std::unique_ptr<RetailWorldGs3d> gs3dPart;
    RetailGSLoading *gsLoading = nullptr;
    RetailGS3DStuff *gs3dStuff = nullptr;
    bool switchedToGame = false;
    ControlWatch controlWatch; // OG-701
    void watchControls();
    RetailWorldScriptManagerInstance *scriptManagerInstance = nullptr; // the application's (bindScriptManager)
    // ---- K22 RetailSpawnPointHost (OG-201): outlives the spawn system that borrows it
    std::unique_ptr<RetailWorldSpawnHost> spawnHostObject;
    // ---- owners over the manager (after step 2): released before the loader's manager
    std::unique_ptr<RetailSpawnPointSystem> spawnSystem;
    std::unique_ptr<RetailWeaponGameObjects> weaponGameObjects;
    // WeaponManager. The original creates it at Application::Init 0x2d5676 (Application +0x50,
    // application lifetime, no getInstance). Native deviation: RetailWeaponManager borrows its
    // RetailWeaponObjects (the step-2 manager's), so the session builds it at step 9 and it lives
    // as long as this world.
    std::unique_ptr<RetailWeaponManager> weapons;
    // OG-190 (K04): the Player host of step 9, composed over the owners above (they borrow the
    // WeaponManager, the session host and the terrain) and released after the Player.
    std::unique_ptr<RetailWorldTargetCamera> targetCamera;
    std::unique_ptr<RetailWorldPlayerTargets> playerTargetHost;
    std::unique_ptr<RetailWorldPlayerContext> playerContextPart;
    std::unique_ptr<RetailWorldPlayerFrame> playerFramePart; // K05 (OG-203)
    std::unique_ptr<RetailWorldPlayerAttack> playerAttackPart; // K05 / K25 / K26 (OG-276, bound by OG-355)
    std::unique_ptr<RetailWorldPlayerScript> playerScriptPart; // K07 (OG-205)
    std::unique_ptr<RetailWorldPlayerHost> playerHostFacade;
    std::unique_ptr<RetailCharacterWorld> playerCharacterWorld;
    std::unique_ptr<RetailPlayerWorld> playerWorld;
    // GS3DStuff::playerTest (step 9): released first (it borrows the owners above and the manager's
    // level world); the session host holds a reference to this slot.
    std::shared_ptr<RetailPlayerObject> playerTest;
    const RetailLevelObject *followed = nullptr;
};
