#pragma once

// Original world-load driver (OG-136): GSLoading::update0x2e2c09 and
// GS3DStuff::load(int, int&)0x2dfb15 with the loaders they reach
// (GameObjectManager::Setup0x315edd, LevelObject::setup0x3167e1,
// GS3DStuff::loadCityDesc0x2db62d, WorldDescriptor(const char*)0x322afd,
// World::AddFromDescriptor0x3228dd, PhysicAttributes::InitWorld0x31a951), and
// the canonical RetailGameObjectFactory creators (Vehicle, NPC; OG-155 Item,
// Checkpoint, Shop, Path; OG-156 Weapon, SceneCamera, Transformation, Rocket,
// SpawnPoint: every creator is implemented). Every
// unported callee is a required host method named after its original call;
// there are no defaults. See WORLD_LOAD.md.

#include "Box2D.h"
#include "FileSystemBase.h"
#include "retail_game_object_manager.h"
#include "retail_level_object_kinds.h"
#include "retail_npc.h"
#include "retail_rocket_object.h"
#include "retail_spawn_point.h"
#include "retail_vehicle.h"
#include "retail_weapon_manager.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// ResStream(path, 1): the whole resource image. A missing or empty resource
// throws (checked); the original stream behaviour for it is not claimed.
std::vector<unsigned char> retailReadResource(FileSystemBase &, const std::string &path);

// Structs::WorldDescriptor::Read (WorldDescriptor.cpp): field order and names
// of the original. unknown12 is the `_low.bdae` path no consumer reads.
struct RetailWorldDescriptor {
    std::int32_t flags = 0;
    std::string objectsPath, scenePath, unknown12;
    std::int32_t unknown16 = 0;
    std::string unknown20;
};
// WorldDescriptor(const char*)0x322afd over the resource image. Trailing bytes
// are ignored like the original (it never checks the end of the stream).
RetailWorldDescriptor readRetailWorldDescriptor(const std::string &path, std::vector<unsigned char> bytes);
// GS3DStuff::loadCityDesc0x2db62d over "./cityparts.array": the signed count,
// then count strings. A negative count throws (original `new char*[count]`).
std::vector<std::string> readRetailCityDesc(std::vector<unsigned char> bytes);

// World0x3227e1 (World::GetInstance0x322889's static). Field names as recovered.
struct RetailWorld {
    std::int32_t unknown8 = 0, unknown12 = 0;
    std::int32_t flags = 0;
};

// PhysicAttributes::s_world / s_groundBody with InitWorld0x31a951.
// Native adaptation (checked): RetailVehicle binds its b2World at construction
// and GS3DStuff::load constructs vehicles at step 5, before InitWorld (step 6).
// The b2World is therefore constructed with InitWorld's constant arguments
// (bounds [-2000,2000]^2, gravity 0, doSleep true) when this object is built;
// initWorld() performs the remaining InitWorld statements in original order. A
// body created before initWorld (the original would use a NULL s_world) makes
// initWorld throw.
class RetailPhysicAttributesWorld {
  public:
    RetailPhysicAttributesWorld();
    RetailPhysicAttributesWorld(const RetailPhysicAttributesWorld &) = delete;
    RetailPhysicAttributesWorld &operator=(const RetailPhysicAttributesWorld &) = delete;
    b2World &world() { return physics; }
    // SetPositionCorrection(true), SetContinuousPhysics(false), the game's
    // ContactListener then ContactFilter, CreateBody(default def) = ground.
    void initWorld(b2ContactListener &, b2ContactFilter &);
    b2Body *groundBody() const { return ground; }
    bool initialised() const { return ground != nullptr; }

  private:
    b2World physics;
    b2Body *ground = nullptr;
};

// ------------------------------------------------------------------ creators
// Owners of the canonical NPC (OG-112) other than its LevelObject world, which
// is the manager's (the one passed to createNpc).
struct RetailNpcCreatorOwners {
    RetailCharacterGlobals &characterGlobals;
    RetailCharacterHost &characterHost;
    RetailRandomPositionSource &random;
    RetailWeaponAmmo &ammo;
    RetailWeaponReloadSound &reloadSound;
    RetailNpcGlobals &npcGlobals;
    RetailNpcHost &npcHost;
};
struct RetailCanonicalCreatorOwners {
    b2World &physics;                      // PhysicAttributes::s_world (RetailPhysicAttributesWorld)
    RetailVehicleHost &vehicleHost;        // OG-108/109 unported Vehicle callees
    RetailLevelObjectFactory &carFactory;  // CCarFactory::getInstance (Vehicle::Load)
    RetailLevelObjectFactory &gameFactory; // CGameFactory::getInstance (NPC::Load)
    RetailNpcCreatorOwners npc;
    // OG-155: the class statics and unported callees of Item / Checkpoint / Shop / Path.
    RetailLevelObjectKindsGlobals &kindGlobals;
    RetailLevelObjectKindsHost &kindHost;
    // OG-156: the Weapon (WEAPON.md) and Rocket (COMBAT.md, retail_rocket_object.h) callees.
    RetailWeaponHost &weaponHost;
    RetailExplosionGlobals &explosion;     // Explosion::s_explosion / s_cameraShakeTimer
    RetailExplosionHost &explosionHost;
    RetailRocketObjectHost &rocketHost;
    // OG-186: PhysicAttributes::MATERIAL_TYPE_* the vehicles read (the world session's table, which
    // LoadArrays fills at step 6). Defaults to the .data image.
    const RetailPhysicMaterialTypes *materialTypes = &retailPhysicMaterialTypeDefaults();
    // OG-336: the callees of Vehicle::disable 0x310fa9 (vt+0x78) outside the Vehicle, bound into every created
    // Vehicle (RetailVehicle::bindDisableHost). NULL: the created Vehicles' disable() throws.
    RetailVehicleDisableHost *vehicleDisable = nullptr;
};

// Every RetailGameObjectFactory creator, each over its canonical class (OG-156:
// none is left to a derived class). Two owners exist only after
// GameObjectManager::Setup (step 2) and are bound then, before step 3:
// bindSpawnPoints (the RetailSpawnPointSystem over the manager; LoadSpawnPoints
// runs at step 3) and bindWeaponObjects (RetailWeaponGameObjects over the manager;
// a Weapon Load does not reach it, only its later createRocket / addWeapon calls).
// A creator whose owner is unbound throws.
class RetailCanonicalGameObjectFactory : public RetailGameObjectFactory {
  public:
    explicit RetailCanonicalGameObjectFactory(const RetailCanonicalCreatorOwners &);
    ~RetailCanonicalGameObjectFactory() override;

    // new Vehicle(3)0x30a955 = RetailVehicle(world, s_world, host); then
    // Vehicle::Load(const Structs::Car&)0x30ff41 = RetailVehicle::load over the
    // record image decoded by readCityVehicleDefinition, with CCarFactory.
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld &, RetailVehicleRecord) override;
    // new NPC(5)0x2fe3c9 = RetailNpc(npcWorld); NPC::Load0x2fdcfd with CGameFactory.
    // The NPC/Character worlds are built once and bound to the manager's world.
    std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld &, RetailNpcRecord) override;
    // OG-155 (retail_level_object_kinds.h). Each binds the kinds world (the manager's world,
    // CGameFactory, the class statics and the kinds host) once, like the NPC worlds.
    // new Checkpoint(6)0x2f76bd; Checkpoint::Load0x2f7601.
    std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld &, RetailCheckpointRecord) override;
    // new Shop(13)0x305d55; Shop::Load(const Structs::CheckpointShop&)0x305d81.
    std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld &, RetailCheckpointRecord) override;
    // new Path(14)0x300c8d; Path::Load0x300bc5.
    std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld &, RetailPathRecord) override;
    // new Item(15)0x2fc3e5; Item::Load0x2fc6bd.
    std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld &, RetailItemRecord) override;

    // OG-156.
    // new Weapon(4)0x330549; Weapon::Load0x330665 = retailCreateWeaponObject with CGameFactory.
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld &, RetailWeaponRecord) override;
    // new SceneCamera(7)0x334fa1; SceneCamera::Load0x334fe9 (RetailSceneCameraObject over the
    // kinds world). The returned pointer is the Transformation (+28) base.
    std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld &, RetailSceneCameraRecord) override;
    // new Transformation(10)0x3079ed; Transformation::Load0x30785d (RetailTransformation).
    std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld &, RetailMarkerRecord) override;
    // new Rocket(12)0x32fd91; Rocket::Load0x32fb19 (RetailRocketObject).
    std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld &, RetailRocketRecord) override;
    // new SpawnPoint(9)0x306df1; SpawnPoint::Load0x306b11 = RetailSpawnPointSystem::create
    // (SPAWN_POINT.md "Integration contract"); nothing is returned to the GOM.
    void createSpawnPoint(RetailLevelObjectWorld &, RetailSpawnPointRecord) override;

    // Bound once, after step 2 (see the class comment). A second, different binding throws.
    void bindSpawnPoints(RetailSpawnPointSystem &);
    void bindWeaponObjects(RetailWeaponObjects &);
    RetailSpawnPointSystem *spawnPoints() const { return spawnSystem; }

  private:
    RetailNpcWorld &npcWorld(RetailLevelObjectWorld &);
    RetailLevelObjectKindsWorld &kindsWorld(RetailLevelObjectWorld &);
    RetailRocketObjectWorld &rocketWorld(RetailLevelObjectWorld &);
    RetailSpawnPointSystem *spawnSystem = nullptr;
    RetailWeaponObjects *weaponObjects = nullptr;
    RetailLevelObjectWorld *rocketLevel = nullptr;
    std::unique_ptr<RetailRocketObjectWorld> rocketOwners;
    RetailCanonicalCreatorOwners owners;
    RetailLevelObjectWorld *boundLevel = nullptr;
    std::unique_ptr<RetailCharacterWorld> characterWorld;
    std::unique_ptr<RetailNpcWorld> npcOwners;
    RetailLevelObjectWorld *kindsLevel = nullptr;
    std::unique_ptr<RetailLevelObjectKindsWorld> kindOwners;
};

// ---------------------------------------------------------------- the driver
// Every callee of GS3DStuff::load that is not ported. Methods are in original
// call order within each step; each names its original call. No defaults.
class RetailWorldLoadHost {
  public:
    virtual ~RetailWorldLoadHost() = default;
    // ---- step 0
    virtual void loadPerformanceProfile(const char *path) = 0; // GS3DStuff::loadPerformanceProfile0x2db549
    // driver->addMaterialRenderer(Application::GetMaterialRenderer0x2d3c49(), 0)
    virtual void addMaterialRenderer() = 0;
    // ---- step 1
    virtual void setDriverOption(std::int32_t option, bool value) = 0; // IVideoDriver::setOption
    virtual std::uint32_t realTime() = 0;                              // device->getTimer()->getRealTime()
    virtual void setTargetFrameRate(std::int32_t) = 0;                 // Application+88
    // ---- step 3, first pass: GS3DStuff::loadCityVisual0x2df2e5 = loadCityPart0x2df1f5(descriptor, city).
    virtual void loadCityVisual(const RetailWorldDescriptor &) = 0;
    // ---- step 4: the city build (VISIBILITY.md: sun node, lights to the root,
    // SetMaterialTypeCondition x2, OctTreeAABB(city, 20), SetVisibility,
    // setBatchRoot, collectAllNodes, compileBatch, toggleCullBatch, renderable count 0).
    virtual void buildCity() = 0;
    // ---- step 5 (after every Load)
    virtual void createAllSpawnInstances(RetailGameObjectManager &) = 0; // SpawnPoint::CreateAllSpawnInstances0x3065e5
    // CameraManager::getInstance0x332539 (twice), getCamera0x331dd5()->setFarValue(value).
    virtual void setCameraFarValue(float value) = 0;
    // ---- step 6
    // constructScene(path, DefaultFactory), PhysicAttributes::CreateNeighborTris0x31cc69(node, 0), drop.
    virtual void createNeighborTris(const char *heightmapPath) = 0;
    virtual void loadArrays(const char *navigationPath) = 0; // PhysicAttributes::LoadArrays0x319ed5
    // InitWorld0x31a951's `new ContactListener` / `new ContactFilter` objects.
    virtual b2ContactListener &contactListener() = 0;
    virtual b2ContactFilter &contactFilter() = 0;
    // Last/Visible collision, scene-node and spawn-point arrays (newPointerArray x5).
    virtual void allocateVisibilityArrays() = 0;
    // ---- step 7: setOption(16,false), CustomSkyBoxSceneNode(getTexture(path), sun, 0)0x2f96e9,
    // skyBoxTexture, setOption(16,true), root addChild, setRotation(-pi/2,0,0), drop.
    virtual void createSkyBox(const char *texturePath) = 0;
    // ---- step 8: addBillboardSceneNode, glow texture/material/flags, size 2048, sun
    // direction * 1000, layer -1, visible, active camera addChild.
    virtual void createSunGlow(const char *texturePath) = 0;
    // ---- step 9
    // new PlayerTest(s_world)0x303701; returns PlayerTest byte 40 (its LevelObject
    // metatype byte) that GOM::AddGameObjectOfType(s_type[...]) uses next.
    virtual std::uint8_t createPlayer(b2World &) = 0;
    virtual void initWeaponManager() = 0;         // WeaponManager::init0x3312cd
    virtual void setWeaponManagerPlayer() = 0;    // WeaponManager::setPlayer0x331141(player)
    virtual bool hasMinimap() = 0;                // HudManager->minimap != NULL
    virtual void followPlayerOnMinimap() = 0;     // MiniMap::setFollowedObject(player)
    virtual void switchPlayerContext0() = 0;      // PlayerTest::switchContext0x301a75(Context0, false)
    // ---- step 10 (per object of lists 0, 1, 2 in order)
    virtual std::int32_t itemValue88(RetailLevelObject &) = 0;        // category 15: Item+88
    virtual void registerForMapTracking(RetailLevelObject &, bool) = 0; // MiniMap::registerForMapTracking0x329679
    virtual void addWeapon(RetailLevelObject &) = 0;                  // category 4: WeaponManager::addWeapon0x3315c5
    virtual void cleanNode(RetailActorScene *) = 0;                   // GS3DStuff::CleanNode0x2dc2cd(sceneNode)
    // ---- step 11 (after GSLoading::setGameLoaded(true))
    virtual void setScriptDebug(bool) = 0;                            // ScriptManager::debugOn
    virtual void loadMissions(const char *path) = 0;                  // ScriptManager::loadMissions0x33e91d
    virtual bool mainMenuGameContinue() = 0;                          // MainMenu::GameContinue0x2e738d
    virtual void loadScript(const char *path, bool continuing) = 0;   // ScriptManager::loadScript0x33ef8d
    virtual void loadHighlights(const char *path) = 0;                // LevelObject::loadHighlights0x316a85
    virtual void loadBloodObjects(const char *puddle, const char *particle) = 0; // Character::loadBloodObjects0x2f18b5
    virtual void setScriptPlayer() = 0;                               // ScriptManager::s_playerTest = player
    virtual void cameraEnterPlayerMode() = 0;                         // CameraManager::enterMode0x3322bd(0, player, 0, 0)
    // ---- step 12
    virtual void createBulletManager() = 0;  // new BulletTraceManager0x2f0d1d, root addChild, drop
    virtual void createTrailManager() = 0;   // new TrailMgr0x348f95, Init0x349189(4, 60, 0, 600, 25.0f, 0.15f)
    // setFog(SColor(255,255,218,160), true, profile.unknown4 - 13000, +10000, 1e-5, false, false).
    virtual void setFog() = 0;
    virtual void setOrientation() = 0;       // setOrientation3D / setOrthoOrientation(OrthoOrientation0)
    virtual void wantedLevelManager() = 0;   // WantedLevelManager::getInstance
    // ---- step 13
    virtual void allocSoundBuffers() = 0;                  // SoundManager::allocBuffers0x353051
    virtual bool inCinematic() = 0;                        // ScriptManager::isInCinematic0x33d04d
    virtual void setCameraTouchScreenInputs(bool) = 0;     // CameraManager::setTouchScreenInputs0x331de5
    virtual void setDrawAll(bool) = 0;                     // Application::SetDrawAll0x2d3c95
    virtual void initControls() = 0;                       // CControlManager::init0x32d201
    virtual bool controlsLocked() = 0;                     // CControlManager::isLocked0x32d1e9
    virtual void unlockControls() = 0;                     // CControlManager::unlock0x32d445
    virtual std::int32_t playlist() = 0;                   // MenuManager::getPlaylist0x2e3ef1
    virtual void initIPod() = 0;                           // SoundManager::initIPod0x352815
    virtual void useIPodRadio() = 0;                       // SoundManager::useIPodRadio0x352801
    virtual void setPlaylist(std::int32_t) = 0;            // SoundManager::setPlaylist0x35283d
};

// Genuine owners the driver borrows; all required, all outlive it.
struct RetailWorldLoadOwners {
    FileSystemBase &files;                     // ResStream
    RetailLevelObjectTables &tables;           // LevelObject::s_type / s_nodePoolID / s_nodePoolMinimumSize
    RetailScenePoolManager &pools;             // SceneNodeManager::getInstance
    RetailActorGraph &graph;
    RetailLevelObjectTargetHost &targets;
    RetailLevelObjectHighlightHost &highlights;
    RetailLevelObjectFactory &gameFactory;     // CGameFactory::getInstance (basic LevelObject Load)
    RetailGameObjectFactory &creators;         // e.g. a RetailCanonicalGameObjectFactory
    RetailPhysicAttributesWorld &physics;
    RetailWorldLoadHost &host;
};

// GS3DStuff's loading statics and the objects its steps create.
class RetailWorldLoader {
  public:
    // Original LoadingPercents (.rodata 0x414c4c), indexed by step.
    static constexpr std::array<std::int32_t, 14> loadingPercents{1, 1, 2, 4, 2, 3, 3, 2, 2, 5, 3, 2, 2, 1};

    explicit RetailWorldLoader(const RetailWorldLoadOwners &);
    ~RetailWorldLoader();
    RetailWorldLoader(const RetailWorldLoader &) = delete;
    RetailWorldLoader &operator=(const RetailWorldLoader &) = delete;

    // GS3DStuff::load(step, percent)0x2dfb15: percent += LoadingPercents[step],
    // then the step; returns the next step. Steps outside 0..13 throw (the
    // original indexes the table unchecked and returns an unset register).
    std::int32_t load(std::int32_t step, std::int32_t &percent);

    RetailGameObjectManager *manager() const { return gom.get(); } // s_gom (after step 2)
    const RetailWorld &world() const { return worldState; }
    const std::vector<std::string> &cityParts() const { return parts; }
    std::uint32_t lastTime() const { return lastTimeValue; }
    bool gameLoaded() const { return loaded; } // GSLoading::s_bGameLoaded
    // OG-192: the word itself, which RetailAchievementState reads at each completion.
    const bool &gameLoadedWord() const { return loaded; }
    // OG-249: GSLoading::dtor 0x2e2c99's s_bGameLoaded store (GSLoading::setGameLoaded 0x2e2b2d writes the same word).
    void setGameLoaded(bool value) { loaded = value; }
    // OG-249: GS3DStuff::resume 0x2dc361 / wakeup 0x2dc32d store GS3DStuff::lastTime.
    void setLastTime(std::uint32_t value) { lastTimeValue = value; }
    std::int32_t playerMetatype() const { return player; }

  private:
    // World::AddFromDescriptor0x3228dd.
    void addFromDescriptor(const RetailWorldDescriptor &, bool spawnPointsOnly);
    RetailWorldDescriptor descriptor(std::size_t part);

    RetailWorldLoadOwners owners;
    RetailWorld worldState;
    std::vector<std::string> parts; // s_cityParts (deleted at step 5)
    bool partsReleased = false;
    std::int32_t curCityPart = 0, curCityStep = 0;
    std::uint32_t lastTimeValue = 0;
    bool loaded = false;
    std::int32_t player = -1;
    // GameObjectManager::Setup: LoadMetatypes' catalogue outlives the manager.
    std::optional<CityMetatypeCatalog> metatypes;
    std::unique_ptr<RetailGameObjectManager> gom;
};

// OG-170: GS3DStuff::CleanNode 0x2dc2cd over a native actor scene (its root node). NULL returns.
// Depth first: each child (the next child pointer is taken before the recursion, so a removed
// child does not end the walk), then, when getName() (vt+0x24) contains "_PIVOT"
// (GS3DStuff.cpp pivotNodeMarker) and the node has no child left, ISceneNode::remove() (vt+0x78).
// remove() of a node without a parent does nothing (Irrlicht). A scene root attached to the
// global root is removed from it (RetailActorGraph::removeChild). Removing a node INSIDE an actor
// scene has no native owner (RetailActorScene cannot destroy one of its nodes) and throws
// std::logic_error. No retail scene that CleanNode reaches has such a node: every step-10 call
// over the retail data is CleanNode(NULL), and char_pthug.bdae / char_pthug_jail.bdae (the
// switchContext scenes) contain no "_PIVOT" name (WORLD_LOAD.md "OG-170").
void retailCleanNode(RetailActorScene *scene);
void retailCleanNode(RetailActorSceneNode &node);

// GSLoading::update0x2e2c09 callees outside GS3DStuff::load. No defaults.
class RetailLoadingHost {
  public:
    virtual ~RetailLoadingHost() = default;
    // MenuManager::getInstance()->setText(8, text, 0) with sprintf("%i%%", percent).
    virtual void setLoadingText(const std::string &) = 0;
    virtual void clearTouchScreen() = 0; // Application::GetTouchScreen()->clear()
    // StateMachine::switchState<GS3DStuff>() 0x2e2be9 on GSLoading::update's StateMachine argument (OG-249:
    // the production RetailWorldSession runs it on the application StateMachine, retail_state_machine.h).
    virtual void enterGame() = 0;
};

// GSLoading's unknown4 (step) / unknown8 (percent); GSLoading::ctor zeroes both.
class RetailLoadingState {
  public:
    // GSLoading::update0x2e2c09. Returns true on the update that switched state.
    bool update(RetailWorldLoader &, RetailLoadingHost &);
    std::int32_t step() const { return unknown4; }
    std::int32_t percent() const { return unknown8; }
    // GSLoading::ctor 0x2e2ce5: +4 = +8 = 0 (OG-249, RetailGSLoading).
    void reset() { unknown4 = unknown8 = 0; }

  private:
    std::int32_t unknown4 = 0, unknown8 = 0;
};
