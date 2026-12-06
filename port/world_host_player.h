#pragma once

// OG-190 (HOST_INVENTORY.md cluster K04): the production RetailPlayerObjectHost, the facade of
// the Player host interface (RetailPlayerObjectHost and the RetailPlayerHost it extends;
// HOST_INVENTORY.md "Implementation pattern": K04 is its facade owner), and its K04 part.
//
//   RetailWorldPlayerPhysics   RetailCharacterPhysics of `new PhysicAttributes(1, 0)` 0x31b29d:
//                              resetPhysicInfo = PhysicAttributes::ResetPhysicInfo 0x319d65
//                              (RetailHeightController::reset, PhysicInfo::Reset 0x319cd5)
//   RetailWorldPlayerContext   the K04 method bodies: PlayerTest(b2World*) 0x303701's clock and
//                              PhysicAttributes, and the callees of PlayerTest::switchContext
//                              0x301a75 over their native owners
//   RetailWorldPlayerHost      `final : RetailPlayerObjectHost`: each override forwards to the
//                              K04 part, the K03 targeting host, the K13 achievements part or the
//                              other-cluster part interfaces below
//
// The other clusters' methods are constructor dependencies (RetailWorldPlayerParts): K05 frame,
// K06 vehicle, K07 script / camera, K11 HUD, K12 sound. They are interfaces, not defaults: the
// owning cluster implements each one (HOST_INVENTORY.md). The RetailPlayerHost methods that
// RetailPlayerObject answers itself (RetailPlayerObject::CarHost: its own animation, collisions,
// mesh, weapon, facing, position and vehicle-store words) never reach a RetailPlayerObjectHost;
// the facade throws std::logic_error naming the Player's own implementation for each of them.

#include "retail_actor_animation_host.h"
#include "retail_minimap.h"
#include "retail_player_object.h"
#include "world_host_script_game.h"
#include "world_host_targets.h"
#include "world_host_vehicle_scene.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class FileSystemBase;
class RetailActorGraph;
class RetailActorLoadedResource;
class RetailHeightTerrain;
class RetailScenePoolTimer;
class RetailSessionHost;
class RetailVideoDriverTextures;
class RetailWorldHud;
class RetailWorldAchievements;
class RetailWorldScriptObjects;

// ------------------------------------------------------------------ other-cluster parts
// K05 (HOST_INVENTORY.md): the PlayerTest frame / applyDamage / setVehicle / SaveGame callees.
class RetailPlayerFramePart {
  public:
    virtual ~RetailPlayerFramePart() = default;
    virtual void processWantedLevel() = 0;                 // WantedLevelManager +8 = 0; _processWantedLevel
    virtual void controlsUpdate() = 0;                     // CControlManager::update
    virtual RetailActorHeadingPoint cameraPosition() = 0;  // CameraManager::getPosition 0x331ff1
    virtual bool updateAnimation(float elapsed) = 0;       // Character::updateAnimation 0x2f3489
    virtual RetailActorHeadingPoint rootBonePosition() = 0;
    virtual void raiseNpcVehicleEvent(std::int32_t id, RetailPlayerObjectWord vehicle) = 0;
    virtual bool vehicleIsDead(RetailPlayerObjectWord vehicle) = 0;
    virtual bool moveTo(RetailPlayerObjectWord vehicle) = 0;   // PlayerTest::moveTo 0x302361
    virtual void onObjectKilled(RetailLevelObject *target) = 0; // 0x304c05
    virtual bool orientTowards(const RetailActorHeadingPoint &direction) = 0; // 0x302241
    virtual void vehicleStop(RetailPlayerObjectWord vehicle) = 0;    // Vehicle vt+0x70 Stop
    virtual std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord vehicle) = 0;
    virtual RetailPlayerObjectWord vehicleWord(const RetailCharacterVehicle *) = 0;
    virtual void ready(float speed) = 0;                         // Character::ready 0x2f26ad
    virtual void exitSniping(bool changeCamera) = 0;             // CControlManager::exitSniping
    virtual void vehicleApplyDamage(RetailPlayerObjectWord vehicle, std::int32_t amount, RetailLevelObject *source,
                                    bool bypassArmor) = 0;       // Vehicle vt+0x84 applyDamage
    virtual void retypeUsedVehicle(RetailPlayerObjectWord vehicle) = 0;
    virtual void releaseRentedVehicle(RetailPlayerObjectWord previous) = 0;
    virtual void sampleAndSave() = 0;                            // SaveGame::SampleAndSave
    virtual bool switchCombatAnimation() = 0;                    // Character::switchCombatAnimation 0x2f517d
};

// K06: the vehicle enter / exit / door callees of the OG-140 car interaction.
class RetailPlayerVehiclePart {
  public:
    virtual ~RetailPlayerVehiclePart() = default;
    virtual void setDoorVehicle(RetailPlayerObjectWord vehicle) = 0; // GS3DStuff::s_vehicle store
    virtual void clearDoorVehicle() = 0;                         // GS3DStuff::s_vehicle = 0 (OG-179)
    virtual void moveToDoor(RetailPlayerObjectWord vehicle, RetailPlayerDoor door) = 0;
    virtual void syncBodyToPosition() = 0;
    virtual void faceAwayFromVehicleRight(RetailPlayerObjectWord vehicle) = 0;
    virtual void rotateSceneToVehicle(RetailPlayerObjectWord vehicle) = 0;
    virtual void copyVehiclePhysicInfo(RetailPlayerObjectWord vehicle) = 0; // PhysicAttributes::SetPhysicInfo
    virtual std::int32_t metatype(RetailPlayerObjectWord object) = 0;      // LevelObject::GetMetatype 0x316a51
    virtual void immobilize(RetailPlayerObjectWord vehicle) = 0;           // Vehicle::immobilize 0x30a231
    virtual void mobilize(RetailPlayerObjectWord vehicle) = 0;             // Vehicle::mobilize 0x30a3e5
    virtual void openDoor(RetailPlayerObjectWord vehicle, bool left) = 0;           // 0x313a7d
    virtual void openDoorFromInside(RetailPlayerObjectWord vehicle, bool left) = 0; // 0x3139f9
    virtual void closeDoor(RetailPlayerObjectWord vehicle, bool left) = 0;          // 0x30a58d
    virtual RetailPlayerDoor nearestDoor(RetailPlayerObjectWord vehicle) = 0;       // 0x30b22d
    virtual void setDriverToPlayer(RetailPlayerObjectWord vehicle) = 0;
    virtual void vehicleStartDriving(RetailPlayerObjectWord vehicle) = 0;           // 0x311149
    virtual void vehicleStopDriving(RetailPlayerObjectWord vehicle) = 0;
    virtual float vehicleSpeed(RetailPlayerObjectWord vehicle) = 0;                 // Vehicle::GetSpeed
};

// K07: the script / control / camera / event / other-Character callees of RetailPlayerHost.
class RetailPlayerScriptPart {
  public:
    virtual ~RetailPlayerScriptPart() = default;
    virtual RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord vehicle) = 0;
    virtual bool isInCinematic() = 0;                          // ScriptManager::isInCinematic 0x33d04d
    virtual bool areBlockingCommandsSkipped() = 0;
    virtual void playerDrives(RetailPlayerObjectWord vehicle) = 0; // 0x33d141
    virtual void lockControls() = 0;                           // CControlManager::lock 0x32d1bd
    virtual void unlockControls() = 0;                         // CControlManager::unlock 0x32d445
    virtual void enterCar(bool changeCamera) = 0;              // CControlManager::enterCar
    virtual void exitCar(bool restoreCamera) = 0;              // CControlManager::exitCar
    virtual void cameraFollowPlayer() = 0;
    virtual void cameraGoBehind(RetailPlayerObjectWord vehicle) = 0; // NULL: retailCameraNull
    virtual void cameraGoToSide(bool left) = 0;
    virtual void setTouchScreenInputs(bool enabled) = 0;
    virtual void raisePlayerEvent(std::int32_t id) = 0;        // EventManager::raise(EvPlayer(id))
    // Character::setAnimation on another Character (the driver); the Player answers its own.
    virtual void setAnimation(RetailPlayerObjectWord actor, std::int32_t id, float speed, bool loop,
                              bool force, bool mirror) = 0;
    virtual void positionInVehicle(bool left) = 0;             // Character::positionInVehicle
    virtual void justStoleCar(RetailPlayerObjectWord vehicle) = 0; // 0x301759
    virtual std::uint32_t lrand48() = 0;
    // PhysicAttributes::Init 0x3200f9 (teleportTo 0x304918..0x304944): RetailHeightController::init (OG-197 / OG-205).
    virtual void initPhysicAttributes(std::uint16_t material, std::uint16_t triangle,
                                      const std::array<float, 3> &position) = 0;
};

// K11 (OG-189, world_host_hud.*): the CHudManager callees of the Player.
class RetailPlayerHudPart {
  public:
    virtual ~RetailPlayerHudPart() = default;
    virtual bool isNearShop() = 0;                  // CHudManager::isNearShop
    virtual void nearShop() = 0;                    // CHudManager::nearShop
    virtual void notNearShop() = 0;                 // CHudManager::notNearShop
    virtual void switchWeapon() = 0;                // CHudManager::switchWeapon() 0x3238ad
    virtual void walking() = 0;                     // CHudManager::walking 0x323b01 (OG-179)
    // CHudManager::switchWeapon(int) 0x323d19 is retailHudSwitchWeapon (retail_weapon_manager.h)
    // over the WeaponManager and this view: AnimatedButton::setWeaponAnim (+0xb8) and
    // Ammo::setWeapon (+0x9c).
    virtual RetailWeaponHud &weaponHud() = 0;
    // CHudManager::showCash 0x3237e1: `+4 (the current hud)` vt+0xc (isWalking), then
    // CWalkingHud::showCash 0x32598d or (non-NULL) CDrivingHud::showCash 0x322fdd.
    virtual void showCash(bool show) = 0;
    // CHudManager::retroEffect 0x3235fd: RetroEffect (+0x84) vt+0x10 (on) / vt+0xc (off).
    virtual void retroEffect(bool enabled) = 0;
};

// K12: the SoundManager callees of RetailPlayerHost.
class RetailPlayerSoundPart {
  public:
    virtual ~RetailPlayerSoundPart() = default;
    virtual void playSound(std::int32_t sound, bool loop) = 0; // SoundManager +140 = 1, playEx, +140 = 0
    virtual void stopSound(std::int32_t sound) = 0;            // SoundManager::stop(sound, -1, 0)
};

// The facade's borrowed parts; all outlive the facade.
struct RetailWorldPlayerParts {
    RetailPlayerFramePart &frame;     // K05
    RetailPlayerVehiclePart &vehicle; // K06
    RetailPlayerScriptPart &script;   // K07
    RetailPlayerHudPart &hud;         // K11
    RetailPlayerSoundPart &sound;     // K12
};

// ------------------------------------------------------------------ K04: PhysicAttributes
// `new PhysicAttributes(1, 0)` 0x31b29d with the Player's physics identity: one PhysicInfo slot,
// no supplied body (RetailActorPhysics' owned one-slot RetailHeightController).
class RetailWorldPlayerPhysics final : public RetailCharacterPhysics {
  public:
    using RetailCharacterPhysics::RetailCharacterPhysics;
    // PhysicAttributes::ResetPhysicInfo 0x319d65: for each slot PhysicInfo::Reset 0x319cd5(s_world)
    // (triangle / selected node / index offset / vertices / normal / changed / random-edge cursor
    // to their reset values, the cached position kept, the slot's twelve local bodies' user data
    // deleted and DestroyBody'd), then onGround (+0x88) = wasOnGround (+0x89) = (slot == 0). That
    // is RetailHeightController::reset (retail_height.cpp); the s_world argument is the
    // controller's own world.
    void resetPhysicInfo() override;
};

// ------------------------------------------------------------------ K04: texture filtering
// ITexture's filtering fields as GS3DStuff::SetMaterialFiltering 0x2dc4a9 writes them, keyed by
// the texture a material's layer 0 names (getMaterial(i).TextureLayer[0].Texture: the texture
// object is shared by every material that names it). Values are the ITexture ctor's 0x2b81a5
// (+0x24 = +0x25 = 1, LOD bias +0x2c = 0.0f, dirty mask +0x38 = 0xff) until written. The renderer
// that consumes and clears the dirty mask (the driver's texture upload) is OG-172's draw path.
// Queued: these fields belong on the texture's native owner, RetailVideoDriverTextures::Texture
// (world_host_boundary.h, OG-191); until it carries them the K04 part keeps them by texture name.
struct RetailTextureFilterState {
    std::uint8_t filter24 = 1;      // ITexture +0x24 (dirty bit 0x1)
    std::uint8_t filter25 = 1;      // ITexture +0x25 (dirty bit 0x2)
    float lodBias = 0.f;            // ITexture +0x2c (dirty bit 0x20)
    std::uint32_t dirty = 0xff;     // ITexture +0x38
};

// ------------------------------------------------------------------ K04: the part
struct RetailWorldPlayerContextOwners {
    FileSystemBase &files;                  // CResFileManager (constructScene)
    RetailVideoDriverTextures &driver;      // IVideoDriver textures (Map::setMap getTexture / removeTexture)
    RetailScenePoolTimer &timer;            // Application::GetDevice()->getTimer()
    RetailHeightTerrain &terrain;           // PhysicAttributes' shared terrain context (step 6)
    b2World &world;                         // PhysicAttributes::s_world
    RetailActorGraph &graph;                // the scene manager's root (bindAnimation's addChild)
    RetailActorAnimationGlobals &animation; // Character's anim_ingame catalogue and timeline
    RetailSessionHost &session;             // ScriptManager, WantedLevelManager, GS3DStuff sky
    RetailWeaponManager &weapons;           // Application +0x50 (CHudManager::switchWeapon(int))
    RetailMapState &map;                    // Map::getInstance 0x2dbb59 (the application's Map)
    const std::shared_ptr<RetailPlayerObject> &player; // GS3DStuff::playerTest
    std::int32_t &context;                  // PlayerTest +428 (the Player's context word)
    RetailPlayerHudPart &hud;               // K11: CHudManager
};

// The part is also the K08 vehicle scene's texture-filter owner (OG-275): the ITexture filter fields
// are one store whichever caller of GS3DStuff::SetMaterialFiltering writes them.
class RetailWorldPlayerContext final : public RetailVehicleSceneTextureFiltering {
  public:
    explicit RetailWorldPlayerContext(const RetailWorldPlayerContextOwners &);
    ~RetailWorldPlayerContext() override;
    RetailWorldPlayerContext(const RetailWorldPlayerContext &) = delete;
    RetailWorldPlayerContext &operator=(const RetailWorldPlayerContext &) = delete;

    // ---- PlayerTest(b2World*) 0x303701
    // IrrlichtDevice timer getRealTime (the device clock, as a signed word).
    std::int32_t realTime();
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &);

    // ---- PlayerTest::switchContext 0x301a75
    // ScriptManager::getInstance()->freezeRunningScripts(0, context) 0x33e9c1: the AnyContext (-1)
    // target is read before switchContext stores the new context (the Player's word now).
    void freezeRunningScripts(std::int32_t context);
    void unlockFrozenScripts();             // ScriptManager::unlockFrozenScripts 0x33ecc1
    void resetWantedLevel();                // WantedLevelManager::getInstance()->resetWantedLevel
    // CColladaDatabase::constructScene(filename, &CColladaDatabase::DefaultFactory) 0x297ddd: one
    // CResFileManager load per name (RetailActorLoadedResource), one fresh RetailActorScene per
    // call. DefaultFactory (CColladaFactory) builds every SNode as an ordinary node, so no
    // `billboard` selection; an SInstanceEmitter (collada::CParticleSystemSceneNode) has no
    // native node in an actor scene and throws, as the session's factories do. NULL (a context
    // outside 0..1) throws: the native resource reader has no NULL name.
    std::shared_ptr<RetailActorScene> constructContextScene(const char *filename);
    // Character::bindAnimation 0x2f23fd("Bip01-node", AnimationInfo +164, NULL) over the scene
    // this part constructed: RetailActorAnimationHost (the scene, the graph, anim_ingame) and the
    // RetailActorAnimationBinding over the Player's clock and movement flags. The shadow is the
    // binding's shadow node (moved under the global root by bindAnimation's addChild).
    RetailPlayerContextAnimation bindContextAnimation(RetailActorScene &, const char *bone);
    // GS3DStuff::SetMaterialFiltering 0x2dc4a9(node, bilinear, trilinear), on the node and then,
    // recursively, every child (getChildren order). Per material i < getMaterialCount() whose
    // layer-0 texture is non-NULL:
    //   bilinear:                +0x25 = 1 (dirty 2), +0x24 = 1 (dirty 1)
    //   trilinear (!bilinear):   LOD bias +0x2c = -3.0f (dirty 0x20), then as bilinear
    //   neither:                 +0x25 = 0 (dirty 2), +0x24 = 0 (dirty 1)
    // each store (and its dirty bit) only when the value differs.
    void setContextMaterialFiltering(RetailActorScene &, bool bilinear, bool trilinear);
    // OG-275: RetailVehicleSceneTextureFiltering (world_host_vehicle_scene.h), the node-level
    // GS3DStuff::SetMaterialFiltering 0x2dc4a9(node, bilinear, trilinear) the K08 vehicle scene calls:
    // the same body as above from `node` (its materials, then every child), into the same filter
    // fields (an ITexture shared by a Player and a Vehicle material is one entry).
    void setMaterialFiltering(RetailActorSceneNode &node, bool bilinear, bool trilinear) override;
    // GS3DStuff::SetCulling 0x2dc079(node, type): ISceneNode::setAutomaticCulling 0x272a31 (+0x120
    // = type) on the node, then recursively on every child.
    void setContextCulling(RetailActorScene &, std::int32_t type);
    // `delete collisionBody->data; collisionBody->data = new Box2DUserInfo(this,
    // GS3DStuff::FindAMesh(sceneNode))` (0x301b58..0x301b8a): RetailActorPhysics::
    // rebindLiveMetadata with the live RetailActorCollisionBinding of the Player's identity, its
    // animation clock, the scene root and RetailActorScene::findMesh (FindAMesh 0x2dc175).
    void bindBodyUserData(RetailActorScene &);
    // CHudManager::switchWeapon(int) 0x323d19 (retailHudSwitchWeapon) on the K11 weapon view.
    void hudSwitchWeapon(std::int32_t id);
    void hudShowCash(bool show);            // CHudManager::showCash 0x3237e1 (K11)
    // The sky block (retailSwitchContextSky over GS3DStuff::getSkyBox / getSkyBoxTexture). The
    // original dereferences s_skyBox unconditionally: before step 7 it throws.
    void updateContextSky(bool jail);
    // Map::getInstance()->setMap(type) 0x328b41 over the session's video driver: for type 0 / 1,
    // driver->removeTexture(Map +0) (vt+0x7c, CNullDriver::removeTexture 0x2c071d) when +0 is set,
    // then +0 = driver->getTexture("./minimap_map.bmp" / "./prison_map.bmp") (vt+0x54,
    // RetailVideoDriverTextures::getTexture) and the bounds; then, for every type, the scale words
    // from (+0)->getSize()->Width (0x328b88). A NULL texture there is the original NULL dereference.
    void setMap(std::int32_t type);
    void retroEffect(bool enabled);         // CHudManager::retroEffect 0x3235fd (K11)

    // ---- state views (the renderer-side state this part owns)
    // The scenes this part constructed (CColladaDatabase::constructScene results), in order.
    std::vector<std::shared_ptr<RetailActorScene>> scenes() const;
    // OG-203 (K05): the animator of the context scene `binding` was bound over (its
    // RetailActorAnimationHost::pose, the pose evaluator of Character::updateAnimation 0x2f3489);
    // NULL when no bindContextAnimation of this part produced `binding`.
    std::shared_ptr<RetailActorPose> pose(const RetailActorAnimationBinding &binding) const;
    // The filtering fields of a texture (by name); the ctor values when SetMaterialFiltering
    // never reached it.
    RetailTextureFilterState textureFilter(const std::string &texture) const;
    const std::map<std::string, RetailTextureFilterState> &textureFilters() const { return filters; }
    // Map +0: the video-driver texture identity Map::setMap stored (0 = NULL, before any setMap). OG-407: the word is
    // the Map singleton's own (RetailMapState::texture), which Map::draw reads.
    std::uint64_t mapTexture() const { return o.map.texture; }

  private:
    struct Construction {
        std::shared_ptr<RetailActorScene> scene;
        std::unique_ptr<RetailActorAnimationHost> operations;
        std::unique_ptr<RetailActorAnimationBinding> binding;
    };
    Construction &construction(const RetailActorScene &);
    RetailPlayerObject &player() const;
    void filterNode(const RetailActorSceneNode &, bool bilinear, bool trilinear);
    void cullNode(RetailActorSceneNode &, std::int32_t type);

    RetailWorldPlayerContextOwners o;
    std::map<std::string, std::shared_ptr<RetailActorLoadedResource>> loaded;
    std::vector<Construction> constructions;
    std::map<std::string, RetailTextureFilterState> filters;
};

// ------------------------------------------------------------------ the K11 adapter
// The production RetailPlayerHudPart: the K11 RetailWorldHud (world_host_hud.h, CHudManager). Each
// method is the CHudManager call of the same name; weaponHud() is the HUD itself (its
// setWeaponAnim / setAmmoWeapon). switchWeapon() reads the WeaponManager the application binds
// with RetailWorldHud::bindWeaponManager (it throws before that).
class RetailWorldPlayerHud final : public RetailPlayerHudPart {
  public:
    explicit RetailWorldPlayerHud(RetailWorldHud &hud) : hud(hud) {}
    bool isNearShop() override;
    void nearShop() override;
    void notNearShop() override;
    void switchWeapon() override;
    void walking() override;
    RetailWeaponHud &weaponHud() override;
    void showCash(bool show) override;
    void retroEffect(bool enabled) override;

  private:
    RetailWorldHud &hud;
};

// ------------------------------------------------------------------ K04: PlayerTest::Respawn (OG-275)
// The production RetailPlayerRespawn (world_host_script_game.h; SaveGame::LoadAndApply block 4):
// PlayerTest::GetPlayer()->Respawn() is RetailPlayerObject::respawn over these callees:
//   gameObjectLists   GameObjectManager::s_gom (RetailScriptGameOwners::gameObjectLists)
//   teleportTarget    the four LevelObject reads of teleportTo's destination: the K33 part's
//                     rotation / position / materialId / triangleId (RetailWorldScriptObjects)
//   playerWeapons     PlayerTest::switchWeapon(bool)'s K14 callees (RetailWorldPlayerWeaponHost)
// The other callees are the Player's own or RetailPlayerObjectHost methods (the K04 facade).
struct RetailWorldPlayerRespawnOwners {
    RetailScriptGameOwners &world;        // GetPlayer, s_gom
    RetailWorldScriptObjects &objects;    // K33: the LevelObject virtual reads
    RetailPlayerWeaponHost &weapons;      // K14
};

class RetailWorldPlayerRespawn final : public RetailPlayerRespawn, private RetailPlayerRespawnHost {
  public:
    explicit RetailWorldPlayerRespawn(const RetailWorldPlayerRespawnOwners &owners) : o(owners) {}
    // PlayerTest::Respawn 0x3049e5 on PlayerTest::GetPlayer 0x300dc9 (NULL: the original NULL
    // dereference, thrown).
    void respawn() override;

  private:
    RetailGameObjectManagerLists *gameObjectLists() override;
    RetailPlayerTeleportTarget teleportTarget(RetailLevelObject &destination) override;
    RetailPlayerWeaponHost &playerWeapons() override;
    RetailWorldPlayerRespawnOwners o;
};

// ------------------------------------------------------------------ K05: the Player's combat view (OG-275)
// The production RetailPlayerCombatSource (world_host_targets.h): the Player as the OG-143 Character
// combat code reaches it (RetailCharacterCombatContext), so retailCharacterGoToCombatIdle / Ready /
// SwitchCombatAnimation / ... run on the canonical RetailPlayerObject through the ONE Character
// combat interface. The world is the K18 RetailWorldCharacterCombat (the same RetailCharacterCombatHost
// the NPC contexts use); the Character statics are the application's.
//
// The Player's view of each RetailCharacterCombat row (PlayerTest +4 vtable 0x4aaf6c):
//   fields               the Character words of the RetailPlayerObject (movement flags, animation,
//                        nextAnimation, punch / kick / accuracy, +156, target +260, s_type category)
//   combatCategory428 / combatFaction / combatFlags356   NPC words (read for category 5 only; the
//                        Player is category 8): throw
//   combatSetAnimation   vt+0xa0 Character::setAnimation 0x2f1d91
//   combatShoot          vt+0xa4 PlayerTest::shoot 0x303b6d (OG-276): Character::shoot 0x2f55d1 over this view,
//                        then EventManager::raise(EvPlayer(22, 2)) (the Character host) when it shot
//   combatWeaponOrNull   vt+0xd8 PlayerTest::getWeapon 0x301745 (WeaponManager::getCurrentWeapon):
//                        the RetailWeaponObject's combat view (NULL stays NULL)
//   combatPosition / Front / Right   vt+0x30 / 0x3c / 0x38 (LevelObject 0x31684d / 0x31782d / 0x317855)
//   combatRotation / SetRotation     the scene root (sceneNode +16); NULL throws
//   combatSpecificAnimation / IsPlayer / IsDead / GoToIdle / RemoveCollisions / ResetCollisions / Hide
//                        the Character functions (0x2f1a31, 0x2f1999, vt+0x54 0x2f1f1d, 0x2f1cfd,
//                        0x2f2b69, 0x2f3091, 0x2f31bd)
//   combatRunToLocation  vt+0xd4 PlayerTest::runToLocation 0x3014ed
//   combatSetNpcHitByCar NPC::setHitByCar on the Player: throws (RetailPlayerObject::setNpcHitByCar)
//   combatShadowSetVisible   shadowNode (+176) setVisible; NULL throws
//   combatPositionInVehicle  Character::positionInVehicle 0x2f4a79 on the Player (OG-326): the K07 part's
//                        positionInVehicle (RetailWorldPlayerScript, the one Player body)
//   combatHijacked / ExitVehicle / GetInVehicle / CloseVehicleDoorFromInside / ThrowOutDriver
//                        Character::hijacked 0x2f64b9 / exitVehicle 0x2f6001 / getInVehicle 0x2f390d /
//                        closeVehicleDoorFromInside 0x2f1921 / throwOutDriver 0x2f4cf9 on the Player: throw naming
//                        them. The original never runs them on the Player (OG-326, every caller is NPC code: the
//                        only bl sites are Character::switchMoveAnimation 0x2f661d (reached only from
//                        Character::switchAnimation 0x2f6af1, called only by NPC::switchAnim 0x2fd99a) and
//                        Character::enterVehicle 0x2f50c9 (called only by NPC::Update 0x30071a / 0x300970); none
//                        is virtual or address-taken), and the Player's car transitions are RetailPlayer's own
//                        (OG-140), so no Player owner exists for them (OG-368: PlayerTest's Character vtable
//                        0x4aaf64 ends at slot 0xe0 goToVehicle and holds none of them)
//   combatVehicle        Character +188 (the Player's name store) as the K20 seat view the K05 frame
//                        part's vehicleObject resolves; no vehicle is the original NULL dereference
struct RetailWorldPlayerCombatOwners {
    RetailCharacterCombatHost &host;              // K18 RetailWorldCharacterCombat
    RetailCharacterGlobals &character;            // Character statics (RetailCharacterWorld::globals)
    RetailCharacterCombatGlobals &globals;        // Character::s_bloodsplash / m_bloodSplash / fists sequence
    RetailPlayerFramePart &frame;                 // K05: Character +188 -> the K20 seat view
    RetailCharacterHost &events;                  // K17: EventManager::raise(EvPlayer) (PlayerTest::shoot)
    RetailPlayerScriptPart &script;               // K07: Character::positionInVehicle 0x2f4a79 (OG-326)
};

class RetailWorldPlayerCombat final : public RetailPlayerCombatSource {
  public:
    explicit RetailWorldPlayerCombat(const RetailWorldPlayerCombatOwners &owners);
    ~RetailWorldPlayerCombat() override;
    RetailWorldPlayerCombat(const RetailWorldPlayerCombat &) = delete;
    RetailWorldPlayerCombat &operator=(const RetailWorldPlayerCombat &) = delete;
    // `player` must be the canonical RetailPlayerObject (anything else throws). The context's self
    // view lives as long as this source and is rebuilt when another Player object is passed.
    RetailCharacterCombatContext playerCombat(RetailTargetEntity &player) override;

  private:
    class Self;
    RetailWorldPlayerCombatOwners o;
    std::unique_ptr<Self> self;
};

// ------------------------------------------------------------------ the facade
class RetailWorldPlayerHost final : public RetailPlayerObjectHost {
  public:
    // `targets` is the K03 RetailWorldPlayerTargets (world_host_targets.h), `achievements` the
    // K13 RetailWorldAchievements part.
    RetailWorldPlayerHost(RetailWorldPlayerContext &context, RetailPlayerTargetHost &targets,
                          RetailWorldAchievements &achievements, const RetailWorldPlayerParts &parts);

    // ---- RetailPlayerObjectHost: K04
    std::int32_t realTime() override;
    RetailPlayerTargetHost &targetWorld() override; // K03
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &) override;
    void freezeRunningScripts(std::int32_t context) override;
    void unlockFrozenScripts() override;
    void resetWantedLevel() override;
    std::shared_ptr<RetailActorScene> constructContextScene(const char *filename) override;
    RetailPlayerContextAnimation bindContextAnimation(RetailActorScene &, const char *bone) override;
    void setContextMaterialFiltering(RetailActorScene &, bool bilinear, bool trilinear) override;
    void setContextCulling(RetailActorScene &, std::int32_t type) override;
    void bindBodyUserData(RetailActorScene &) override;
    void hudSwitchWeapon(std::int32_t id) override;
    void hudShowCash(bool show) override;
    void updateContextSky(bool jail) override;
    void setMap(std::int32_t type) override;
    void retroEffect(bool enabled) override;
    // ---- K13
    void recordDamage(std::int32_t amount) override;
    // ---- K05
    void processWantedLevel() override;
    void controlsUpdate() override;
    RetailActorHeadingPoint cameraPosition() override;
    bool updateAnimation(float elapsed) override;
    RetailActorHeadingPoint rootBonePosition() override;
    void raiseNpcVehicleEvent(std::int32_t id, RetailPlayerObjectWord vehicle) override;
    bool vehicleIsDead(RetailPlayerObjectWord vehicle) override;
    bool moveTo(RetailPlayerObjectWord vehicle) override;
    void onObjectKilled(RetailLevelObject *target) override;
    bool orientTowards(const RetailActorHeadingPoint &direction) override;
    void vehicleStop(RetailPlayerObjectWord vehicle) override;
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord vehicle) override;
    RetailPlayerObjectWord vehicleWord(const RetailCharacterVehicle *) override;
    void ready(float speed) override;
    void exitSniping(bool changeCamera) override;
    void vehicleApplyDamage(RetailPlayerObjectWord vehicle, std::int32_t amount, RetailLevelObject *source,
                            bool bypassArmor) override;
    void retypeUsedVehicle(RetailPlayerObjectWord vehicle) override;
    void releaseRentedVehicle(RetailPlayerObjectWord previous) override;
    void sampleAndSave() override;
    bool switchCombatAnimation() override;
    // ---- K11
    bool hudIsNearShop() override;
    void hudNearShop() override;
    void hudNotNearShop() override;
    void switchHudWeapon() override;
    void hudWalking() override;
    // ---- K12
    void playSound(std::int32_t sound, bool loop) override;
    void stopSound(std::int32_t sound) override;
    // ---- K06
    void setDoorVehicle(RetailPlayerObjectWord vehicle) override;
    void clearDoorVehicle() override;
    void moveToDoor(RetailPlayerObjectWord vehicle, RetailPlayerDoor door) override;
    void syncBodyToPosition() override;
    void faceAwayFromVehicleRight(RetailPlayerObjectWord vehicle) override;
    void rotateSceneToVehicle(RetailPlayerObjectWord vehicle) override;
    void copyVehiclePhysicInfo(RetailPlayerObjectWord vehicle) override;
    std::int32_t metatype(RetailPlayerObjectWord object) override;
    void immobilize(RetailPlayerObjectWord vehicle) override;
    void mobilize(RetailPlayerObjectWord vehicle) override;
    void openDoor(RetailPlayerObjectWord vehicle, bool left) override;
    void openDoorFromInside(RetailPlayerObjectWord vehicle, bool left) override;
    void closeDoor(RetailPlayerObjectWord vehicle, bool left) override;
    RetailPlayerDoor nearestDoor(RetailPlayerObjectWord vehicle) override;
    void setDriverToPlayer(RetailPlayerObjectWord vehicle) override;
    void vehicleStartDriving(RetailPlayerObjectWord vehicle) override;
    void vehicleStopDriving(RetailPlayerObjectWord vehicle) override;
    float vehicleSpeed(RetailPlayerObjectWord vehicle) override;
    // ---- K07
    RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord vehicle) override;
    bool isInCinematic() override;
    bool areBlockingCommandsSkipped() override;
    void playerDrives(RetailPlayerObjectWord vehicle) override;
    void lockControls() override;
    void unlockControls() override;
    void enterCar(bool changeCamera) override;
    void exitCar(bool restoreCamera) override;
    void cameraFollowPlayer() override;
    void cameraGoBehind(RetailPlayerObjectWord vehicle) override;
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
    // ---- answered by RetailPlayerObject itself (RetailPlayerObject::CarHost): never reached
    bool isCurrentAnimation(std::int32_t id) override;
    std::int32_t specificAnimation(std::int32_t id) override;
    void setAnim(std::int32_t id, bool loop, bool force, bool mirror, float speed) override;
    void removeCollisions() override;
    void resetCollisions() override;
    void alignRotationToSceneUp() override;
    void setTarget(bool changeCamera) override;
    std::int32_t ambientSound() override;
    void showWeapon(bool visible) override;
    bool weaponUsableFromVehicle() override;
    void hideMesh() override;
    void showMesh() override;
    void setVehicle(RetailPlayerObjectWord vehicle) override;
    void storeFacingFromFront() override;
    void setCameraOffset(const std::array<float, 3> &offset) override;
    void setSceneRotation(const std::array<float, 4> &rotation) override;
    void setPosition(const std::array<float, 3> &position) override;
    std::array<float, 3> position() override;

  private:
    RetailWorldPlayerContext &k04;
    RetailPlayerTargetHost &targets;
    RetailWorldAchievements &achievements;
    RetailWorldPlayerParts parts;
};
