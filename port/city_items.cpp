// OG-490: CityRender's GameObjectManager Items and Character blood puddles (city_items.h, VEHICLE.md "OG-490").
#include "city_items.h"
#include "city_blood_splash.h"

#include "city_combat_draw.h"
#include "retail_blood_splash.h"
#include "retail_actor_deformation.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_billboard.h"
#include "retail_collada_animator.h"
#include "retail_events.h"
#include "retail_game_object_list.h"
#include "retail_level_object.h"
#include "retail_world_resources.h"
#include "retail_timeline.h"
#include "retail_visibility.h"
#include "world_host_gs3d.h"
#include "world_host_kinds.h"
#include "world_host_npc.h"
#include "world_host_npc_combat_binding.h"
#include "world_session.h"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
// A callee no Item, puddle or GS3DStuff Item row of CityRender's path reaches: the object it would touch has no owner
// here (VEHICLE.md "OG-490"). Reaching one is a port error.
[[noreturn]] void unreachable(const std::string& callee)
{
    throw std::logic_error("OG-490: " + callee + " is not reached by CityRender's item world (no owner on this path).");
}

// Item::drop's metatypes (NPC::die 0x2ff01d: the NPC's Weapon metatype, remapped by Item::drop, and 16 Cash):
// retailItemDropMetatype's results for the weapon metatypes of the fight and SpawnPoint NPCs, and the cash.
constexpr std::array<int32_t, 7> droppedItemMetatypes{16, 9, 1, 156, 129, 124, 131};
constexpr char bloodPuddleName[] = "./blood_puddle.bdae"; // GS3DStuff::load step 11 (retail_world_load.cpp)
constexpr char bloodSplashName[] = "./p_blood_00.bdae"; // the same call's second argument
constexpr char collectibleGlowName[] = "./collectible_glow.bdae";
constexpr char badgeGlowName[] = "./badge_glow.bdae";

// Lock::getInstance 0x2fd1cd on CityRender's path: the player's lock never names an Item (Item::pickup and the
// despawn only read and clear it).
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity>& value) override
    {
        if (value) unreachable("Lock::setTarget of an Item (Lock::getInstance 0x2fd1cd)");
    }
    bool targets(const RetailTargetEntity&) override { return false; }
};

struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget& player() override { unreachable("PlayerTest::GetPlayer +264 (the Character target)"); }
    RetailLevelObjectLock& lock() override { return lockOwner; }
    // The dropped Items carry highlight -1 (metatypes.gmap): LevelObject::showHighlight never runs.
    void removeChild(RetailActorScene&, RetailActorScene&) override
    {
        unreachable("LevelObject highlight removeChild (showHighlight)");
    }
};

struct Clock final : RetailScenePoolTimer {
    std::uint32_t now = 0;
    std::uint32_t getRealTime() override { return now; }
};
} // namespace

class CityItemWorld::Impl final : public RetailGameObjectFactory,
                                  public RetailLevelObjectKindsHost,
                                  public RetailGs3dWorld {
  public:
    Impl(CityItemWorld& self, const Owners& source)
        : owner(self), files(source.files), animators(source.animators), gameFactory(source.gameFactory),
          metatypes(source.metatypes), host(source.pickup), bloodOn(source.bloodOn),
          billboards(files, animators),
          manager(RetailGameObjectManagerOwners{tables, metatypes, pools, graph, targets, targets, gameFactory, *this}),
          kinds{manager.world(), gameFactory, globals, *this}
    {
        tables.setup();
        retailCreateMaterialRenderers(renderers);
        // Character::loadBloodObjects 0x2f18b5 (GS3DStuff::load step 11): s_bloodpuddle and s_bloodsplash.
        RetailCharacterGlobals character;
        character.bloodOn = bloodOn;
        retailLoadBloodObjects(bloodPuddleName, bloodSplashName, pools, gameFactory, character, splash.globals);
        owner.puddlePool = character.bloodPuddlePool;
    }

    // GameObjectManager::Clear before SceneNodeManager::tearDown (GS3DStuff::tearDown order): `manager` is declared
    // after `pools`, so every Item is destroyed first.
    ~Impl() override = default;

    // ---- RetailGameObjectFactory: CreateGameObjectFromMetatype's creators. Only Item::drop reaches the manager.
    std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld& world, RetailItemRecord record) override
    {
        if (&world != &manager.world()) unreachable("an Item creator over another GameObjectManager's world");
        auto object = std::make_shared<RetailItem>(kinds); // new Item(15) 0x2fc3e5
        object->load(std::move(record));                  // Item::Load 0x2fc6bd
        return object;
    }
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld&, RetailVehicleRecord) override
    {
        unreachable("new Vehicle(3) (CreateGameObjectFromMetatype of a Car record)");
    }
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld&, RetailWeaponRecord) override
    {
        unreachable("new Weapon(4) (CreateGameObjectFromMetatype of a Weapon record)");
    }
    std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld&, RetailNpcRecord) override
    {
        unreachable("new NPC(5) (CreateGameObjectFromMetatype of an NPC record)");
    }
    std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld&, RetailCheckpointRecord) override
    {
        unreachable("new Checkpoint(6)");
    }
    std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld&, RetailCheckpointRecord) override
    {
        unreachable("new Shop(13)");
    }
    std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld&, RetailSceneCameraRecord) override
    {
        unreachable("new SceneCamera(7)");
    }
    std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld&, RetailMarkerRecord) override
    {
        unreachable("new Transformation(10)");
    }
    std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld&, RetailRocketRecord) override
    {
        unreachable("new Rocket(12)");
    }
    std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld&, RetailPathRecord) override
    {
        unreachable("new Path(14)");
    }
    void createSpawnPoint(RetailLevelObjectWorld&, RetailSpawnPointRecord) override { unreachable("new SpawnPoint(9)"); }

    // ---- RetailLevelObjectKindsHost: the Item rows (the Checkpoint / Shop rows belong to no Item).
    const CityItemFrame& state(const char* callee) const
    {
        if (!frameState) throw std::logic_error(std::string(callee) + " outside CityItemWorld's Item rows.");
        return *frameState;
    }
    static std::array<float, 3> word(const std::optional<std::array<float, 3>>& value, const char* callee)
    {
        if (!value) throw std::logic_error(std::string(callee) + ": the renderer has no such word this update.");
        return *value;
    }
    std::array<float, 3> cameraPosition() override
    {
        return word(state("CameraManager::getCamera").cameraPosition, "Item::Update 0x2fc749 camera vt+0xb0");
    }
    // No Item of this world carries a minimap icon (highlight -1): Item::show / hide never reach the MiniMap.
    RetailMiniMap* minimap() override { unreachable("CHudManager +0x88 MiniMap (an Item with a highlight icon)"); }
    void loopCheckpointAnimation(RetailActorScene&) override { unreachable("Checkpoint::grabSceneNode"); }
    bool tutorialsEnabled() override { unreachable("Checkpoint::enable (ScriptManager +0x4e)"); }
    std::int32_t missionFailureCount() override { unreachable("Checkpoint::enable (Mission::failureCount)"); }
    bool inCinematic() override { unreachable("Checkpoint::enable (ScriptManager::isInCinematic)"); }
    void setTutorialIds(std::int32_t, std::int32_t) override { unreachable("MenuManager::setTutorialIds"); }
    std::int32_t menuDepth() override { unreachable("MenuManager::getDepth"); }
    void menuPopAll() override { unreachable("MenuManager::popAll"); }
    void menuPushTutorial() override { unreachable("MenuManager::push(\"Tutorial\")"); }
    bool playerClosestShopIs(const RetailShopObject&) override { unreachable("Shop::Update"); }
    std::array<float, 3> playerPosition() override
    {
        auto position = word(state("PlayerTest::GetPlayer").playerPosition, "PlayerTest::GetPlayer 0x300dc9 vt+0x30");
        position[2] += owner.playerHeight156;
        return position;
    }
    void setClosestShop(RetailShopObject&) override { unreachable("PlayerTest::setClosestShop"); }
    std::uint32_t playerFlags() override { unreachable("Shop::Update PlayerTest +0xf0"); }
    bool playerDriving() override { unreachable("Shop::Update player vt+0xbc"); }
    bool playerHasVehicle() override { return state("PlayerTest vt+0xbc getVehicle").playerHasVehicle; }
    std::array<float, 3> vehiclePosition() override { unreachable("Shop::Update vehicle GetPosition"); }
    std::int32_t vehicleHealth() override { unreachable("Shop::trigger vehicle health"); }
    std::int32_t vehicleMaxHealth() override { unreachable("Shop::trigger vehicle maximum health"); }
    std::int32_t vehicleRepairPrice() override { unreachable("Shop::trigger vehicle +0xc0"); }
    bool richAsCroesus() override { unreachable("PlayerTest::isRichAsCroesus (Shop::trigger)"); }
    std::int32_t playerCash() override { unreachable("PlayerTest +0x1a4 (Shop::trigger)"); }
    void setRepairCost(std::int32_t) override { unreachable("MenuManager::setRepairCost"); }
    void pushCarRentalMenu() override { unreachable("StateMachine::pushState<GSCarRentalMenu>"); }
    void pushWeaponShopMenu() override { unreachable("StateMachine::pushState<GSWeaponShopMenu>"); }
    void pushCarRepairMenu() override { unreachable("StateMachine::pushState<GSCarRepairMenu>"); }
    void recordShopCarRental(std::int32_t) override { unreachable("AchievementManager::recordShopCarRental"); }
    void recordShopWeapon(std::int32_t) override { unreachable("AchievementManager::recordShopWeapon"); }
    void scriptMessage(std::int32_t) override { unreachable("ScriptManager::message (Shop::trigger)"); }
    std::int32_t wantedLevel() override { return state("WantedLevelManager +8").wantedLevel; }
    void setupItemSceneNode(RetailItem& item, int, RetailActorScene& scene, int count, void** parameters) override
    {
        // Item::setupSceneNode 0x2fc2e5: s_nodePoolMinimumSize[byte +0x24] (0x2fc312) and Item::s_billboardFactory.
        retailItemSetupSceneNode(scene, tables.minimum[item.cachedMetatype()], pools, billboards, count, parameters);
    }
    void animateItem(RetailItem&, RetailActorScene& main) override { retailItemAnimate(main); }
    void placeItemBillboard(RetailItem&, RetailActorScene& billboard, const void* glowNode,
                            RetailActorScene& main) override
    {
        retailItemPlaceBillboard(billboard, glowNode, main);
    }
    void showItemBillboard(RetailItem&, RetailActorScene& billboard) override
    {
        retailItemShowBillboard(billboards, billboard);
    }
    RetailItemPickupHost& itemPickup() override { return host; }

    // ---- RetailGs3dWorld: GS3DStuff::checkForDespawn and checkPickableProximity over an Item.
    static RetailLevelObject& level(RetailGs3dObject object, const char* callee)
    {
        auto* found = dynamic_cast<RetailLevelObject*>(object);
        if (!found) throw std::logic_error(std::string(callee) + ": a NULL or non-LevelObject object (the original "
                                           "dereferences it).");
        return *found;
    }
    std::uint32_t flags4(RetailGs3dObject object) override { return level(object, "LevelObject +4").flags(); }
    std::int32_t category(RetailGs3dObject object) override
    {
        return tables.category[level(object, "LevelObject::s_type[+0x24]").cachedMetatype()];
    }
    bool isDead(RetailGs3dObject object) override { return level(object, "LevelObject vt+0x54").isDead(); }
    RetailGs3dPoint position(RetailGs3dObject object) override
    {
        const auto p = level(object, "LevelObject vt+0x30 GetPosition").getPosition();
        return {p[0], p[1], p[2]};
    }
    std::int32_t npcState428(RetailGs3dObject) override { unreachable("NPC +428 (an Item world object is no NPC)"); }
    std::uint32_t npcFlags356(RetailGs3dObject) override { unreachable("NPC +356"); }
    std::int32_t vehicleKind240(RetailGs3dObject) override { unreachable("Vehicle +240"); }
    std::uint32_t vehicleFlags344(RetailGs3dObject) override { unreachable("Vehicle +344"); }
    std::int32_t vehicleRadius928(RetailGs3dObject) override { unreachable("Vehicle +928"); }
    bool getPlayer() override { return true; } // PlayerTest::s_player: CityPlayback's player exists in the gameplay
    bool playerFieldIs(PlayerField, RetailGs3dObject) override { unreachable("PlayerTest +368 / +312 / +316"); }
    void setPlayerNearVehicle(RetailGs3dObject) override { unreachable("PlayerTest +312 store"); }
    RetailGs3dObject playerMoveToTarget() override { unreachable("PlayerTest +368"); }
    std::uint32_t playerFlags240() override { return state("PlayerTest +240").playerFlags240; }
    RetailGs3dPoint playerVehiclePosition() override
    {
        const auto p = word(state("PlayerTest::getVehicle").playerVehiclePosition, "PlayerTest::getVehicle 0x301231 vt+0x30");
        return {p[0], p[1], p[2]};
    }
    RetailGs3dPoint outerCenterCivilian() override
    {
        const auto p = word(state("SpawnPoint::s_outterCenterCiv").outerCenterCivilian,
                            "GS3DStuff::checkForDespawn 0x2dd0c1 SpawnPoint::s_outterCenterCiv");
        return {p[0], p[1], p[2]};
    }
    RetailGs3dPoint outerCenterCar() override { unreachable("SpawnPoint::s_outterCenterCar (an Item is no car)"); }
    RetailGs3dObject despawn(RetailGs3dObject object) override
    {
        // GS3DStuff::gom->despawn 0x316579 (retailGameObjectDespawn): an Item (s_type 15) is unnamed, so OnDespawn and
        // RemoveAndDestroy 0x315f05. The despawn raises no EvNPCDespawn (s_type 5 / 3 only) and releases no SpawnPoint
        // object.
        ++owner.despawnCount;
        unboundWeapons.erase(dynamic_cast<const RetailItem*>(object));
        return retailGameObjectDespawn(level(object, "GameObjectManager::despawn 0x316579"),
                                       RetailDespawnOwners{targets.lockOwner, events, tables, manager.lists(), nullptr});
    }
    std::size_t vehicleCount() override { return 0; } // the Item world holds no Vehicle
    RetailGs3dObject vehicle(std::size_t) override { unreachable("GS3DStuff::update's eligible vehicle vector"); }
    std::size_t pickableCount() override { return pickables.size(); }
    RetailGs3dObject pickable(std::size_t index) override
    {
        // The original vector holds raw Item pointers; one destroyed by an earlier pickup of this frame dangles.
        auto live = pickables.at(index).lock();
        if (!live) unreachable("GS3DStuff::checkPickableProximity 0x2dec60: a pickable destroyed earlier this frame");
        return live.get();
    }
    bool isDoorClear(RetailGs3dObject, bool) override { unreachable("Vehicle::isDoorClear"); }
    bool hudIsNearShop() override { unreachable("CHudManager::isNearShop"); }
    void hudNearCar() override { unreachable("CHudManager::nearCar"); }
    void hudNotNearCar() override { unreachable("CHudManager::notNearCar"); }
    bool isInCinematic() override { unreachable("ScriptManager::isInCinematic (checkVehicleProximity)"); }
    void pickup(RetailGs3dObject object) override
    {
        auto* item = dynamic_cast<RetailItem*>(object);
        if (!item) throw std::logic_error("GS3DStuff::checkPickableProximity 0x2dece0: an s_type 15 pickable that is "
                                          "not an Item.");
        const std::weak_ptr<RetailLevelObject> alive = item->weak_from_this();
        const auto type = static_cast<std::uint32_t>(item->itemType());
        if (type >= 4 && type <= 9 && !state("Application +0x50 WeaponManager").weaponManagerBound) {
            // OG-490 open item: Item::add's addWeapon 0x2fc941 / addAmmo 0x2fc909 need the Player's WeaponManager.
            if (unboundWeapons.insert(item).second) ++owner.unboundWeaponCounts[item->itemType()];
            return;
        }
        retailItemPickup(*item); // Item::pickup 0x2fcff9
        // Item::lock 0x2fc67d of a dropped Item (+4 0x100) destroys it; a placed one is locked (+96 = 0).
        if (alive.expired() || !item->unlocked()) {
            ++owner.pickupCount;
            if (type >= 4 && type <= 9) ++owner.weaponPickupCount; // OG-493
        }
    }

    // ---- GS3DStuff::update's Item rows
    void updateObjects(int32_t elapsed, uint32_t timeMs)
    {
        clock.now = timeMs;
        // 0x2e080c..0x2e0824: GetFirst(1); vt+0x6c Update(elapsed); +0xc next read after the call (an Item that
        // Item::show moved to the tail of list 0 ends the loop there).
        for (auto* object = manager.lists().first(1); object; object = object->next()) object->update(elapsed);
        pickables.clear(); // 0x2e085c..0x2e0868
        // 0x2e0872..0x2e089a, 0x2e0b18..0x2e0b8e: the list-0 pass (RetailGS3DStuff::update's).
        auto* object = manager.lists().first(0);
        while (object) {
            auto* kept = retailGs3dCheckForDespawn(*this, object);
            while (kept && kept != object) {
                object = kept;
                kept = retailGs3dCheckForDespawn(*this, object);
            }
            if (!kept) break;
            auto* next = object->next(); // 0x2e0b18: +0xc read before the object's calls
            auto& levelObject = level(object, "GS3DStuff::update 0x2e0b20");
            auto* scene = levelObject.sceneNode();
            if (scene && scene->root().visible()) {
                if (category(object) == 3) unreachable("GS3DStuff::update 0x2e0b38: an s_type 3 object in the Item world");
                object->update(elapsed); // 0x2e0b44 vt+0x6c
                if (levelObject.flags() & 8u) pickables.push_back(levelObject.weak_from_this()); // 0x2e0b48
            }
            object = next;
        }
    }

    // ---- the puddles
    struct Puddle {
        RetailSceneMatrix local = retailSceneIdentity; // its relative transformation under the Character's root
        bool attached = false;                         // the Character's addChild edge (removeChild clears it)
        std::uint64_t placedFrame = 0;
    };
    RetailActorScene& puddleScene(void* puddle, const char* callee)
    {
        if (!puddle) throw std::logic_error(std::string(callee) + ": the Character's blood puddle is NULL.");
        auto* scene = static_cast<RetailActorScene*>(puddle);
        if (!puddles.count(scene)) throw std::logic_error(std::string(callee) + ": not a puddle this world grabbed.");
        return *scene;
    }

    void showBloodPuddle(void*& word)
    {
        if (!bloodOn) return; // b_isBloodOn false: no puddle part (the shadow part is the caller's)
        auto* scene = static_cast<RetailActorScene*>(word);
        if (!scene) {
            scene = pools.grab(owner.puddlePool, nullptr, 0, nullptr); // SceneNodeManager::grab(s_bloodpuddle, 0, 0, 0)
            if (!scene) throw std::logic_error("Character::showBloodPuddle: SetMaterialFlag of the NULL grabbed puddle.");
            word = scene;
        }
        auto& root = scene->root();
        setRetailActorMaterialFlag(root, 2, true);
        setRetailActorMaterialFlag(root, 4, true);
        setRetailActorMaterialFlag(root, 16, true);
        root.setVisible(true);
        if (root.animatorCount() == 0)
            throw std::logic_error("Character::showBloodPuddle: *getAnimators().begin() of the pooled puddle scene's "
                                   "empty animator list.");
        auto* timeline = retailFirstAnimatorTimeline(root);
        if (!timeline)
            throw std::logic_error("Character::showBloodPuddle: getTimelineCtrl() of a detached animator, setLoop(false).");
        timeline->setLoop(false);
        root.setPosition({0, 0, -13}); // 0x2f2d40..0x2f2d54 vt+0xb4 (0, 0, 0xc1500000)
        auto& puddle = puddles[scene];
        puddle.local = root.relative();
        puddle.attached = true; // 0x2f2d1c sceneNode->addChild(bloodPuddle)
        puddle.placedFrame = 0;
    }

    void removeBloodPuddle(void*& word)
    {
        if (!bloodOn || !word) return;
        auto& scene = puddleScene(word, "Character::removeBloodPuddle 0x2f172d");
        scene.root().setVisible(false);  // vt+0x50 setVisible(false)
        puddles[&scene].attached = false; // ISceneNode::removeChild vt+0x70 (not returned to its pool)
        word = nullptr;
    }

    void placeBloodPuddle(void* word, const CityBloodPuddlePlacement& placement)
    {
        auto& scene = puddleScene(word, "CityItemWorld::placeBloodPuddle");
        auto& puddle = puddles[&scene];
        if (!puddle.attached) throw std::logic_error("OG-490: a removed blood puddle placed again.");
        auto& root = scene.root();
        // The Character's scene root is the puddle's parent (the addChild edge): its absolute transformation is the
        // parent's times its relative one.
        root.setRelativeTransformation(retailSceneMultiply(placement.characterRoot, puddle.local));
        root.updateAbsolutePosition(true);
        if (placement.fadeAlpha) {
            // NPC::Update 0x3007f4: GS3DStuff::SetMaterialType(sceneNode, 25) 0x2dc0a5 and SetAlpha(sceneNode, alpha, 0)
            // 0x2df34d recurse into every child of the Character's node, the puddle included.
            setRetailActorMaterialType(root, 25);
            setRetailActorAlpha(root, *placement.fadeAlpha, 0);
        }
        puddle.placedFrame = frame;
    }

    // ---- OG-668: the splash (the session's: RetailWorldCharacterCombat, world_host_npc_combat.cpp)
    struct Splash final : CityBloodSplash {
        explicit Splash(Impl& world) : d(world) {}
        RetailActorScene& scene(void* node, const char* call)
        {
            if (!node || node != globals.bloodSplash)
                throw std::logic_error(std::string("OG-668: ") + call + " of a node that is not Character::m_bloodSplash.");
            return *static_cast<RetailActorScene*>(node);
        }
        void* grab(std::int32_t pool) override { return d.pools.grab(pool, nullptr, 0, nullptr); }
        void setMaterialFlag(void* node, std::uint32_t flag, bool value) override
        {
            setRetailActorMaterialFlag(scene(node, "GS3DStuff::SetMaterialFlag").root(), flag, value);
        }
        void addToRoot(void* node) override
        {
            d.graph.addChild(d.graph.retain(scene(node, "getRootSceneNode()->addChild").root()));
        }
        void setVisible(void* node, bool visible) override { scene(node, "setVisible").root().setVisible(visible); }
        void setPosition(void* node, const std::array<float, 3>& position) override
        {
            scene(node, "setPosition").root().setPosition(position);
        }
        void updateAbsolutePosition(void* node, bool recursive) override
        {
            scene(node, "updateAbsolutePosition").root().updateAbsolutePosition(recursive);
        }
        bool restartTimeline(void* node) override
        {
            return retailRestartBloodSplashTimeline(scene(node, "getAnimators").root());
        }
        Impl& d;
    };

    // retailActorSceneDrawList of one scene. OG-490 open item: CityRender's actor pass has no driver dynamic lights
    // (CLightSceneNode::OnRegisterSceneNode 0x259335's ESNRP_LIGHT registration and render 0x2596e1's addDynamicLight
    // are not ported), so a light node of the scene (blood_puddle.bdae's "ambient-environment-light") is left out of
    // the registration walk and counted (lightsNotRegistered); the drawn surfaces are the original's.
    void appendScene(RetailActorDrawList& list, RetailActorScene& scene)
    {
        std::vector<const RetailActorSceneNode*> lights;
        const auto deformation = scene.deformation();
        cityAppendActorDrawList(list, retailActorSceneDrawListWithoutLights(scene, deformation.get(), renderers, lights));
        owner.lightsNotRegistered += lights.size();
    }

    // OG-668: the splash scene (a particle system) through the active camera's ETS_VIEW matrix; CameraManager's up vector
    // is always (0, 0, 1), RetailVisibilityCamera's default.
    void appendSplash(RetailActorDrawList& list, RetailActorScene& scene, const std::array<float, 3>& eye,
                      const std::array<float, 3>& target)
    {
        RetailVisibilityCamera camera;
        camera.position = eye;
        camera.target = target;
        const auto deformation = scene.deformation();
        cityAppendActorDrawList(list, retailActorSceneDrawList(scene, deformation.get(), renderers,
                                                               retailVisibilityFrustum(camera).view));
    }

    // ---- the frame's OnAnimate and draw
    bool glowPool(std::size_t index) const
    {
        const auto& name = pools.pool(index).name();
        return name == collectibleGlowName || name == badgeGlowName;
    }

    RetailActorDrawList drawList(uint32_t timeMs, const std::array<float, 3>& eye, const std::array<float, 3>& target)
    {
        clock.now = timeMs;
        RetailActorDrawList list;
        for (std::size_t p = 0; p < pools.poolCount(); ++p) {
            const auto& pool = pools.pool(p);
            const bool glow = glowPool(p);
            const bool puddlePool = static_cast<int>(p) == owner.puddlePool;
            for (std::size_t n = 0; n < pool.size(); ++n) {
                const auto& node = pool.node(n);
                if (node.free()) continue;
                auto& scene = node.scene();
                auto& root = scene.root();
                if (puddlePool) {
                    const auto found = puddles.find(&scene);
                    // A puddle whose Character CityRender did not place this frame (no root matrix) is not drawn.
                    if (found == puddles.end() || !found->second.attached || found->second.placedFrame != frame) continue;
                }
                if (!root.visible()) continue;
                if (glow) {
                    // CustomBillboardSceneNode::OnAnimate 0x2f800d of the CGameBillboardFactory root: the camera-facing
                    // rotation (no parent: Item::grabSceneNode places it), then CRootSceneNode::OnAnimate.
                    auto& state = billboards.billboard(scene);
                    state.setVisible(root.visible());
                    RetailCustomBillboard::AnimateInput input;
                    input.time = timeMs;
                    input.cameraPosition = eye;
                    input.cameraTarget = target;
                    const auto result = state.onAnimate(input);
                    if (result.ran) {
                        if (result.position)
                            throw std::logic_error("CustomBillboardSceneNode::OnAnimate 0x2f800d: an Item glow with a parent.");
                        root.setRotation(result.rotation);
                        root.onAnimate(result.rootAnimateTime);
                    }
                } else {
                    root.onAnimate(timeMs); // ISceneNode::OnAnimate: the model / puddle timeline, absolute positions
                }
                if (static_cast<int>(p) == splash.globals.bloodSplashPool) appendSplash(list, scene, eye, target);
                else appendScene(list, scene);
            }
        }
        ++frame;
        return list;
    }

    std::vector<CitySurface> reservationSurfaces()
    {
        RetailActorDrawList list;
        const auto append = [&](const std::shared_ptr<RetailActorScene>& scene) {
            if (!scene) return;
            scene->root().setVisible(true);
            scene->root().updateAbsolutePosition(true);
            const auto counted = owner.lightsNotRegistered;
            appendScene(list, *scene);
            owner.lightsNotRegistered = counted; // a reservation is no frame's draw
        };
        for (const auto metatype : droppedItemMetatypes) {
            if (static_cast<std::size_t>(metatype) >= metatypes.records.size()) continue;
            const auto basic = readCityGameObjectBasic(metatypes.records[static_cast<std::size_t>(metatype)]);
            if (basic.model.empty()) continue;
            append(basic.node.empty() ? gameFactory.constructScene(basic.model)
                                      : gameFactory.constructNode(basic.model, basic.node));
        }
        append(billboards.constructScene(collectibleGlowName));
        if (bloodOn) append(gameFactory.constructScene(bloodPuddleName));
        if (bloodOn) {
            // A scene without particles has no surface: one quad of each particle system's material stands for them.
            const auto scene = gameFactory.constructScene(bloodSplashName);
            for (const auto* node : scene->particleSystems())
                retailActorDrawListParticles(list, renderers, *node, std::vector<RetailParticleVertex>(4),
                                             {0, 1, 2, 0, 2, 3}, *node->materialOwner(0));
        }
        std::vector<CitySurface> surfaces;
        for (auto& surface : list.surfaces) surfaces.push_back(std::move(surface));
        return surfaces;
    }

    CityItemWorld& owner;
    FileSystemBase& files;
    RetailColladaAnimatorDatabase& animators;
    RetailColladaSceneFactory& gameFactory;
    CityMetatypeCatalog metatypes;
    RetailItemPickupHost& host;
    const CityItemFrame* frameState = nullptr; // the CityItemFrame of the running updateObjects / checkPickableProximity
    bool bloodOn;
    RetailLevelObjectTables tables;
    RetailActorGraph graph;
    Clock clock;
    RetailScenePoolManager pools{graph, clock};
    RetailGameBillboardFactory billboards;
    Targets targets;
    RetailEventManager events;
    RetailLevelObjectKindsGlobals globals;
    RetailGameObjectManager manager;
    RetailLevelObjectKindsWorld kinds;
    RetailMaterialRendererRegistry renderers;
    std::vector<std::weak_ptr<RetailLevelObject>> pickables;
    std::map<const RetailActorScene*, Puddle> puddles;
    Splash splash{*this};
    std::set<const RetailItem*> unboundWeapons; // weapon Items whose pickup was counted (unboundWeaponPickups)
    std::uint64_t frame = 1;
};

CityItemWorld::CityItemWorld(Owners owners)
    : source(std::make_unique<Owners>(std::move(owners))), d(std::make_unique<Impl>(*this, *source))
{
}
CityItemWorld::~CityItemWorld() = default;

void CityItemWorld::dropItem(int32_t metatype, const std::array<float, 3>& position, int32_t amount)
{
    auto& item = retailItemDrop(d->manager.lists(), metatype, position, amount);
    lastDropRecord = DropRecord{metatype, item.cachedMetatype(), item.itemType(), item.amount(), position};
}
void CityItemWorld::showBloodPuddle(void*& puddle) { d->showBloodPuddle(puddle); }
std::size_t CityItemWorld::bloodPuddlesHeld()
{
    if (puddlePool < 0) return 0;
    const auto& pool = d->pools.pool(static_cast<std::size_t>(puddlePool));
    std::size_t held = 0;
    for (std::size_t n = 0; n < pool.size(); ++n) held += !pool.node(n).free();
    return held;
}
void CityItemWorld::removeBloodPuddle(void*& puddle) { d->removeBloodPuddle(puddle); }
CityBloodSplash* CityItemWorld::bloodSplash() { return &d->splash; }
namespace {
struct FrameScope {
    const CityItemFrame*& slot;
    FrameScope(const CityItemFrame*& s, const CityItemFrame& frame) : slot(s) { slot = &frame; }
    ~FrameScope() { slot = nullptr; }
};
} // namespace

void CityItemWorld::updateObjects(int32_t elapsedMs, uint32_t timeMs, const CityItemFrame& frame)
{
    FrameScope scope(d->frameState, frame);
    d->updateObjects(elapsedMs, timeMs);
}
void CityItemWorld::checkPickableProximity(const CityItemFrame& frame)
{
    FrameScope scope(d->frameState, frame);
    retailGs3dCheckPickableProximity(*d);
}
void CityItemWorld::clearLevel()
{
    // GS3DStuff::tearDown: GameObjectManager::Clear (every Item) and SceneNodeManager::tearDown (every pool, the Item
    // glows ~Item never returned and the puddles Character::removeBloodPuddle never returned included), then the
    // load's Character::loadBloodObjects: a new world over the same owners.
    d.reset();
    puddlePool = -1;
    d = std::make_unique<Impl>(*this, *source);
}
void CityItemWorld::placeBloodPuddle(void* puddle, const CityBloodPuddlePlacement& placement)
{
    d->placeBloodPuddle(puddle, placement);
}
RetailActorDrawList CityItemWorld::drawList(uint32_t timeMs, const std::array<float, 3>& cameraEye,
                                            const std::array<float, 3>& cameraTarget)
{
    return d->drawList(timeMs, cameraEye, cameraTarget);
}
std::vector<CitySurface> CityItemWorld::reservationSurfaces() { return d->reservationSurfaces(); }
RetailGameObjectManager& CityItemWorld::manager() { return d->manager; }
RetailItem* CityItemWorld::firstItem(int32_t list)
{
    return dynamic_cast<RetailItem*>(d->manager.lists().first(list));
}
std::vector<CitySpawnNeighbor> CityItemWorld::listZeroNeighbors()
{
    std::vector<CitySpawnNeighbor> objects;
    for (auto* object = d->manager.lists().first(0); object; object = object->next()) {
        auto& level = Impl::level(object, "SpawnPoint::hasCloseNeighbors 0x306d2d");
        const auto p = level.getPosition();
        objects.push_back({{p[0], p[1], p[2]}, d->tables.category[level.cachedMetatype()], level.flags()});
    }
    return objects;
}
std::size_t CityItemWorld::itemCount()
{
    std::size_t count = 0;
    for (const int32_t list : {0, 1, 2})
        for (auto* object = d->manager.lists().first(list); object; object = object->next()) ++count;
    return count;
}
const RetailMaterialRendererRegistry& CityItemWorld::registry() const { return d->renderers; }

// ================================================================ OG-493: CityPlayerWeapons
namespace {
[[noreturn]] void weaponUnreachable(const std::string& callee)
{
    throw std::logic_error("OG-493: " + callee + " is not reached by CityRender's WeaponManager (no owner on this path).");
}
} // namespace

class CityPlayerWeapons::Impl final : private RetailWeaponHost,
                                      private RetailWeaponObjects,
                                      private RetailWeaponManagerHost {
  public:
    Impl(CityPlayerWeapons& owner, Owners source)
        : metatypes(source.metatypes), player(source.player), hud(source.hud), achievements(source.achievements),
          ammo(owner.context), weapons(ammo, *this, *this, *this)
    {
    }

    // The Weapon game object of CityRender: its LevelObject words (+16 scene node: Weapon::Load's model is not built;
    // +4: the record's objectFields[0], LevelObject::Load) and its Weapon state.
    // OG-497: +16 is an identity (`gunScene`) for a gun or projectile Weapon, so the scene calls the original makes on a
    // gun's model (WeaponManager::setWeapon 0x331821's addChild under a hand and its setVisible pair, Weapon::show
    // 0x3303d1 from PlayerTest::switchWeapon 0x3016b5) run on CityPlayerWeapons' hand / gun scene record (Impl below)
    // instead of dereferencing NULL. CityRender still draws the current gun from the Player's hand nodes (CityArmedHand).
    // Fists keep a NULL +16 (the original's Fists model has none: setWeapon's `primary || type == 0` test).
    struct Weapon final : RetailWeaponSelf {
        Weapon(uint32_t metatype, const CityWeaponMetatype& record, RetailWeaponHost& scene, RetailWeaponObjects& objects)
            : metatype(metatype), record(record), state(*this, scene, objects)
        {
        }
        RetailWeaponNode sceneNode() override { return record.weaponType == 0 ? nullptr : &gunScene; }
        char gunScene = 0; // OG-497: the gun model's identity (LevelObject +16)
        // OG-504: a double gun's second gun identity (Weapon::Load 0x330665's constructScene, Weapon +0x6c),
        // which Weapon::show / hide 0x3303d1 (PlayerTest::switchWeapon's show) and setWeapon's left hand take.
        char secondGun = 0;
        std::uint32_t flags4() override { return static_cast<std::uint32_t>(record.object.objectFields[0]); }
        RetailLevelObject* levelObject() override { return nullptr; }
        uint32_t metatype; // LevelObject::GetMetatype 0x316a51 (the CreateGameObjectFromMetatype argument)
        const CityWeaponMetatype& record;
        RetailWeaponState state;
    };

    // ---- RetailWeaponObjects
    // GameObjectManager::CreateGameObjectFromMetatype 0x315969 of a weapon metatype: new Weapon(4) 0x330549 (locked),
    // Weapon::Load 0x330665's scalar copy (clip = clipSize, flags bits 0 / 2).
    RetailWeaponState* createWeapon(std::int32_t metatype) override
    {
        const auto found = metatypes.find(static_cast<uint32_t>(metatype));
        if (found == metatypes.end())
            throw std::runtime_error("OG-493: WeaponManager::init 0x3312cd: metatypes.gmap has no weapon metatype " +
                                     std::to_string(metatype) + ".");
        RetailWeaponHost& scene = *this;
        RetailWeaponObjects& owner = *this;
        auto weapon = std::make_unique<Weapon>(found->first, found->second, scene, owner);
        weapon->state.loadScalars(found->second);
        if (weapon->state.isDouble()) weapon->state.nodes().second = &weapon->secondGun; // OG-504
        auto* state = &weapon->state;
        objects.push_back(std::move(weapon));
        return state;
    }
    RetailLevelObject* createRocket() override
    {
        weaponUnreachable("Weapon::reloadRocket 0x330581's CreateGameObjectFromMetatype(126) (a Rocket)");
    }
    void addGameObjectOfType(RetailLevelObject*) override
    {
        weaponUnreachable("GameObjectManager::AddGameObjectOfType of a Weapon (WeaponManager::createWeapon 0x33172d)");
    }
    // WeaponManager::clean 0x3311e9's `delete weapon` (vt+0x10): ~Weapon 0x3304f1 releases no scene here. OG-497: its
    // gun scene identity leaves the hand / visibility record with it (the model is deleted with the Weapon).
    void destroyWeapon(RetailWeaponState& state) override
    {
        const auto found = std::find_if(objects.begin(), objects.end(),
                                        [&](const std::unique_ptr<Weapon>& weapon) { return &weapon->state == &state; });
        if (found == objects.end()) throw std::logic_error("OG-493: WeaponManager::clean of a Weapon it does not own.");
        if (const auto node = (*found)->sceneNode()) {
            for (auto& [hand, children] : handChildren) children.erase(node);
            visibleNodes.erase(node);
        }
        objects.erase(found);
    }

    // ---- RetailWeaponManagerHost
    // RetailWeaponHost::toggleWeaponSelector (Weapon::unlock) and RetailWeaponManagerHost's: the one CHudManager call.
    void toggleWeaponSelector(bool show) override { player.toggleWeaponSelector(show); }
    std::uint32_t playerFlags240() override { return player.playerFlags240(); }
    bool playerVehicle() override { return player.playerVehicle(); }
    std::int32_t playerContextArmor(std::int32_t context) override { return player.playerContextArmor(context); }
    // The Player Character's +16 scene node: CityRender draws the Player from its own skeleton, so the node is an
    // identity whose getSceneNodeFromUID gives the hand identities (sceneNodeFromUid below).
    RetailWeaponNode playerSceneNode() override { return &playerNode; }
    RetailWeaponNode characterSceneNode(const void* character) override
    {
        if (character != &playerNode) throw std::logic_error("OG-493: WeaponManager::setPlayer was not given the Player.");
        return &playerNode;
    }

    // ---- RetailWeaponHost
    // OG-496: the shot's callees (Weapon::isReady / shoot / reload) go to the host CityPlayback bound for the call.
    RetailWeaponHost& scene(const char* callee)
    {
        if (!bound) weaponUnreachable(callee);
        return *bound;
    }
    std::uint32_t realTime() override { return scene("the device timer (Weapon::shoot / isReady)").realTime(); }
    void playSound(std::int32_t id) override { scene("SoundManager::playEx (a Weapon sound)").playSound(id); }
    void recordWeapon(std::int32_t type, bool locked) override
    {
        if (achievements) achievements->recordWeapon(type, locked);
    }
    void launchRocket(RetailLevelObject*, const RetailWeaponPoint&) override { weaponUnreachable("Rocket::launch 0x330015"); }
    void playBulletTrace(const RetailWeaponPoint& start, const RetailWeaponPoint& target, bool flag,
                         const RetailWeaponPoint& impact) override
    {
        scene("BulletManager::PlayBulletTrace 0x2f083d").playBulletTrace(start, target, flag, impact);
    }
    RetailWeaponPoint muzzleOrigin(RetailWeaponNode muzzle) override
    {
        return scene("the muzzle's getAbsolutePosition").muzzleOrigin(muzzle);
    }
    void setPhotoTaken() override { weaponUnreachable("Weapon::photo"); }
    // WeaponManager::setWeapon 0x331821 / swapWeapon 0x3318e5 on the hand nodes. OG-497: a gun's +16 identity (Weapon
    // above) is recorded under its hand (ISceneNode::addChild 0x273479: a NULL child or the node itself is ignored, a
    // child moves from its old parent; removeAll empties the hand) with the setVisible flags of the hands and gun scenes
    // (setWeapon's pair, Weapon::show 0x3303d1). OG-496: any other node is a muzzle identity CityPlayback gave the Weapon
    // for the call (Weapon::shoot's drawMuzzleFlash): it goes to the bound scene.
    bool sceneOwned(RetailWeaponNode node) const
    {
        if (node == &rightHand || node == &leftHand) return true;
        return std::any_of(objects.begin(), objects.end(),
                           [&](const std::unique_ptr<Weapon>& weapon) {
                               return node == weapon->state.self().sceneNode() || node == &weapon->secondGun;
                           });
    }
    void setVisible(RetailWeaponNode node, bool visible) override
    {
        if (node && sceneOwned(node)) {
            visibleNodes[node] = visible;
            return;
        }
        scene("ISceneNode::setVisible of a gun scene").setVisible(node, visible);
    }
    void addChild(RetailWeaponNode parent, RetailWeaponNode child) override
    {
        if (parent != &rightHand && parent != &leftHand)
            throw std::logic_error("OG-497: ISceneNode::addChild under a node that is not a Player hand.");
        if (!child || child == parent) return; // ISceneNode::addChild's `child && child != this`
        if (!sceneOwned(child)) throw std::logic_error("OG-497: ISceneNode::addChild of a node that is not a gun scene.");
        for (auto& [hand, children] : handChildren) children.erase(child); // child->remove()
        handChildren[parent].insert(child);
    }
    void removeAll(RetailWeaponNode node) override
    {
        if (node != &rightHand && node != &leftHand)
            throw std::logic_error("OG-493: ISceneNode::removeAll of a node that is not a Player hand.");
        handChildren[node].clear();
    }
    void remove(RetailWeaponNode) override { weaponUnreachable("ISceneNode::remove (a muzzle flash)"); }
    void updateAbsolutePosition(RetailWeaponNode, bool) override { weaponUnreachable("ISceneNode::updateAbsolutePosition"); }
    void drop(RetailWeaponNode) override { weaponUnreachable("IReferenceCounted::drop of a Weapon scene"); }
    // getSceneNodeFromUID 0x273021 under the Player: its weapon hand nodes (WeaponManager.cpp's two uids).
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode parent, std::string_view uid) override
    {
        if (parent != &playerNode) weaponUnreachable("getSceneNodeFromUID under a node that is not the Player");
        if (uid == "r_h_weapon-node") return &rightHand;
        if (uid == "l_h_weapon-node") return &leftHand;
        weaponUnreachable("getSceneNodeFromUID(" + std::string(uid) + ") under the Player");
    }
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode) override { weaponUnreachable("getAnimators"); }
    void setLoop(RetailWeaponTimeline timeline, bool loop) override
    {
        scene("ITimelineController::setLoop").setLoop(timeline, loop);
    }
    void jumpToStart(RetailWeaponTimeline timeline) override { scene("ITimelineController::jumpTo").jumpToStart(timeline); }
    void jumpToEnd(RetailWeaponTimeline) override { weaponUnreachable("ITimelineController::jumpTo"); }
    void setFlashCallback(RetailWeaponTimeline timeline, RetailWeaponNode node) override
    {
        scene("the flash callback").setFlashCallback(timeline, node);
    }
    RetailWeaponNode constructFlash(const std::string&) override { weaponUnreachable("the muzzle flash constructScene"); }
    RetailWeaponNode constructSecondary(const std::string&) override { weaponUnreachable("the second gun constructScene"); }
    void setMaterialFlag(RetailWeaponNode, std::uint32_t, bool) override { weaponUnreachable("GS3DStuff::SetMaterialFlag"); }
    void addToRoot(RetailWeaponNode) override { weaponUnreachable("the scene root's addChild"); }

    const std::map<uint32_t, CityWeaponMetatype>& metatypes;
    RetailWeaponManagerHost& player;
    RetailWeaponHud& hud;
    std::optional<RetailAchievementState>& achievements;
    std::vector<std::unique_ptr<Weapon>> objects; // the GameObjectManager's Weapons (before `weapons`: clean reaches them)
    char playerNode = 0, rightHand = 0, leftHand = 0; // the Player's scene identities
    // OG-497: the hands' children (ISceneNode::addChild / removeAll) and the setVisible flags of the hands and gun scenes.
    std::map<RetailWeaponNode, std::set<RetailWeaponNode>> handChildren;
    std::map<RetailWeaponNode, bool> visibleNodes;
    RetailWeaponAmmo ammo;
    RetailWeaponManager weapons;
    bool loaded = false;
    RetailWeaponHost* bound = nullptr; // OG-496: CityPlayerArmory::bindWeaponScene
};

CityPlayerWeapons::CityPlayerWeapons(Owners owners) : d(std::make_unique<Impl>(*this, owners))
{
}
CityPlayerWeapons::~CityPlayerWeapons() = default;

void CityPlayerWeapons::load()
{
    if (d->loaded) throw std::logic_error("OG-493: GS3DStuff::load step 9 twice without WeaponManager::clean.");
    d->weapons.init();                // 0x3312cd
    d->weapons.setPlayer(&d->playerNode); // 0x331141
    d->loaded = true;
}
void CityPlayerWeapons::reload()
{
    d->weapons.clean(); // 0x3311e9
    d->loaded = false;
    load();
}
bool CityPlayerWeapons::loaded() const { return d->loaded; }
std::size_t CityPlayerWeapons::weaponObjects() const { return d->objects.size(); }
RetailWeaponManager& CityPlayerWeapons::manager()
{
    if (!d->loaded) throw std::logic_error("OG-493: Application +0x50 WeaponManager read before GS3DStuff::load step 9.");
    return d->weapons;
}
void CityPlayerWeapons::hudSwitchWeapon(std::int32_t id)
{
    retailHudSwitchWeapon(manager(), d->hud, id); // 0x323d19
}
void CityPlayerWeapons::hudSwitchWeapon()
{
    retailHudSwitchWeapon(manager(), d->hud); // 0x3238ad
}
void CityPlayerWeapons::limitToWeapon(std::int32_t id)
{
    manager().limitToWeapon(id, -1); // 0x331495 (CHudManager::limitToWeapon's call at 0x323cf2)
    hudSwitchWeapon();               // CHudManager::switchWeapon() 0x3238ad (0x323cfa)
}
RetailWeaponManager* CityPlayerWeapons::weaponManager() { return d->loaded ? &d->weapons : nullptr; }
uint32_t CityPlayerWeapons::weaponMetatype(const RetailWeaponState& weapon)
{
    for (const auto& object : d->objects)
        if (&object->state == &weapon) return object->metatype;
    throw std::logic_error("OG-496: LevelObject::GetMetatype of a Weapon the Player's WeaponManager does not own.");
}
void CityPlayerWeapons::bindWeaponScene(RetailWeaponHost* host) { d->bound = host; }
bool CityPlayerWeapons::gunSceneShown(const RetailWeaponState& weapon) const
{
    for (const auto& object : d->objects) {
        if (&object->state != &weapon) continue;
        const auto node = object->state.self().sceneNode();
        if (!node) return false; // Fists: no model
        const auto visible = [&](RetailWeaponNode n) {
            const auto found = d->visibleNodes.find(n);
            return found != d->visibleNodes.end() && found->second;
        };
        for (const auto& [hand, children] : d->handChildren)
            if (children.count(node) && visible(hand) && visible(node)) return true;
        return false;
    }
    throw std::logic_error("OG-497: the gun scene of a Weapon the Player's WeaponManager does not own.");
}
