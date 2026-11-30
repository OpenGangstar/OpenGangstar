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
//   step 6   CreateNeighborTris / LoadArrays  loadCityScene + loadCityNavigation + RetailHeightTerrain,
//                                          the session's PhysicAttributes MATERIAL_TYPE_* table
//            InitWorld's ContactListener / ContactFilter  RetailContactListener / RetailContactFilter
//            the visibility arrays            RetailVisibilityPass (its five arrays)
//   step 9   PlayerTest(b2World*)          retailWorldLoadCreatePlayer (RetailPlayerObject, OG-158)
//            WeaponManager::init / setPlayer  RetailWeaponManager
//            HudManager->minimap            the application RetailMiniMap; its +0x44 followed object
//                                          is held by the session (RetailMiniMap has no such field)
//            PlayerTest::switchContext(0, false)  RetailPlayerObject::switchContext
//            the Player's RetailPlayerObjectHost  RetailWorldPlayerHost (K04, OG-190, world_host_player.h)
//                                          over RetailWorldPlayerContext, the K03 RetailWorldPlayerTargets
//                                          (Lock::s_lock = the session's RetailLockInstance) and the
//                                          borrowed K05/K06/K07/K11/K12/K13 parts
//   step 10  Item +88, MiniMap::registerForMapTracking, WeaponManager::addWeapon
//                                          RetailItem::itemType, RetailMiniMap, RetailWeaponManager
//   GSLoading MenuManager::setText(8, ...) the application RetailMenuManager
//            TouchScreenBase::clear       the application TouchScreenBase (the original TouchScreenBase.cpp)
//
// Precise blockers (they throw, naming the unported original; WORLD_LOAD.md "OG-186"):
//   * RetailLoadingHost::enterGame: StateMachine::switchState<GS3DStuff> 0x2e2be9 runs the
//     application state machine (GSLoading::dtor 0x2e2c99, GS3DStuff() 0x2dc6d9, GS3DStuff::ctor
//     0x2dbef9), which has no native owner (OG-151 owns the application loop).
//   * RetailLevelObjectFactory::constructNode: CColladaDatabase::constructNode 0x2971c9 builds a
//     scene from one SNode subtree; RetailActorScene only constructs whole scenes.
//   * The particle, force, light and billboard node limits of RetailActorScene (ACTOR_SCENE.md,
//     OG-231): a bound PForce or a light throws when animated / drawn, not at construction.
//   * CCommonGLDriver::setOption(0x80, false)'s GL branch (not reached by the load).
//
// The session boundary (K02, OG-191) is the session's RetailWorldSessionBoundary (world_host_boundary.h).
// The owners of other clusters (the world hosts, the boundary's K28 / K30 / K32 callees, the control host) and the
// application owners (audio, camera, menus, HUD minimap, touch screen, random streams, the material
// renderers) are borrowed through RetailWorldSessionOwners. Nothing here is a default or a stub.

#include "TouchScreenBase.h"
#include "city_assets.h"
#include "retail_actor_animation_host.h"
#include "retail_actor_graph.h"
#include "retail_batch_grid.h"
#include "retail_collada_animator.h"
#include "retail_contacts.h"
#include "retail_height.h"
#include "retail_menu.h"
#include "retail_minimap.h"
#include "retail_physic_material_types.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_randomizer.h"
#include "retail_session.h"
#include "retail_visibility.h"
#include "retail_world_load.h"
#include "world_host_boundary.h"
#include "world_host_spawn.h"
#include "world_host_player.h"
#include "world_host_targets.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// ---------------------------------------------------------------- device clock
// Application::GetDevice()->getTimer()->getRealTime(): unsigned milliseconds of one clock epoch.
// The original is os::Timer::getRealTime 0x1e0910: gettimeofday wall-clock milliseconds as a u32
// (an epoch of 1970). The Windows runtime's single clock is std::chrono::steady_clock
// (WORLD_UPDATE.md "Clock and host integration contract"), so the native value is the
// milliseconds since this timer was built, truncated to 32 bits (it wraps). Only differences of
// these values are meaningful; the absolute value differs from the original's by its epoch.
class RetailDeviceTimer final : public RetailScenePoolTimer {
  public:
    RetailDeviceTimer() : epoch(std::chrono::steady_clock::now()) {}
    std::uint32_t getRealTime() override;

  private:
    std::chrono::steady_clock::time_point epoch;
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
    std::uint32_t options() const { return word; }

  private:
    std::uint32_t word = initialOptions;
};

// ---------------------------------------------------------------- CGameFactory / CCarFactory
// CColladaDatabase::constructScene(name, factory) 0x297ddd over one CResFileManager load per
// name (the shared RetailActorLoadedResource), one fresh RetailActorScene per call.
//   * CGameFactory (getInstance 0x2db9a9) differs from DefaultFactory only in createNode 0x2dbf59:
//     an SNode whose `billboard` property atoi's to 1 becomes a CustomBillboardSceneNode.
//   * CCarFactory (getInstance 0x3081b5) composes the car skin / morph nodes: every scene gets
//     the CarFactory RetailActorDeformationPipeline (the eager CCarMorphingMesh,
//     ACTOR_DEFORMATION.md), registered with the session's RetailVehicleSceneBindings
//     (retail_collada_animator.h) for RetailVehicleHost::rootRecord. The returned reference shares
//     ownership with that composition, so the scene and its composition die together.
class RetailColladaSceneFactory final : public RetailLevelObjectFactory {
  public:
    enum class Kind { gameFactory, carFactory };
    RetailColladaSceneFactory(FileSystemBase &, Kind, RetailVehicleSceneBindings *carBindings = nullptr);
    ~RetailColladaSceneFactory() override;
    RetailColladaSceneFactory(const RetailColladaSceneFactory &) = delete;
    RetailColladaSceneFactory &operator=(const RetailColladaSceneFactory &) = delete;

    std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override;
    // CColladaDatabase::constructNode(scene, node, factory) 0x2971c9: blocker (see the file comment).
    std::shared_ptr<RetailActorScene> constructNode(const std::string &scene, const std::string &node) override;
    // The live construction that owns `scene`, or null for a scene this factory did not build.
    std::shared_ptr<RetailActorScene> owner(const RetailActorScene &scene) const;
    Kind kind() const { return factoryKind; }

  private:
    FileSystemBase &files;
    Kind factoryKind;
    RetailVehicleSceneBindings *bindings;
    std::map<std::string, std::shared_ptr<RetailActorLoadedResource>> loaded;
    std::map<const RetailActorScene *, std::weak_ptr<RetailActorScene>> built;
};

// ---------------------------------------------------------------- borrowed owners
struct RetailWorldSessionOwners {
    FileSystemBase &files; // ResStream / CResFileManager
    // ---- application owners
    std::int32_t windowWidth;                 // sWindowWidth at step 4 (retailBatchCityStream)
    RetailVideoDriverOptions &driverOptions;  // the video driver's CNullDriver +0x100 option word
    std::int32_t &targetFrameRate;            // Application +0x58 (set by step 1)
    RetailAudio &audio;                       // SoundManager
    RetailCameraManager &camera;              // CameraManager
    const RetailMainMenuState &mainMenu;      // MenuManager::getState("MainMenu")
    RetailMaterialRendererRegistry &materialRenderers;
    const std::shared_ptr<RetailMaterialRenderer> &applicationMaterialRenderer;
    RetailMenuManager &menu;                  // MenuManager::getInstance
    TouchScreenBase &touchScreen;             // Application::GetTouchScreen (Application +0x2c)
    RetailMiniMap *minimap;                   // Application +0x4c (CHudManager) +0x88; may be null
    RetailIrrlichtRandomizer &randomizer;     // the application's irr::os::Randomizer
    RetailRandom48 &random;                   // the application's lrand48 stream
    // ---- owners of other clusters (HOST_INVENTORY.md)
    RetailLevelObjectTargetHost &targets;       // K03
    RetailLevelObjectHighlightHost &highlights; // K03
    RetailVehicleHost &vehicleHost;             // K08 facade
    RetailCharacterHost &characterHost;         // K17
    RetailNpcHost &npcHost;                     // K17
    RetailWeaponReloadSound &reloadSound;       // Character::checkForWeaponReload's sound
    RetailLevelObjectKindsHost &kindHost;       // K27
    RetailWeaponHost &weaponHost;               // K14
    RetailWeaponManagerHost &weaponManagerHost; // K14
    RetailExplosionHost &explosionHost;         // K15
    RetailRocketObjectHost &rocketHost;         // K16
    RetailWorldSpawnDependencies spawnDependencies; // K22's K09 / K20 / K21 callees (world_host_spawn.h)
    RetailContactHost &contactHost;             // K23 (the ContactListener's game bindings)
    // PhysicAttributes::SetCurrentJumpShape 0x31ccf1 on the other body's actor (the ContactFilter's
    // jump-surface branch, JUMP_PHYSICS.md). No production actor owns a RetailJumpController yet.
    RetailContactFilter::JumpShapeHandler jumpShape;
    // K04 (OG-190): the session composes the production Player host (RetailWorldPlayerHost over
    // RetailWorldPlayerContext, world_host_player.h) at step 9; these are its borrowed parts.
    RetailWorldPlayerParts playerParts;         // K05 / K06 / K07 / K11 / K12
    RetailPlayerCombatSource &playerCombat;     // K05: the Player's combat view (RetailWorldPlayerTargets)
    RetailWorldAchievements &achievements;      // K13: AchievementManager (recordDamage)
    RetailMapState &map;                        // Map::getInstance 0x2dbb59 (the application's Map)
    RetailControlHost &controlHost;             // K25 facade
    // K02 (OG-191): the session builds its RetailWorldSessionBoundary over these.
    RetailVideoDriverState &driver;             // the video driver's textures, fog and orientation
    RetailScriptGameWorld &scriptGameWorld;     // K28
    RetailMissionHost &missionHost;             // K30
    RetailWantedHost &wantedWorld;              // K32
};

class RetailWorldSession {
  public:
    explicit RetailWorldSession(const RetailWorldSessionOwners &);
    ~RetailWorldSession();
    RetailWorldSession(const RetailWorldSession &) = delete;
    RetailWorldSession &operator=(const RetailWorldSession &) = delete;

    // One GSLoading::update 0x2e2c09 (RetailLoadingState::update over the loader and the session's
    // RetailLoadingHost); after it, the owners that exist only after GameObjectManager::Setup
    // (step 2) are bound once (RetailSpawnPointSystem, RetailWeaponGameObjects). Returns true on
    // the update that switched state.
    bool update();

    // ---- state views
    RetailWorldLoader &loader() { return *worldLoader; }
    const RetailLoadingState &loading() const { return loadingState; }
    RetailSessionHost &host() { return *sessionHost; }
    RetailWorldSessionBoundary &boundary() { return *boundaryHost; } // K02 (OG-191)
    RetailWorldLoadHost &frontier();
    RetailLoadingHost &loadingHost();
    RetailActorGraph &graph() { return actorGraph; }
    RetailScenePoolManager &pools() { return *scenePools; }
    RetailLevelObjectTables &tables() { return levelTables; }
    RetailPhysicAttributesWorld &physics() { return physicsWorld; }
    RetailDeviceTimer &timer() { return deviceTimer; }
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
    RetailExplosionGlobals &explosionGlobals() { return explosion; }
    RetailPlayerGlobals &playerGlobals() { return playerStatics; }
    RetailFactions &factions() { return factionTable; }
    std::int32_t &playerContext() { return contextWord; } // PlayerTest +428
    RetailWeaponAmmo &ammo() { return weaponAmmo; }
    RetailVideoDriverOptions &driverOptions() { return o.driverOptions; }
    std::int32_t targetFrameRate() const { return o.targetFrameRate; } // Application +0x58
    // PhysicAttributes::MATERIAL_TYPE_* (step 6). Character, NPC, Player and canonical vehicles are
    // bound to it by the session; the application's RetailSideMissionManager binds it too
    // (bindMaterialTypes; OG-151).
    const RetailPhysicMaterialTypes &materialTypes() const { return materialTypeTable; }
    std::uint32_t lastTime() const { return worldLoader->lastTime(); }
    const CityAssets *city() const { return cityAssets.get(); }
    std::size_t visualParts() const { return visualPartCount; }
    const RetailVisibilityWorld *visibilityWorld() const { return visibility.get(); }
    const RetailBatchCityStream *batchStream() const { return batches.get(); }
    const RetailBatchGrid *batchGrid() const { return grid.get(); }
    RetailVisibilityOctTree *octTree() { return tree.get(); }
    RetailVisibilityPass *visibilityPass() { return pass.get(); }
    const CityScene *heightmapScene() const { return heightmap.get(); }
    const CityNavigation &navigation() const { return worldNavigation; }
    RetailHeightTerrain *terrain() { return heightTerrain.get(); }
    RetailContactListener &contactListener() { return *listener; }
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
    // OG-190: Lock::s_lock, the world's one K03 RetailLockInstance (built by the constructor over the
    // session's owners). Every Lock consumer shares it: the Player's RetailWorldPlayerTargets, and the
    // K03 RetailWorldLevelObjectTargets / K15 RetailLockExplosionTargets the application composes.
    // The original deletes s_lock with Lock::clean 0x2fd055 at GS3DStuff::unload (call 0x2dea0c) and
    // GS3DStuff::tearDown (0x2df4c6), the world's teardown; natively it dies with the session.
    RetailLockInstance &lock() { return *lockInstance; }
    // The rest of the step-9 Player host composition (null before step 9's createPlayer).
    RetailWorldPlayerContext *playerContextHost() { return playerContextPart.get(); }
    RetailWorldPlayerHost *playerHost() { return playerHostFacade.get(); }
    RetailWorldPlayerTargets *playerTargets() { return playerTargetHost.get(); }
    const std::string &loadingText() const { return loadingTextBuffer; }

  private:
    struct Frontier;
    struct Loading;
    void bindManagerOwners();

    RetailWorldSessionOwners o;
    // ---- scene graph, pools, tables (WORLD_LOAD.md "Ownership" 1)
    RetailActorGraph actorGraph;
    RetailDeviceTimer deviceTimer;
    std::unique_ptr<RetailScenePoolManager> scenePools;
    RetailLevelObjectTables levelTables;
    // ---- the anim_ingame catalogue (2): outlives every Character and binding
    std::unique_ptr<RetailActorAnimationGlobals> animationGlobals;
    // ---- PhysicAttributes::s_world (3) and its listener / filter (they outlive the b2World)
    RetailPhysicsOwnerState playerPhysicsOwner{8, 0, 0, 0}; // the Player's identity (s_type[254] = 8)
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
    // ---- factories (4)
    std::unique_ptr<RetailColladaAnimatorDatabase> animators;
    std::unique_ptr<RetailVehicleSceneBindings> vehicleBindings;
    std::unique_ptr<RetailColladaSceneFactory> cGameFactory, cCarFactory;
    // Lock::s_lock (OG-190): borrows the animators, graph, timer and tables above; released after the
    // Player and the hosts that borrow it (Lock::clean at the world's teardown, see lock()).
    std::unique_ptr<RetailLockInstance> lockInstance;
    std::unique_ptr<RetailCanonicalGameObjectFactory> canonicalCreators; // (6)
    // ---- step 1
    // ---- steps 3, 4, 6: the city, its build and the terrain
    std::unique_ptr<CityAssets> cityAssets;
    std::size_t visualPartCount = 0;
    std::unique_ptr<RetailVisibilityWorld> visibility;
    std::unique_ptr<RetailBatchCityStream> batches;
    std::unique_ptr<RetailBatchGrid> grid;
    std::unique_ptr<RetailVisibilityOctTree> tree;
    std::unique_ptr<RetailVisibilityPass> pass;
    std::unique_ptr<CityScene> heightmap;
    CityNavigation worldNavigation; // PhysicAttributes' arrays (the spawn system borrows it from step 2)
    std::unique_ptr<RetailHeightTerrain> heightTerrain;
    // ---- the session host and its frontier, the loader (7)
    std::unique_ptr<Frontier> frontierHost;
    std::unique_ptr<Loading> loadingHostObject;
    std::unique_ptr<RetailWorldSessionBoundary> boundaryHost; // K02 (OG-191): outlives the session host
    std::unique_ptr<RetailSessionHost> sessionHost;
    std::unique_ptr<RetailWorldLoader> worldLoader;
    RetailLoadingState loadingState;
    std::string loadingTextBuffer;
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
    std::unique_ptr<RetailWorldPlayerHost> playerHostFacade;
    std::unique_ptr<RetailCharacterWorld> playerCharacterWorld;
    std::unique_ptr<RetailPlayerWorld> playerWorld;
    // GS3DStuff::playerTest (step 9): released first (it borrows the owners above and the manager's
    // level world); the session host holds a reference to this slot.
    std::shared_ptr<RetailPlayerObject> playerTest;
    const RetailLevelObject *followed = nullptr;
};
