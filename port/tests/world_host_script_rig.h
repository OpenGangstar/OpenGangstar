#pragma once

// The K33 script rig shared by tests/world_host_script_objects.cpp (OG-220) and tests/world_host_script_facade.cpp
// (OG-292): a GameObjectManager of native LevelObjects over a real scene pool and actor graph, the canonical
// RetailPlayerObject (step 9, context 0, with its animation timeline and WeaponManager), a native RetailNpcWorld and
// strict hosts for everything the K33 cases do not reach. Each test derives its own Rig from ScriptRigBase and adds
// its owners and object helpers.

#include "retail_actor_animation_host.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_collada_animator.h"
#include "retail_height.h"
#include "retail_level_object_kinds.h"
#include "retail_lock.h"
#include "retail_minimap.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_timeline.h"
#include "retail_vehicle.h"
#include "retail_weapon_manager.h"
#include "world_host_script_game.h"
#include "world_session_strict_hosts.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace script_rig {

inline std::shared_ptr<const RetailActorSceneSource> sceneFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "kind.bdae";
    CityMaterial value;
    m.materialCatalog = {{"material", value}};
    CityMesh mesh;
    mesh.name = "body";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.buffers.push_back({"symbol", {0, 1, 2}});
    mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -1, -1}, {1, 1, 1}}};
    m.meshes.push_back(mesh);
    CityNode node{};
    node.name = "body-node";
    node.parent = -1;
    node.rotation = {0, 0, 0, 1};
    node.scale = {1, 1, 1};
    node.geometry.push_back({"", "body", {{"", "", 0}}});
    node.instances.push_back({3, 0, "", "body", false});
    m.nodes.push_back(node);
    m.visualScenes.push_back({"visual", "visual", 0, 1});
    return result;
}
inline std::shared_ptr<RetailActorSceneSource> actorFixture() {
    auto source = std::make_shared<RetailActorSceneSource>();
    auto &model = source->model;
    model.path = "actor.bdae";
    model.materialCatalog.push_back({"material", {}});
    CityMesh mesh;
    mesh.name = "body";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.buffers.push_back({"", {0, 1, 2}});
    mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -2, -3}, {1, 2, 3}}};
    model.meshes.push_back(mesh);
    CityNode body{};
    body.name = "body-container";
    body.parent = -1;
    body.rotation = {0, 0, 0, 1};
    body.scale = {1, 1, 1};
    body.geometry.push_back({"", "body", {{"", "material", 0}}});
    body.instances.push_back({3, 0, "", "body", false});
    CityNode bone{};
    bone.name = "Bip01-node";
    bone.jointName = "Bone";
    bone.parent = -1;
    bone.rotation = {0, 0, 0, 1};
    bone.scale = {1, 1, 1};
    model.nodes = {body, bone};
    model.visualScenes.push_back({"visual", "visual", 0, model.nodes.size()});
    return source;
}
inline std::shared_ptr<CityAnimationLibrary> libraryFixture() {
    auto library = std::make_shared<CityAnimationLibrary>();
    library->path = "anim_ingame.bdae";
    library->commonCacheMetadata = 5;
    library->tracks = {CityAnimationLibraryTrack{0, "source", "Bip01-node", CityAnimationTransform::translation, 1, 0,
                                                 1, {{0, {0, 0, 0, 0}}, {100, {100, 0, 0, 0}}}}};
    library->tracks[0].sourceIndex = 0;
    return library;
}
inline constexpr std::int32_t moveIdleClip = 165;
inline std::vector<CityAnimationClip> clipFixture() {
    std::vector<CityAnimationClip> result;
    for (std::uint32_t i = 0; i < 213; ++i) {
        CityAnimationClip clip{i == moveIdleClip ? std::string("move_idle") : "clip" + std::to_string(i), 101, {}};
        clip.source = CityAnimationSource{i, std::int32_t(i * 1000), std::int32_t(i * 1000 + 101)};
        clip.channels.push_back(
            {{}, CityAnimationTransform::translation, {{0, {0, 0, 0, 0}}, {101, {1, 0, 0, 0}}}, "Bip01-node"});
        result.push_back(std::move(clip));
    }
    return result;
}
inline std::shared_ptr<const RetailActorAnimationCatalog> catalogFixture() {
    return std::make_shared<const RetailActorAnimationCatalog>(clipFixture());
}
inline CityMetatypeCatalog metatypeFixture() {
    CityMetatypeCatalog result;
    result.records.resize(160); // K00..K159: Item::place's metatypes reach 156
    for (std::size_t i = 0; i < result.records.size(); ++i) {
        char name[8];
        std::snprintf(name, sizeof name, "K%02zu", i);
        result.records[i].type = 0;
        result.records[i].name = name;
        result.records[i].sourceNameLength = static_cast<std::uint32_t>(std::strlen(name));
    }
    return result;
}
inline RetailSprite minimapSprite() {
    RetailSprite sprite;
    sprite.modules.push_back({0, 0, 0, 64, 64});
    sprite.parts.push_back({0, 0, 0, 0, 0});
    for (int i = 0; i < 23; ++i)
        sprite.frames.push_back({0, 1, "", {}});
    return sprite;
}
inline CityGameObjectBasic basic(std::int32_t meta, std::uint32_t flags, std::int32_t icon,
                          const std::array<float, 3> &position = {0, 0, 0}) {
    char name[8];
    std::snprintf(name, sizeof name, "K%02d", meta);
    CityGameObjectBasic b{};
    b.objectType = 5;
    b.name = name;
    b.objectFields = {static_cast<std::int32_t>(flags), 2, 0, icon};
    b.poolSize = 0;
    b.position = position;
    b.rotation = {0, 0, 0};
    b.scale = {1, 1, 1};
    return b;
}

struct Timer final : RetailScenePoolTimer {
    std::uint32_t now = 1000;
    std::uint32_t getRealTime() override { return now += 10; }
};
struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source = sceneFixture();
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        return std::make_shared<RetailActorScene>(source);
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        throw std::logic_error("constructNode is not reached by the K33 cases.");
    }
};
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override { throw std::logic_error("Lock::setTarget"); }
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct TargetHosts final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailLevelObjectLock *lockInstance = nullptr;
    RetailCharacterTarget *playerTarget = nullptr;
    RetailCharacterTarget &player() override {
        if (!playerTarget)
            throw std::runtime_error("No Player");
        return *playerTarget;
    }
    RetailLevelObjectLock &lock() override { return lockInstance ? *lockInstance : lockOwner; }
    // ISceneNode::removeChild of a highlight: strict unless a test gives the graph (as RetailWorldLevelObjectTargets).
    RetailActorGraph *graph = nullptr;
    void removeChild(RetailActorScene &main, RetailActorScene &highlight) override {
        if (!graph)
            throw std::logic_error("removeChild");
        graph->removeChild(main.root(), &highlight.root());
    }
    // LevelObject::s_highlights / s_highlightsIcons: none by default (the base host throws); a test may set them.
    const RetailLevelObjectHighlights *highlights = nullptr;
    const RetailLevelObjectHighlights &highlightTables() override {
        return highlights ? *highlights : RetailLevelObjectHighlightHost::highlightTables();
    }
};
struct Lifetime final : RetailGameObjectLifetime {
    std::vector<std::shared_ptr<RetailLevelObject>> owned;
    void preflightDestroy(RetailGameObjectListEntity &e) override {
        dynamic_cast<RetailLevelObject &>(e).preflightDestroy();
    }
    void destroy(RetailGameObjectListEntity &e) noexcept override {
        auto *target = &dynamic_cast<RetailLevelObject &>(e);
        for (auto it = owned.begin(); it != owned.end(); ++it)
            if (it->get() == target) {
                owned.erase(it);
                return;
            }
        std::terminate();
    }
    // GameObjectManager::CreateGameObjectFromMetatype (Item::place): the rig's creator, strict when unset.
    std::function<RetailGameObjectListEntity *(std::int32_t)> create;
    RetailGameObjectListEntity *createFromMetatype(std::int32_t metatype) override {
        if (!create)
            throw std::logic_error("createFromMetatype");
        return create(metatype);
    }
};
struct KindsHost final : StrictLevelObjectKindsHost {
    RetailSprite sprite = minimapSprite();
    RetailTargetMarker marker;
    RetailMiniMap map{sprite, marker};
    RetailMiniMap *minimap() override { return &map; }
    void loopCheckpointAnimation(RetailActorScene &) override {}
    bool tutorialsEnabled() override { return false; } // ScriptManager +0x4e (Checkpoint::enable)
};
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *playerObject = nullptr;
    RetailCharacter *player() override { return playerObject; }
    bool inCinematic() override { return false; }
};
// NPC D2 0x2fdb79's AIManager::removeAI(this) (the AI manager is not part of the K33 rig) is counted;
// NPC::tagForKill's ScriptManager::displayOnMinimap 0x33e975 is recorded.
struct NpcHost final : StrictNpcHost {
    int removed = 0;
    std::vector<std::string> log;
    void removeAI(RetailNpc &) override { ++removed; }
    void displayOnMinimap(RetailNpc &, bool shown, bool flag) override {
        log.push_back("displayOnMinimap npc visible=" + std::to_string(shown) + " flag=" + std::to_string(flag));
    }
};
// The ~Vehicle 0x311499 boundaries of a body-less, driverless Vehicle (as tests/world_host_vehicle_attributes.cpp):
// the Player (not the NULL driver, so no radio / car-sound calls) on foot; everything else is strict.
// Vehicle::tagForKill's ScriptManager::displayOnMinimap 0x33e975 is recorded (OG-298).
struct VehicleHost final : StrictVehicleHost {
    std::vector<std::string> log;
    void displayOnMinimap(RetailVehicle &, bool shown, bool flag) override {
        log.push_back("displayOnMinimap vehicle visible=" + std::to_string(shown) + " flag=" + std::to_string(flag));
    }
    const RetailLevelObject *playerObject = nullptr;
    const RetailLevelObject *player() override { return playerObject; }
    RetailVehicle *playerVehicle() override { return nullptr; }
    const RetailVehicle *playerMoveTarget() override { return nullptr; }
    void vehicleDestroyed(RetailVehicle &) override {}
    void destroyCarSounds(RetailVehicle &) override {}
    void dropExplosionAnimator(RetailVehicle &) override {}
    bool hasNode(RetailVehicle &, RetailVehicleNode) override { return false; }
};
struct Random final : RetailRandomPositionSource {
    std::int32_t lrand48() override { throw std::logic_error("lrand48 is not reached by the Character cases."); }
};
struct WeaponHost final : StrictWeaponHost {
    void recordWeapon(std::int32_t, bool) override {}
    void toggleWeaponSelector(bool) override {}
};
struct WeaponManagerHost final : StrictWeaponManagerHost {
    void toggleWeaponSelector(bool) override {}
};
struct WeaponSelf final : RetailWeaponSelf {
    RetailWeaponNode sceneNode() override { return nullptr; }
    std::uint32_t flags4() override { return 0; }
    RetailLevelObject *levelObject() override { return nullptr; }
};
// GameObjectManager::CreateGameObjectFromMetatype of the ten WeaponManager metatypes (WeaponManager::init).
struct WeaponObjects final : RetailWeaponObjects {
    RetailWeaponHost &host;
    std::vector<std::unique_ptr<WeaponSelf>> selves;
    std::vector<std::unique_ptr<RetailWeaponState>> weapons;
    explicit WeaponObjects(RetailWeaponHost &h) : host(h) {}
    RetailWeaponState *createWeapon(std::int32_t metatype) override {
        static constexpr std::array<std::int32_t, 10> metatypes{50, 8, 41, 0, 128, 155, 42, 123, 130, 11};
        std::int32_t type = -1;
        for (std::size_t i = 0; i < metatypes.size(); ++i)
            if (metatypes[i] == metatype)
                type = static_cast<std::int32_t>(i);
        if (type < 0)
            throw std::logic_error("Not a WeaponManager metatype.");
        selves.push_back(std::make_unique<WeaponSelf>());
        weapons.push_back(std::make_unique<RetailWeaponState>(*selves.back(), host, *this));
        weapons.back()->loadScalars(CityWeaponMetatype{"w", type % 7, 12, 0, 1, 1, "", false, false, 100, 1, type});
        return weapons.back().get();
    }
    RetailLevelObject *createRocket() override { throw std::logic_error("createRocket"); }
    void addGameObjectOfType(RetailLevelObject *) override { throw std::logic_error("addGameObjectOfType"); }
    void destroyWeapon(RetailWeaponState &w) override { w.release(); }
};
struct PlayerPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicAttributes::ResetPhysicInfo"); }
};
struct TerrainData {
    CityMesh mesh;
    CityNavigation nav;
    TerrainData() {
        mesh.positions = {{-100000, -100000, 0}, {100000, -100000, 0}, {0, 100000, 0}};
        mesh.buffers.push_back({"", {0, 1, 2}});
        nav.buffers.resize(1);
        for (size_t i = 0; i < 8; ++i)
            nav.buffers[0].neighbors[i] = {uint16_t(i < 6 ? UINT16_MAX : 0)};
        nav.buffers[0].roadFlags = {0};
        nav.buffers[0].overlaps.resize(1);
        nav.cliffVertexKeys.resize(6);
        nav.materialBuffers.fill(0);
    }
};
inline b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-200000, -200000);
    value.upperBound.Set(200000, 200000);
    return value;
}
struct AnimationScene final : RetailActorAnimationSceneHost {
    CityScene model;
    RetailActorSceneNode &shadowNode;
    int actor = 1, root = 2, mesh = 4;
    explicit AnimationScene(RetailActorSceneNode &shadow) : shadowNode(shadow) {
        CityNode n{};
        n.name = "Bip01-node";
        n.parent = -1;
        model.nodes.push_back(n);
        n.name = "shadow-node";
        model.nodes.push_back(n);
    }
    const CityScene &sourceModel() const override { return model; }
    const void *actorInstance() const override { return &actor; }
    void constructAnimator(std::string_view) override {}
    bool hasSharedTimeline() const override { return true; }
    void retainAnimatorTimeline(const std::array<std::int32_t, 7> &) override {}
    void clearAnimatorTimeline() override {}
    void bindAnimatorToActor() override {}
    void releaseAnimatorReference() override {}
    const void *findNodeByUID(std::string_view uid) override {
        if (uid == "Bip01-node")
            return &root;
        if (uid == "shadow-node")
            return &shadowNode;
        return nullptr;
    }
    void setFirstChildRenderingLayer(const void *, std::int32_t) override {}
    void setColor(const void *, std::uint32_t, std::uint32_t) override {}
    void setMaterialFlag(const void *, std::uint32_t, bool) override {}
    void registerShadow(const void *) override {}
    const void *findMesh() override { return &mesh; }
};
struct PlayerHost final : StrictPlayerObjectHost {
    RetailHeightTerrain &terrain;
    b2World &world;
    RetailActorGraph &graph;
    Factory &factory;
    RetailActorAnimationCatalog catalog{clipFixture()};
    std::vector<std::shared_ptr<RetailActorScene>> shadows;
    std::vector<std::unique_ptr<AnimationScene>> scenes;
    std::vector<std::unique_ptr<RetailActorAnimationBinding>> bindings;
    RetailPlayerObject *player = nullptr;
    PlayerHost(RetailHeightTerrain &t, b2World &w, RetailActorGraph &g, Factory &f)
        : terrain(t), world(w), graph(g), factory(f) {}
    std::int32_t realTime() override { return 123456; }
    void freezeRunningScripts(std::int32_t) override {}
    void unlockFrozenScripts() override {}
    void resetWantedLevel() override {}
    std::shared_ptr<RetailActorScene> constructContextScene(const char *filename) override {
        return factory.constructScene(filename ? filename : "");
    }
    RetailPlayerContextAnimation bindContextAnimation(RetailActorScene &, const char *) override {
        auto shadow = std::make_shared<RetailActorScene>(factory.source);
        graph.attachActor(shadow);
        shadows.push_back(shadow);
        scenes.push_back(std::make_unique<AnimationScene>(shadow->root()));
        auto &m = player->movementState();
        bindings.push_back(
            std::make_unique<RetailActorAnimationBinding>(catalog, *scenes.back(), m.animation, m.movementFlags));
        return {bindings.back().get(), &shadow->root()};
    }
    void setContextMaterialFiltering(RetailActorScene &, bool, bool) override {}
    void setContextCulling(RetailActorScene &, std::int32_t) override {}
    void bindBodyUserData(RetailActorScene &) override {}
    void hudSwitchWeapon(std::int32_t) override {}
    void hudShowCash(bool) override {}
    void updateContextSky(bool) override {}
    void setMap(std::int32_t) override {}
    void retroEffect(bool) override {}
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &owner) override {
        return std::make_unique<PlayerPhysics>(terrain, world, owner);
    }
    struct TargetWorld final : RetailPlayerTargetHost, RetailPlayerTargetCamera, RetailPlayerTargetLock {
        void notifyNpcTargeted(RetailTargetEntity &, bool, RetailTargetEntity &) override {
            throw std::logic_error("NPC::notifyTargeted");
        }
        RetailPlayerTargetCamera &camera() override { return *this; }
        void combatIdle(RetailTargetEntity &) override { throw std::logic_error("Character::goToCombatIdle"); }
        RetailPlayerTargetLock &lock() override { return *this; }
        std::int32_t mode() override { return 0; }
        void enterMode(std::int32_t, RetailTargetEntity &, float, bool) override {
            throw std::logic_error("CameraManager::enterMode");
        }
        void setTarget(const std::shared_ptr<RetailTargetEntity> &t) override {
            if (t)
                throw std::logic_error("Lock::setTarget(object)");
        }
    } targets;
    RetailPlayerTargetHost &targetWorld() override { return targets; }
    // What PlayerTest::getVehicle 0x301231 reads (ScriptManager::isInCinematic, areBlockingCommandsSkipped, the Vehicle of
    // the +188 word): strict unless the rig of a test binds them (ScriptHostRig).
    std::function<bool()> cinematic, blockingCommandsSkipped;
    std::function<std::shared_ptr<RetailCharacterVehicle>(RetailPlayerObjectWord)> seatOf;
    bool isInCinematic() override { return cinematic ? cinematic() : StrictPlayerObjectHost::isInCinematic(); }
    bool areBlockingCommandsSkipped() override {
        return blockingCommandsSkipped ? blockingCommandsSkipped() : StrictPlayerObjectHost::areBlockingCommandsSkipped();
    }
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord vehicle) override {
        return seatOf ? seatOf(vehicle) : StrictPlayerObjectHost::vehicleObject(vehicle);
    }
    std::function<void(RetailPlayerObjectWord)> stopVehicle; // Vehicle vt+0x70 of the car he sits in (PlayerTest::Stop)
    void vehicleStop(RetailPlayerObjectWord vehicle) override {
        stopVehicle ? stopVehicle(vehicle) : StrictPlayerObjectHost::vehicleStop(vehicle);
    }
};

// The rig itself: every native owner the K33 rows reach. Objects made through make() are owned here and unlinked
// from the GameObjectManager on destruction.
struct ScriptRigBase {
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes = metatypeFixture();
    Factory factory;
    TargetHosts targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    RetailLevelObjectKindsGlobals kindGlobals;
    KindsHost kindHost;
    RetailLevelObjectKindsWorld kinds{level, factory, kindGlobals, kindHost};
    RetailActorAnimationGlobals animation{catalogFixture(), libraryFixture()};
    std::unique_ptr<RetailActorAnimationHost> animationHost;
    RetailCharacterGlobals characterGlobals;
    CharacterHost characterHost;
    Random random;
    std::int32_t context = -1;
    RetailWeaponAmmo ammo{context};
    StrictWeaponReloadSound reload;
    RetailCharacterWorld characterWorld{level, characterGlobals, characterHost, random, ammo, reload};
    WeaponHost weaponHost;
    WeaponManagerHost managerHost;
    WeaponObjects weaponObjects{weaponHost};
    RetailWeaponManager weapons{ammo, weaponObjects, weaponHost, managerHost};
    TerrainData terrainData;
    RetailHeightTerrain terrain{terrainData.mesh, terrainData.nav};
    b2World box2d{worldBounds(), b2Vec2(0, 0), true};
    RetailPlayerGlobals playerGlobals;
    PlayerHost playerHost{terrain, box2d, graph, factory};
    RetailPhysicsOwnerState owner{8, 0, 0, 0};
    RetailFactions factions;
    RetailPlayerWorld playerWorld{characterWorld, playerGlobals, playerHost, weapons, context, owner, factions};
    std::shared_ptr<RetailPlayerObject> player;
    std::unique_ptr<RetailCharacterTarget> playerTarget;
    RetailNpcGlobals npcGlobals;
    NpcHost npcHost;
    RetailNpcWorld npcWorld{characterWorld, npcGlobals, npcHost};
    VehicleHost vehicleHost;

    ScriptRigBase() {
        tables.setup();
        if (pools.findOrCreatePool("main.bdae", 0, &factory) != 0)
            throw std::logic_error("script rig: fixture pool 0");
        animationHost = std::make_unique<RetailActorAnimationHost>(std::make_shared<RetailActorScene>(actorFixture()),
                                                                   graph, animation);
        animationHost->constructAnimator("./anim_ingame.bdae");
        animationHost->retainAnimatorTimeline({144, 94, 92, 93, 95, 90, 91});
        characterGlobals.animation = &animation;
        player = std::make_shared<RetailPlayerObject>(playerWorld, box2d);
        characterHost.playerObject = player.get();
        playerHost.player = player.get();
        weapons.init();
        weapons.setPlayer(player.get());
        player->switchContext(0, false);
        if (context != 0 || !player->sceneNode())
            throw std::logic_error("script rig: step 9 Player in context 0 with its scene");
        playerTarget = std::make_unique<RetailCharacterTarget>(*player);
        targets.playerTarget = playerTarget.get();
        vehicleHost.playerObject = player.get();
    }
    ScriptRigBase(const ScriptRigBase &) = delete;
    ScriptRigBase &operator=(const ScriptRigBase &) = delete;
    ~ScriptRigBase() { destroyObjects(); }
    // Unlinks and drops every object make() created (a derived rig calls it first, while its own owners live).
    void destroyObjects() {
        std::vector<RetailLevelObject *> linked;
        for (auto &p : lifetime.owned)
            if (p->linked())
                linked.push_back(p.get());
        for (auto *o : linked)
            gom.removeAndDestroy(o);
        lifetime.owned.clear();
    }
    template <class T, class... Args> T &make(Args &&...args) {
        auto object = std::make_shared<T>(std::forward<Args>(args)...);
        auto &ref = *object;
        lifetime.owned.push_back(object);
        return ref;
    }
};

} // namespace script_rig
