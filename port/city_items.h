#pragma once

// OG-490: the GameObjectManager Items and the Character blood puddles of CityRender's path (VEHICLE.md "OG-490").
//
// CityRender has no RetailWorldSession, so NPC::die 0x2ff01d's Item::drop 0x2fc851 (OG-489: a record until now) needs
// an owner for the Item it creates. CityItemWorld is that owner, built as CityVehiclePhysics and CityAiManager build
// theirs: a RetailGameObjectManager over the metatypes.gmap catalogue whose factory creates only Items (new Item(15)
// 0x2fc3e5 + Item::Load 0x2fc6bd, RetailItem), its RetailScenePoolManager (the Item model pools LevelObject::Load
// creates, Item::setupSceneNode's collectible / badge glow pools over this world's CGameBillboardFactory, and
// Character::loadBloodObjects 0x2f18b5's "./blood_puddle.bdae" and "./p_blood_00.bdae" pools), and the
// GS3DStuff::update rows that reach an Item:
//   * the list-1 loop (0x2e080c..0x2e0824: vt+0x6c Item::Update 0x2fc749, the next object read after the call), then
//     the list-0 walk (0x2e0872..0x2e089a / 0x2e0b18..0x2e0b8e: GS3DStuff::checkForDespawn 0x2dd0c1, a visible object's
//     Item::Update, +4 bit 3 into the pickable vector), at the frame's start (captureCitySpawnFrame);
//   * GS3DStuff::checkPickableProximity 0x2deba1 (0x2e0a3c) after the frame's object pass;
//   * Item::pickup 0x2fcff9 (retailItemPickup over the canonical RetailItem: Item::isUsable, Item::add,
//     Item::playPickupSound, Item::lock), whose PlayerTest / AchievementManager / SoundManager callees are the
//     renderer's (RetailItemPickupHost); the camera, wanted, spawn-centre and player reads are the renderer's
//     snapshot of the update (CityItemFrame).
// Nothing here is a second implementation: Item::drop is retailItemDrop (world_host_npc_combat_binding.h), the
// despawn test is retailGs3dCheckForDespawn and GameObjectManager::despawn is retailGameObjectDespawn, the pickable
// test is retailGs3dCheckPickableProximity (world_host_gs3d.h), the Item scene calls are retailItemSetupSceneNode and
// the bodies RetailWorldKindsHost runs (world_host_kinds.cpp). What is CityRender's own is the draw (the scenes'
// retailActorSceneDrawList on the actor pass) and the puddle's parent: a CityRender pedestrian is a spawn mesh, not a
// RetailActorScene, so the puddle root takes the pedestrian's root matrix (its spawn placement) times its own relative
// transformation instead of an ISceneNode parent edge.

#include "city_view.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene_draw.h"
#include "retail_game_object_manager.h"
#include "retail_level_object_kinds.h"
#include "retail_material_renderer.h"
#include "retail_scene.h"
#include "retail_scene_pool.h"
#include "retail_achievements.h"
#include "retail_weapon_manager.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class FileSystemBase;
class RetailColladaAnimatorDatabase;
class RetailColladaSceneFactory;

// The renderer's state the Item rows read, as of the call that passes it: Item::Update's camera, the
// WantedLevelManager word Item::isUsable / Item::update read, SpawnPoint::s_outterCenterCiv and
// GS3DStuff::checkPickableProximity's PlayerTest reads. A word the renderer cannot give is nullopt, and reading it
// throws (the original dereferences it). Item::pickup's PlayerTest / AchievementManager / WeaponManager /
// SoundManager callees are the renderer's RetailItemPickupHost (Owners::pickup).
struct CityItemFrame {
    // CameraManager::getInstance()->getCamera() vt+0xb0 getPosition (Item::Update 0x2fc749).
    std::optional<std::array<float, 3>> cameraPosition;
    std::int32_t wantedLevel = 0; // WantedLevelManager::getInstance 0x2dba05 +8
    // GS3DStuff::checkForDespawn 0x2dd0c1: SpawnPoint::s_outterCenterCiv (this update's UpdateSpawnCenters).
    std::optional<std::array<float, 3>> outerCenterCivilian;
    // GS3DStuff::checkPickableProximity 0x2deba1: PlayerTest +240 (Character +236; bit 0x400 is the only one read),
    // (player + 4) vt+0xbc getVehicle, the Player's and its Vehicle's vt+0x30 GetPosition.
    std::uint32_t playerFlags240 = 0;
    bool playerHasVehicle = false;
    std::optional<std::array<float, 3>> playerPosition, playerVehiclePosition;
    // Application +0x50 WeaponManager: whether the renderer has one for the Player (OG-493: CityRender's
    // CityPlayerWeapons, once loaded). Without one, Item::pickup 0x2fcff9 of a weapon Item (itemType 4..9, Item::add's
    // addWeapon / addAmmo) is not run; the Item stays and unboundWeaponPickups() counts it once.
    bool weaponManagerBound = false;
};

// One Character's blood puddle as CityRender places it: the Character's scene root matrix this frame (a pedestrian's
// spawn placement) and, while NPC::Update 0x3007f4 fades the dead body, its GS3DStuff::SetMaterialType(node, 25) /
// SetAlpha(node, alpha, 0) (the puddle is a child of that node, so both reach it).
struct CityBloodPuddlePlacement {
    RetailSceneMatrix characterRoot = retailSceneIdentity;
    std::optional<std::uint8_t> fadeAlpha;
};

class CityItemWorld final : public CityItemDrops {
  public:
    struct Owners {
        FileSystemBase& files;                    // CResFileManager
        RetailColladaAnimatorDatabase& animators; // the CGameBillboardFactory's constructScene(true) animator tail
        RetailColladaSceneFactory& gameFactory;   // CGameFactory::getInstance 0x2db9a9 (Item models, the puddle)
        CityMetatypeCatalog metatypes;            // metatypes.gmap (CreateGameObjectFromMetatype's catalogue)
        RetailItemPickupHost& pickup; // Item::pickup's callees
        bool bloodOn = true; // Character::b_isBloodOn (.data 1): Character::loadBloodObjects creates the pool
    };
    explicit CityItemWorld(Owners);
    ~CityItemWorld() override;
    CityItemWorld(const CityItemWorld&) = delete;
    CityItemWorld& operator=(const CityItemWorld&) = delete;

    // ---- CityItemDrops (city_view.h)
    // Item::drop(int, vector3d, int) 0x2fc851 (retailItemDrop over this world's GameObjectManager).
    void dropItem(int32_t metatype, const std::array<float, 3>& position, int32_t amount) override;
    // Character::showBloodPuddle 0x2f2cd9's b_isBloodOn part: SceneNodeManager::grab(s_bloodpuddle) when the Character
    // has none (`puddle`, Character +bloodPuddle), SetMaterialFlag 2 / 4 / 16 true, the parent edge (placeBloodPuddle),
    // setVisible(true), the first animator's timeline setLoop(false), setPosition(0, 0, -13).
    void showBloodPuddle(void*& puddle) override;
    // Character::removeBloodPuddle 0x2f172d (Character::clean): b_isBloodOn and a puddle: setVisible(false), the
    // parent's removeChild, Character +bloodPuddle = 0. The pooled scene is not returned to its pool (as the original).
    void removeBloodPuddle(void*& puddle) override;
    // OG-668: added to CityItemFrame::playerPosition, which is the player's place on the ground.
    void playerRootHeight(float height) override { playerHeight156 = height; }
    // OG-668: Character::m_bloodSplash over Character::loadBloodObjects' "./p_blood_00.bdae" pool: a child of the scene
    // root that stays visible once shown (GS3DStuff::updateVisibility 0x2dd7e1 then lists it every frame).
    // BloodSplashAnimCallback 0x2f2c35 stops its timeline at the first frame.
    CityBloodSplash* bloodSplash() override;

    // GS3DStuff::update 0x2e078d's Item rows at the start of an update that runs GS3DStuff::update: the list-1 loop,
    // then the list-0 walk (checkForDespawn, Item::Update of a visible object, the pickable vector).
    void updateObjects(int32_t elapsedMs, uint32_t timeMs, const CityItemFrame& frame);
    // GS3DStuff::checkPickableProximity 0x2deba1 over this update's pickable vector (0x2e0a3c).
    void checkPickableProximity(const CityItemFrame& frame);
    // A level reload (GS3DStuff::tearDown 0x2df419's GameObjectManager::Clear 0x314fa0 and SceneNodeManager::tearDown,
    // then the load's Character::loadBloodObjects): every Item and every pooled scene goes; the Characters holding a
    // puddle must be gone already (their words dangle otherwise).
    void clearLevel();

    // The puddle `puddle` (a showBloodPuddle grab) follows its Character this frame.
    void placeBloodPuddle(void* puddle, const CityBloodPuddlePlacement& placement);
    // The frame's OnAnimate at `timeMs` (the Item model timelines, the camera-facing glow billboards, the puddle
    // timelines) and every visible scene's draw list in pool order. `cameraTarget` is CameraManager's getTarget (the
    // CustomBillboardSceneNode::OnAnimate 0x2f800d input with `cameraEye`).
    RetailActorDrawList drawList(uint32_t timeMs, const std::array<float, 3>& cameraEye,
                                 const std::array<float, 3>& cameraTarget);
    // The surfaces every scene this world can show would draw (each Item metatype NPC::die drops, the collectible
    // glow, the puddle, the blood splash), for CityRender's texture reservation before prepareCityMaterialTextures.
    std::vector<CitySurface> reservationSurfaces();

    // The tests' and probes' reads.
    RetailGameObjectManager& manager();
    RetailItem* firstItem(int32_t list);
    // OG-495 review: the Items in GameObjectManager list 0 (Item::drop's +4 |= 0x101, Item::show's move to list 0) as
    // SpawnPoint::hasCloseNeighbors 0x306d2d reads them: s_type[+0x24], +4 and vt+0x30 GetPosition.
    std::vector<CitySpawnNeighbor> listZeroNeighbors();
    std::size_t itemCount();
    // The last Item::drop's arguments and the Item it made (the smoke's report; the Item may be gone since).
    struct DropRecord {
        int32_t metatype = 0, itemMetatype = 0, itemType = 0, amount = 0;
        std::array<float, 3> position{};
    };
    const std::optional<DropRecord>& lastDrop() const { return lastDropRecord; }
    std::uint64_t pickups() const { return pickupCount; }
    // OG-493: the weapon Items (itemType 4..9) among pickups(): Item::add's addWeapon / addAmmo ran.
    std::uint64_t weaponPickups() const { return weaponPickupCount; }
    std::uint64_t despawns() const { return despawnCount; }
    // Weapon Item pickups not run for want of a WeaponManager, by Item type (each Item counted once).
    const std::map<std::int32_t, std::uint64_t>& unboundWeaponPickups() const { return unboundWeaponCounts; }
    // Light nodes the draw left unregistered (no driver dynamic lights on CityRender's actor pass: open item).
    std::uint64_t unregisteredLights() const { return lightsNotRegistered; }
    int bloodPuddlePool() const { return puddlePool; }
    // The puddle pool's nodes not free (grabbed and never returned).
    std::size_t bloodPuddlesHeld();
    const RetailMaterialRendererRegistry& registry() const;

  private:
    class Impl;
    // Initialised before `d`: the Impl constructor writes puddlePool.
    std::uint64_t pickupCount = 0, weaponPickupCount = 0, despawnCount = 0, lightsNotRegistered = 0;
    std::optional<DropRecord> lastDropRecord;
    std::map<std::int32_t, std::uint64_t> unboundWeaponCounts;
    int puddlePool = -1;
    float playerHeight156 = 0;
    std::unique_ptr<Owners> source;
    std::unique_ptr<Impl> d;
    friend class Impl;
};

// OG-493: Application +0x50, the WeaponManager of CityRender's Player (VEHICLE.md "OG-493"). The retail session's
// RetailWeaponManager (WeaponManager.cpp) over CityRender's owners, so Item::add 0x2fca3d's weapon branch
// (Item::addWeapon 0x2fc941, Item::addAmmo 0x2fc909) runs the original WeaponManager and Weapon code:
//   * GS3DStuff::load step 9 (0x2dfb15): WeaponManager::init 0x3312cd (both contexts' ten Weapons from
//     retailWeaponTypeMetatypes, Fists unlocked: Weapon::unlock 0x330835's AchievementManager::recordWeapon(0, false);
//     the ammunition zeroed; CHudManager::toggleWeaponSelector(false)) and WeaponManager::setPlayer 0x331141;
//   * GS3DStuff::unload's WeaponManager::clean 0x3311e9 before a reload's step 9 (reload);
//   * CHudManager::switchWeapon(int) 0x323d19 / switchWeapon() 0x3238ad (retailHudSwitchWeapon over the renderer's
//     CHudManager +0xb8 AnimatedButton and +0x9c Ammo).
// Each Weapon is a RetailWeaponState loaded from its metatypes.gmap record (Weapon::Load 0x330665's scalar part,
// RetailWeaponState::loadScalars, as CityPlayback's NPC guns); the context word (PlayerTest +0x1ac) is 0, as
// CityRender's Player never switches context. What CityRender cannot give is explicit:
//   * Weapon::Load's gun scene (LevelObject::Load's model) is not built: LevelObject +16 is NULL, so
//     WeaponManager::setWeapon 0x331821 hangs no gun from the Player's hand (its `primary || type == 0` test). OG-496:
//     CityRender draws the current gun from the Player's r_h_weapon-node / l_h_weapon-node instead, as it draws an
//     armed NPC's (CityArmedHand, city_combat_draw.h), and its muzzle identities are CityPlayback's (MeleeGun);
//   * the projectile weapon's Rocket (WeaponManager::swapWeapon 0x3318e5's Weapon::reloadRocket 0x330581,
//     CreateGameObjectFromMetatype(126)) has no owner: reaching it throws;
//   * OG-496: the device timer, sound, bullet trace, muzzle and flash-timeline callees of Weapon.cpp (Weapon::isReady
//     0x330a49, Weapon::shoot 0x331021, Weapon::reload 0x330bf9's playReloadSound) reach the RetailWeaponHost
//     CityPlayback binds for the call (CityPlayerArmory::bindWeaponScene, city_view.h); unbound, reaching one throws.
class CityPlayerWeapons final : public CityPlayerArmory {
  public:
    // The renderer's owners, borrowed.
    struct Owners {
        // The metatypes.gmap type-4 records by metatype id (CityAssets::weaponMetatypes).
        const std::map<uint32_t, CityWeaponMetatype>& metatypes;
        // PlayerTest::GetPlayer's reads (+0xf0, getVehicle, +0x1fc[context]) and CHudManager::toggleWeaponSelector
        // 0x3236e9 (WeaponManager::init / lockAllWeapons, Weapon::unlock 0x330835). Its two scene-node reads are not
        // made: the Player's scene identities are CityPlayerWeapons' own (CityRender draws the Player from its skeleton).
        RetailWeaponManagerHost& player;
        RetailWeaponHud& hud; // CHudManager +0xb8 AnimatedButton::setWeaponAnim 0x326fa1, +0x9c Ammo::setWeapon 0x325ed5
        // AchievementManager::s_achievementManager (Weapon::lock / unlock's recordWeapon 0x345935), when loaded.
        std::optional<RetailAchievementState>& achievements;
    };
    explicit CityPlayerWeapons(Owners);
    ~CityPlayerWeapons() override;
    CityPlayerWeapons(const CityPlayerWeapons&) = delete;
    CityPlayerWeapons& operator=(const CityPlayerWeapons&) = delete;

    // GS3DStuff::load step 9: WeaponManager::init 0x3312cd, then setPlayer 0x331141 (the Player Character).
    void load();
    // A level reload: GS3DStuff::unload's WeaponManager::clean 0x3311e9, then load(). The caller drops the CHudManager
    // +0x9c Ammo pointer first (OG-476: the original's dangles, never read).
    void reload();
    bool loaded() const;

    RetailWeaponManager& manager();
    // CHudManager::switchWeapon(int) 0x323d19: getWeaponInList(id), setWeaponAnim(type), swapWeapon(id), Ammo::setWeapon.
    void hudSwitchWeapon(std::int32_t id) override;
    // CHudManager::switchWeapon() 0x3238ad: nextWeapon(1), setWeaponAnim(type), swapWeapon(), Ammo::setWeapon.
    void hudSwitchWeapon() override;
    // OG-496: CHudManager::limitToWeapon 0x323cdd's WeaponManager part: WeaponManager::limitToWeapon(id, -1)
    // 0x331495, then CHudManager::switchWeapon() 0x3238ad (hudSwitchWeapon()). The caller grays the +0xb8 / +0xbc
    // AnimatedButtons (id != -1).
    void limitToWeapon(std::int32_t id);
    std::int32_t playerContext() const { return context; }

    // ---- CityPlayerArmory (city_view.h)
    RetailWeaponManager* weaponManager() override;
    uint32_t weaponMetatype(const RetailWeaponState& weapon) override;
    void bindWeaponScene(RetailWeaponHost* host) override;
    // OG-497: whether the gun model (LevelObject +16, an identity here) of `weapon` hangs from a Player hand with the
    // hand and the gun scene visible (WeaponManager::setWeapon 0x331821's addChild / setVisible pair, Weapon::show
    // 0x3303d1). Fists: false (no model).
    bool gunSceneShown(const RetailWeaponState& weapon) const;
    // The Weapon objects alive (the GameObjectManager's; both contexts' lists after init: 20).
    std::size_t weaponObjects() const;

  private:
    class Impl;
    std::int32_t context = 0; // PlayerTest +0x1ac (CityRender's Player stays in context 0)
    std::unique_ptr<Impl> d;
};
