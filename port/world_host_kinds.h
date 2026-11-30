#pragma once

// OG-195 (cluster K27, HOST_INVENTORY.md): the production RetailLevelObjectKindsHost, the callees of the
// canonical Item / Checkpoint / Shop / Path kinds (retail_level_object_kinds.h) outside their own
// translation units. RetailWorldSession composes one RetailWorldKindsHost and hands it to the canonical
// creators (RetailCanonicalCreatorOwners::kindHost), so every kind object the world load creates calls it.
// Each method and its native owner (LEVEL_OBJECT.md "OG-195"):
//
//   cameraPosition         CameraManager::getInstance 0x332539 ->getCamera 0x331dd5 (+8) vt+0xb0 getPosition:
//                          the application RetailCameraManager's camera node position
//   minimap                Application::GetInstance 0x2d528d +0x4c CHudManager +0x88: the application
//                          RetailHud's MiniMap (RetailHud builds it in its constructor: never NULL)
//   loopCheckpointAnimation  Checkpoint::grabSceneNode 0x2f763d after Transformation::grabSceneNode:
//                          ISceneNode::getAnimators 0x272915; with an animator, the first one's
//                          ISceneNodeAnimator::setAnimationClip(0) 0x288219 (= its timeline +8 vt+0x10
//                          CTimelineController::setClip(0) 0x2b29c1) and getTimelineCtrl 0x288289 (+8)
//                          vt+0x40 setLoop(true): RetailTimeline::setClip / setLoop of the first
//                          RetailColladaAnimator (retailFirstAnimatorTimeline)
//   tutorialsEnabled       ScriptManager +0x4e: the session's K32 RetailWorldWantedHost::scriptTutorialsArmed
//                          (the ScriptManager ctor 0x33cfb9 stores 1; nothing writes it again)
//   missionFailureCount    ScriptManager::getMission 0x33d08d (+0x3c) ->Mission::failureCount 0x335ca5 (+0xec):
//                          the session ScriptManager's RetailMission
//   inCinematic            ScriptManager::isInCinematic 0x33d04d: the session's ScriptManager
//   setTutorialIds         MenuManager::setTutorialIds 0x2e3e8d (+0x48 / +0x4c): the in-game tutorial owner
//                          RetailWorldWantedTutorial (K38 / K42), the same one K32 forwards to
//   menuDepth / menuPopAll / menuPushTutorial
//                          MenuManager::getDepth 0x2e465d (MenuFX +0xbc ->+0xe4), popAll(false) 0x2e6461,
//                          push("Tutorial", true) 0x2e64bd: the application RetailMenuManager
//   playerClosestShopIs / setClosestShop
//                          PlayerTest +0x140 == this / PlayerTest::setClosestShop 0x301091 on the session's
//                          Player: RetailPlayerObject::closestShop holds this host's RetailPlayerShop view of
//                          the Shop (radius, GetPosition, Shop::trigger)
//   playerPosition         PlayerTest +4 vt+0x30 GetPosition (RetailPlayerObject::getPosition)
//   playerFlags            PlayerTest +0xf0 (Character +0xec: RetailCharacter::flags240)
//   playerDriving / playerHasVehicle
//                          PlayerTest +4 vt+0xbc (the non-virtual thunk 0x30121c) / vt+0x1c: both are
//                          PlayerTest::getVehicle 0x301231 (RetailPlayerObject::getVehicle) != NULL
//   vehiclePosition / vehicleHealth / vehicleMaxHealth / vehicleRepairPrice
//                          getVehicle's Vehicle: vt+0x30 GetPosition, Vehicle::getHealth 0x307b69 (+0x398),
//                          getMaxHealth 0x307b61 (+0x394), +0xc0 (Vehicle::Load 0x31005e: Car +0x5c), over
//                          RetailVehicle through the K20 seat view (RetailSpawnSeatVehicles::vehicle)
//   richAsCroesus / playerCash  PlayerTest::isRichAsCroesus 0x300de5 (+0x1a0 byte) / +0x1a4:
//                          RetailPlayerObject::weaponState
//   setRepairCost          MenuManager::setRepairCost 0x2e3eb5: RetailMenuManager::repairCost (+0x50)
//   pushCarRentalMenu / pushWeaponShopMenu / pushCarRepairMenu
//                          StateMachine::getInstance 0x2d44c5 ->pushState<GSCarRentalMenu> 0x305d35 /
//                          <GSWeaponShopMenu> 0x305cd9 / <GSCarRepairMenu> 0x305cf9: RetailWorldKindsMenus (K42)
//   recordShopCarRental / recordShopWeapon  AchievementManager 0x345915 / 0x345925: the session's K13 part
//   scriptMessage          ScriptManager::message 0x33e8c1: `if (+0x3c) Mission::message(id) 0x336345` over the
//                          session's RetailMission and its K30 mission host
//   wantedLevel            WantedLevelManager::getInstance 0x2dba05 +8: the session's WantedLevelManager
//   setupItemSceneNode     Item::setupSceneNode 0x2fc2e5: retailItemSetupSceneNode over the world's
//                          SceneNodeManager (RetailScenePoolManager), s_nodePoolMinimumSize[byte +0x24]
//                          (RetailLevelObjectTables::minimum) and this host's Item::s_billboardFactory
//                          (RetailGameBillboardFactory, one per world)
//   animateItem            Item::animate(true, true, true) 0x2fcb9d: with a first animator and a controller,
//                          setLoop(true) and jumpTo(startTime (+0x10))
//   placeItemBillboard     Item::grabSceneNode 0x2fcc2c..0x2fcca4: billboard setScale(glow getScale), setPosition
//                          (root getPosition + glow getPosition), updateAbsolutePosition(false)
//   showItemBillboard      Item::show 0x2fc56d: the billboard's ISceneNode setVisible(true) (vt+0x50)
//
// OG-246 blocker: CGameFactory constructions (RetailColladaSceneFactory, world_session.h) do not yet run the
// constructScene(true) animator tail, so a CGameFactory scene's empty animator list is not the original's.
// loopCheckpointAnimation and animateItem refuse such a scene explicitly (RetailWorldKindsSession::
// animatorTailPending) instead of taking the original's empty-list branch.
//
// The other-cluster callees are dependencies, never defaults: K20 (the Vehicle of the Player's seat),
// K38 / K42 (setTutorialIds) and K42 (the application StateMachine's shop menus).

#include "retail_level_object_kinds.h"
#include "retail_scene_pool.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

class FileSystemBase;
class RetailCameraManager;
class RetailColladaAnimatorDatabase;
class RetailMenuManager;
class RetailMission;
class RetailMissionHost;
class RetailPlayerObject;
class RetailPlayerShop;
class RetailSpawnSeatVehicles;
class RetailVehicle;
class RetailWorldAchievements;
class RetailWorldSession;
class RetailWorldWantedTutorial;

// K42: StateMachine::getInstance 0x2d44c5 ->pushState<T>, the application state machine's shop menus
// (Shop::trigger 0x305e29's three pushes).
class RetailWorldKindsMenus {
  public:
    virtual ~RetailWorldKindsMenus() = default;
    virtual void pushCarRentalMenu() = 0;  // pushState<GSCarRentalMenu> 0x305d35
    virtual void pushWeaponShopMenu() = 0; // pushState<GSWeaponShopMenu> 0x305cd9
    virtual void pushCarRepairMenu() = 0;  // pushState<GSCarRepairMenu> 0x305cf9
};

// The session owners the K27 callees read (K01 / K02 / K13 / K30 / K32).
class RetailWorldKindsSession {
  public:
    virtual ~RetailWorldKindsSession() = default;
    virtual bool inCinematic() = 0;                  // ScriptManager::isInCinematic 0x33d04d
    virtual bool scriptTutorialsArmed() = 0;         // ScriptManager +0x4e
    virtual RetailMission *mission() = 0;            // ScriptManager +0x3c (NULL before loadMissions)
    virtual RetailMissionHost &missionHost() = 0;    // Mission.cpp's callees (K30)
    virtual std::int32_t wantedLevel() = 0;          // WantedLevelManager::getInstance 0x2dba05 +8
    virtual RetailPlayerObject *player() = 0;        // PlayerTest::s_player (NULL before step 9)
    virtual RetailWorldAchievements &achievements() = 0; // AchievementManager (K13)
    // OG-246: true for a scene whose construction has not run the constructScene(true) animator tail.
    virtual bool animatorTailPending(const RetailActorScene &) = 0;
};

// RetailWorldKindsSession over the production RetailWorldSession, resolved per call (the session builds
// this host before the owners it reads).
class RetailWorldKindsSessionBinding final : public RetailWorldKindsSession {
  public:
    explicit RetailWorldKindsSessionBinding(std::function<RetailWorldSession &()> session)
        : session(std::move(session)) {}
    bool inCinematic() override;
    bool scriptTutorialsArmed() override;
    RetailMission *mission() override;
    RetailMissionHost &missionHost() override;
    std::int32_t wantedLevel() override;
    RetailPlayerObject *player() override;
    RetailWorldAchievements &achievements() override;
    bool animatorTailPending(const RetailActorScene &) override;

  private:
    std::function<RetailWorldSession &()> session;
};

struct RetailWorldKindsOwners {
    RetailWorldKindsSession &session;
    FileSystemBase &files;                  // CResFileManager (CGameBillboardFactory's scenes)
    RetailColladaAnimatorDatabase &animators; // the application DefaultFactory database (billboard tail)
    const RetailLevelObjectTables &tables;  // LevelObject::s_nodePoolMinimumSize (the Items' tables)
    RetailScenePoolManager &pools;          // SceneNodeManager::getInstance (the Items' pools)
    RetailCameraManager &camera;            // CameraManager::getInstance
    RetailMiniMap &minimap;                 // CHudManager +0x88
    RetailMenuManager &menu;                // MenuManager::getInstance
    RetailWorldWantedTutorial &tutorial;    // K38 / K42: MenuManager::setTutorialIds
    RetailSpawnSeatVehicles &seats;         // K20: the Vehicle of the Player's seat
    RetailWorldKindsMenus &menus;           // K42: the StateMachine shop menus
};

class RetailWorldKindsHost final : public RetailLevelObjectKindsHost {
  public:
    explicit RetailWorldKindsHost(RetailWorldKindsOwners owners);
    ~RetailWorldKindsHost() override;
    RetailWorldKindsHost(const RetailWorldKindsHost &) = delete;
    RetailWorldKindsHost &operator=(const RetailWorldKindsHost &) = delete;

    std::array<float, 3> cameraPosition() override;
    RetailMiniMap *minimap() override;
    void loopCheckpointAnimation(RetailActorScene &) override;
    bool tutorialsEnabled() override;
    std::int32_t missionFailureCount() override;
    bool inCinematic() override;
    void setTutorialIds(std::int32_t title, std::int32_t text) override;
    std::int32_t menuDepth() override;
    void menuPopAll() override;
    void menuPushTutorial() override;
    bool playerClosestShopIs(const RetailShopObject &) override;
    std::array<float, 3> playerPosition() override;
    void setClosestShop(RetailShopObject &) override;
    std::uint32_t playerFlags() override;
    bool playerDriving() override;
    bool playerHasVehicle() override;
    std::array<float, 3> vehiclePosition() override;
    std::int32_t vehicleHealth() override;
    std::int32_t vehicleMaxHealth() override;
    std::int32_t vehicleRepairPrice() override;
    bool richAsCroesus() override;
    std::int32_t playerCash() override;
    void setRepairCost(std::int32_t) override;
    void pushCarRentalMenu() override;
    void pushWeaponShopMenu() override;
    void pushCarRepairMenu() override;
    void recordShopCarRental(std::int32_t id) override;
    void recordShopWeapon(std::int32_t id) override;
    void scriptMessage(std::int32_t id) override;
    std::int32_t wantedLevel() override;
    void setupItemSceneNode(RetailItem &, int poolID, RetailActorScene &, int count, void **parameters) override;
    void animateItem(RetailItem &, RetailActorScene &main) override;
    void placeItemBillboard(RetailItem &, RetailActorScene &billboard, const void *glowNode,
                            RetailActorScene &main) override;
    void showItemBillboard(RetailItem &, RetailActorScene &billboard) override;

    // ---- state views
    // Item::s_billboardFactory: the CGameBillboardFactory of every Item glow pool of this world.
    RetailGameBillboardFactory &billboardFactory() { return billboards; }
    // The RetailPlayerShop view PlayerTest +0x140 holds for `shop` (null when none was made).
    const RetailPlayerShop *playerShop(const RetailShopObject &shop) const;

  private:
    class ShopView;
    RetailPlayerObject &player(const char *read);
    RetailVehicle &vehicle(const char *read);
    ShopView &shopView(RetailShopObject &);

    RetailWorldKindsOwners o;
    RetailGameBillboardFactory billboards;
    // One view per live Shop; a view outlives its Shop (the Player may still hold it, as PlayerTest +0x140
    // may still hold a deleted Shop): it refuses every call once the Shop is gone.
    std::vector<std::unique_ptr<ShopView>> views;
    std::unordered_map<const RetailShopObject *, ShopView *> viewOf;
};
