// OG-226 (K39): RetailWorldSideMissionWorld, the world part of the production RetailSideMissionHost
// (world_host_side_mission.h). world_host_side_mission_world_original.inc is the original ARM code run
// under unicorn (port/build/reviews/OG-226/og226_oracle.py): GameObjectManager::spawnNPC(int, int,
// vector3d, u16, u16) 0x316385, SideMission::update 0x347245 (the Player vehicle read),
// SideMission::isInCheckpointRange 0x346d3d (Checkpoint +0x54), SideMission::removeCheckpoint 0x346ec5 and
// SideMission::stop 0x346fd1 (the passenger block). The test drives the ported SideMission code (through a
// RetailSideMission probe) and the K39 methods over genuine native objects (LevelObject, Checkpoint, NPC,
// Vehicle, PlayerTest, the GameObjectManager lists, the K21 AIManager) and checks every explicit-throw
// boundary.
#include "world_host_side_mission.h"

#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_actor_graph.h"
#include "retail_ai.h"
#include "retail_character.h"
#include "retail_events.h"
#include "retail_game_object_manager.h"
#include "retail_height.h"
#include "retail_level_object_kinds.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_player_test_words.h"
#include "retail_random48.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"
#include "retail_weapon_manager.h"
#include "world_host_ai.h"
#include "world_host_spawn.h"
#include "world_session_strict_hosts.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_side_mission_world_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> std::string rejection(F f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}
bool mentions(const std::string &text, const char *needle) { return text.find(needle) != std::string::npos; }
std::vector<std::string> section(const char *name) {
    std::vector<std::string> out;
    for (const auto &l : oracle)
        if (std::strcmp(l.section, name) == 0)
            out.emplace_back(l.line);
    return out;
}
std::string g(float x) {
    char text[64];
    std::snprintf(text, sizeof text, "%.9g", static_cast<double>(x));
    return text;
}
std::string v3(const std::array<float, 3> &v) { return g(v[0]) + " " + g(v[1]) + " " + g(v[2]); }

using Log = std::vector<std::string>;

// ---------------------------------------------------------------- level world
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    // LevelObject::disable reads the Player's Character target (+264); the fixtures' stand-in target
    // designates nothing.
    std::unique_ptr<RetailCharacterTarget> playerTarget;
    RetailCharacterTarget &player() override {
        if (!playerTarget)
            throw std::logic_error("No Player target in the K39 fixtures.");
        return *playerTarget;
    }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
// The GameObjectManager lifetime: the objects the rig adopts, destroyed by RemoveAndDestroy.
struct Lifetime final : RetailGameObjectLifetime {
    Log *log = nullptr;
    bool tearingDown = false;
    std::map<const RetailGameObjectListEntity *, std::pair<std::string, std::shared_ptr<RetailLevelObject>>> owned;
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &entity) noexcept override {
        auto it = owned.find(&entity);
        if (it == owned.end()) {
            if (tearingDown)
                return; // the leaked NPC / Vehicle / Player fixtures
            std::terminate();
        }
        if (tearingDown) {
            owned.erase(it);
            return;
        }
        if (log)
            log->push_back("s_gom vt+0xc " + it->second.first);
        owned.erase(it);
    }
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K39 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
struct NoFactory final : RetailLevelObjectFactory {
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        throw std::logic_error("constructScene is not reached by the K39 fixtures");
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        throw std::logic_error("constructNode is not reached by the K39 fixtures");
    }
};

// A Checkpoint whose radius (Checkpoint +0x54) the fixture sets, and whose vt+0x78 is recorded.
struct TestCheckpoint final : RetailCheckpointObject {
    using RetailCheckpointObject::RetailCheckpointObject;
    using RetailCheckpointObject::setRadius;
    Log *log = nullptr;
    void disable() override {
        if (log)
            log->push_back("checkpoint vt+0x78");
        RetailCheckpointObject::disable();
    }
};

// spawnNPC 0x316385's spawned object: the vt+0x18 / vt+0x40 / vt+0x30 calls recorded, objectType 0x31.
struct SpawnProbe final : RetailLevelObject {
    Log &log;
    std::array<float, 3> last{};
    SpawnProbe(RetailLevelObjectWorld &world, Log &l) : RetailLevelObject(world), log(l) { storeObjectType(0x31); }
    void onSpawn() override {
        log.push_back("OnSpawn npc");
        RetailLevelObject::onSpawn();
    }
    void setPosition(const std::array<float, 3> &p) override {
        log.push_back("SetPosition npc " + v3(p));
        last = p;
    }
    RetailActorHeadingPoint getPosition() override {
        log.push_back("GetPosition npc");
        return last;
    }
};
struct Physics final : RetailSpawnPhysicCallees {
    Log &log;
    RetailLevelObject *expected = nullptr;
    float result = 0;
    explicit Physics(Log &l) : log(l) {}
    void init(RetailLevelObject &o, std::uint16_t material, std::uint16_t triangle, const RetailSpawnVector &p) override {
        log.push_back(std::string("Init ") + (&o == expected ? "physic " : "? ") + std::to_string(material) + " " +
                      std::to_string(triangle) + " " + v3(p));
    }
    float height(RetailLevelObject &o, const RetailSpawnVector &p) override {
        log.push_back(std::string("GetHeight ") + (&o == expected ? "physic " : "? ") + v3(p) + " 0 0");
        return result;
    }
};

// ---------------------------------------------------------------- other-cluster parts
struct Seats final : RetailSpawnSeatVehicles {
    std::map<const RetailCharacterVehicle *, RetailVehicle *> map;
    RetailVehicle &vehicle(RetailCharacterVehicle &seat) override {
        auto it = map.find(&seat);
        if (it == map.end())
            throw std::logic_error("K20 seat without a Vehicle");
        return *it->second;
    }
};
struct NpcVehicles final : RetailWorldAiSeats {
    Log &log;
    explicit NpcVehicles(Log &l) : log(l) {}
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) override {
        log.push_back("K20 npcVehicle");
        throw std::logic_error("K20 npcVehicle (recorded)");
    }
};
struct NpcHost final : StrictNpcHost {
    Log &log;
    explicit NpcHost(Log &l) : log(l) {}
    void getOutOfVehicle(RetailNpc &, bool a, bool b) override {
        log.push_back("Character::getOutOfVehicle " + std::to_string(a) + " " + std::to_string(b));
    }
    void die(RetailNpc &, bool animate) override { log.push_back("passenger vt+0xa8 " + std::to_string(animate)); }
};
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *player() override { return nullptr; }
    bool inCinematic() override { return false; }
};
// The Vehicles' host: ScriptManager::areBlockingCommandsSkipped 0x33d03d (Vehicle::immobilize / mobilize's
// first read) answers `skipped`; every other row stays strict.
struct VehicleHost final : StrictVehicleHost {
    bool skipped = true;
    int asked = 0;
    bool blockingCommandsSkipped() override {
        ++asked;
        return skipped;
    }
};
struct Mission final : StrictMissionHost {
    Log &log;
    explicit Mission(Log &l) : log(l) {}
    void addCash(int32_t amount, int32_t duration) override {
        log.push_back("PlayerTest::addCash " + std::to_string(amount) + " " + std::to_string(duration));
    }
};

// The AI view of the passenger (K21's RetailAiNpc contract, recording).
struct LenientNpc final : RetailAiNpc {
    RetailAiObject self;
    std::uint32_t flags = 0, movement = 0;
    explicit LenientNpc(RetailAiObject o) : self(o) {}
    RetailAiObject object() override { return self; }
    std::uint32_t &flags356() override { return flags; }
    std::int32_t category428() override { return 0; }
    std::uint32_t flags4() override { return 0; }
    std::uint32_t &movementFlags() override { return movement; }
    RetailAiObject target() override { return nullptr; }
    RetailAiPoint searchOrigin() override { return {}; }
    std::array<float, 4> rotation372() override { return {0, 0, 0, 1}; }
    void goToNextPoint(bool) override {}
    void wait(std::int32_t) override {}
    void goToLocation(const RetailAiPoint &) override {}
    void runToLocation(const RetailAiPoint &) override {}
    void setTarget(RetailAiObject) override {}
    void attackTarget(RetailAiObject) override {}
    void goToVehicle(RetailAiObject, bool, bool, bool, bool) override {}
    void clearOnAlert() override {}
    void freeze() override {}
    void flee(const RetailAiPoint &) override {}
    void goToIdle() override {}
    bool canSeeLevelObject(RetailAiObject, RetailAiPoint &) override { return false; }
    void setRotation(const std::array<float, 4> &) override {}
    std::int32_t weaponType() override { return 0; }
    RetailAiPoint position() override { return {}; }
    RetailAiPoint nextRandomPos(std::int32_t, std::int32_t, const RetailAiPoint &p) override { return p; }
    bool isEnabled() override { return true; }
    void enable() override {}
    void disable() override {}
    bool sceneVisible() override { return false; }
    void show() override {}
    void getOutOfVehicle(bool, bool) override {}
};
struct AiCharacters final : RetailWorldAiCharacterCallees {
    RetailNpcCombatContext combat(RetailNpc &) override { throw std::logic_error("not reached"); }
    void show(RetailNpc &) override { throw std::logic_error("not reached"); }
    void getOutOfVehicle(RetailNpc &, bool, bool) override { throw std::logic_error("not reached"); }
};
struct AiSeats final : RetailWorldAiSeats {
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) override { throw std::logic_error("not reached"); }
};
struct AiAttributes final : RetailWorldAiVehicleAttributes {
    RetailHeightController &heightController(RetailVehiclePhysicAttributes &) override {
        throw std::logic_error("not reached");
    }
};
struct AiSight final : RetailWorldAiSight {
    bool canSeeLevelObject(RetailLevelObject &, RetailLevelObject &, RetailAiPoint &) override {
        throw std::logic_error("not reached");
    }
};
struct AiSound final : RetailWorldAiSound {
    void playCombatSfx(std::int32_t) override { throw std::logic_error("not reached"); }
};
struct NoPlayerHost final : StrictPlayerObjectHost {
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord) override {
        throw std::logic_error("not reached");
    }
};
// AIManager::getInstance (the K21 owner) and the passenger's AI view.
struct Bindings final : RetailSpawnAiBindings {
    RetailWorldAi &ai;
    Log &log;
    std::map<RetailLevelObject *, std::unique_ptr<LenientNpc>> views;
    Bindings(RetailWorldAi &a, Log &l) : ai(a), log(l) {}
    RetailAiManager &manager() override { return ai.manager(); }
    RetailAiNpc &npc(RetailLevelObject &object) override {
        log.push_back("K21 npc view");
        auto &view = views[&object];
        if (!view)
            view = std::make_unique<LenientNpc>(&object);
        return *view;
    }
    RetailAiVehicle &vehicle(RetailLevelObject &) override { throw std::logic_error("not reached"); }
};
// The Player (PlayerTest(b2World*) 0x303701) of the playerVehicle rows.
struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K39 fixtures"); }
};
struct Seat final : RetailCharacterVehicle {
    void setDriver(RetailCharacter *) override { throw std::logic_error("not reached"); }
    bool isLowVehicle() override { throw std::logic_error("not reached"); }
    std::int32_t seatedAnimation() override { throw std::logic_error("not reached"); }
    RetailActorHeadingPoint getPosition() override { throw std::logic_error("not reached"); }
    RetailActorHeadingPoint getRight() override { throw std::logic_error("not reached"); }
    RetailActorHeadingPoint getFront() override { throw std::logic_error("not reached"); }
    RetailSceneMatrix absoluteTransformation() override { throw std::logic_error("not reached"); }
    RetailActorHeadingPoint leftDoorAbsolutePosition() override { throw std::logic_error("not reached"); }
    RetailActorHeadingPoint rightDoorAbsolutePosition() override { throw std::logic_error("not reached"); }
    RetailLevelObject *driver() override { throw std::logic_error("not reached"); }
};
struct Rig;
struct PlayerHost final : StrictPlayerObjectHost,
                          RetailPlayerTargetHost,
                          RetailPlayerTargetCamera,
                          RetailPlayerTargetLock {
    Rig *rig = nullptr;
    RetailPlayerTargetHost &targetWorld() override { return *this; }
    void notifyNpcTargeted(RetailTargetEntity &, bool, RetailTargetEntity &) override {
        throw std::logic_error("notifyNpcTargeted (not reached)");
    }
    RetailPlayerTargetCamera &camera() override { return *this; }
    void combatIdle(RetailTargetEntity &) override { throw std::logic_error("combatIdle (not reached)"); }
    RetailPlayerTargetLock &lock() override { return *this; }
    std::int32_t mode() override { return 0; }
    void enterMode(std::int32_t, RetailTargetEntity &, float, bool) override {}
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    std::shared_ptr<RetailCharacterVehicle> seat = std::make_shared<Seat>();
    std::int32_t realTime() override { return 0; }
    bool isInCinematic() override { return false; }
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &owner) override;
    void retypeUsedVehicle(RetailPlayerObjectWord) override {}
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord name) override {
        if (name != testWord("taxi"))
            throw std::logic_error("unknown vehicle " + testLabel(name));
        return seat;
    }
};
struct NoWeapons final : RetailWeaponObjects {
    RetailWeaponState *createWeapon(std::int32_t) override { throw std::logic_error("no weapons"); }
    RetailLevelObject *createRocket() override { throw std::logic_error("no rockets"); }
    void addGameObjectOfType(RetailLevelObject *) override { throw std::logic_error("no weapons"); }
    void destroyWeapon(RetailWeaponState &) override { throw std::logic_error("no weapons"); }
};
b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000.0f, -2000.0f);
    value.upperBound.Set(2000.0f, 2000.0f);
    return value;
}

// The 31 K40 callees, recorded (the K39 part leaves them pure).
struct Host final : RetailWorldSideMissionWorld {
    Log &log;
    Host(const RetailWorldSideMissionWorldOwners &owners, Log &l) : RetailWorldSideMissionWorld(owners), log(l) {}
    void freezeRunningScripts() override { log.push_back("freezeRunningScripts"); }
    void unlockFrozenScripts() override { log.push_back("unlockFrozenScripts"); }
    void displayOnMinimap(RetailSideMissionObject o, bool visible, bool animate) override {
        log.push_back("displayOnMinimap " + std::string(o ? "checkpoint" : "?") + " " + std::to_string(visible) + " " +
                      std::to_string(animate));
    }
    int32_t missionState() override { throw std::logic_error("K40"); }
    void pauseScripts() override { throw std::logic_error("K40"); }
    void resumeScripts() override { throw std::logic_error("K40"); }
    void message172(int32_t, int32_t, int32_t) override { throw std::logic_error("K40"); }
    void message176(int32_t, int32_t, int32_t) override { throw std::logic_error("K40"); }
    void message176Text(const std::string &, int32_t) override { throw std::logic_error("K40"); }
    std::string getString(int32_t) override { throw std::logic_error("K40"); }
    void setMenuText(int32_t slot, const std::optional<std::string> &text) override {
        log.push_back("setText " + std::to_string(slot) + " " + (text ? *text : std::string("0")));
    }
    bool menuText(int32_t) override { throw std::logic_error("K40"); }
    void toggleRadio(bool) override { throw std::logic_error("K40"); }
    void playSound(int32_t) override { throw std::logic_error("K40"); }
    void clearTouchScreen() override { throw std::logic_error("K40"); }
    void hideHud() override { throw std::logic_error("K40"); }
    void showHud() override { throw std::logic_error("K40"); }
    int32_t menuDepth() override { throw std::logic_error("K40"); }
    void hideMenuTexts() override { throw std::logic_error("K40"); }
    void showMenuTexts() override { throw std::logic_error("K40"); }
    void setConfirmMessage(int32_t) override { throw std::logic_error("K40"); }
    void pushConfirm() override { throw std::logic_error("K40"); }
    bool confirmed() override { throw std::logic_error("K40"); }
    void pushFade() override { throw std::logic_error("K40"); }
    void pushSideMissionMenu() override { throw std::logic_error("K40"); }
    void popState() override { throw std::logic_error("K40"); }
    int32_t lrand48() override { throw std::logic_error("K40"); }
    void recordMissionCash(int32_t) override { throw std::logic_error("K40"); }
    void recordTaxiSideMission() override { throw std::logic_error("K40"); }
    void recordDeliverySideMission() override { throw std::logic_error("K40"); }
    void recordAmbulanceSideMission() override { throw std::logic_error("K40"); }
};

// SideMission's protected statics and passenger, driven by the ported code.
struct Probe final : RetailSideMission {
    Log &log;
    explicit Probe(Log &l) : log(l) { init(); }
    Kind kind() const override { return Kind::taxi; }
    int32_t getMoneyReward() const override { return 0; }
    int32_t getGoalMessage() const override { return 0; }
    int32_t getStartMessage() const override { return 0; }
    int32_t getEndMessage() const override { return 0; }
    int32_t getObj1Message() const override { return 0; }
    int32_t getObj2Message() const override { return 0; }
    using RetailSideMission::isInCheckpointRange;
    using RetailSideMission::removeCheckpoint;
    void setPassenger(RetailSideMissionObject value) { passenger = value; }

  protected:
    void begin(RetailSideMissionHost &, RetailSideMissionVector, int32_t, int32_t &, float &) override {
        throw std::logic_error("begin");
    }
    bool pickUp(RetailSideMissionHost &, RetailSideMissionVector, int32_t &, float &, int32_t) override {
        throw std::logic_error("pickUp");
    }
    bool dropOff(RetailSideMissionHost &, RetailSideMissionVector) override { throw std::logic_error("dropOff"); }
    void clean(RetailSideMissionHost &) override { log.push_back("clean"); }
};

struct TestNpc final : RetailNpc {
    using RetailNpc::RetailNpc;
};

struct Rig {
    Log log;
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    std::shared_ptr<RetailLevelObject> playerStandIn = std::make_shared<RetailLevelObject>(level);
    NoFactory gameFactory;
    RetailLevelObjectKindsGlobals kindGlobals;
    StrictLevelObjectKindsHost kindsHost;
    RetailLevelObjectKindsWorld kinds{level, gameFactory, kindGlobals, kindsHost};
    RetailRandom48 random;
    // Character / NPC owners.
    RetailCharacterGlobals characterGlobals;
    CharacterHost characterHost;
    std::int32_t playerContext = 0;
    RetailWeaponAmmo ammo{playerContext};
    StrictWeaponReloadSound reloadSound;
    RetailNpcGlobals npcGlobals;
    NpcHost npcHost{log};
    RetailCharacterWorld character{level, characterGlobals, characterHost, random, ammo, reloadSound};
    RetailNpcWorld npcWorld{character, npcGlobals, npcHost};
    // Vehicles and the Player (a one-triangle terrain for its PhysicAttributes).
    CityMesh mesh;
    CityNavigation navigation;
    std::unique_ptr<RetailHeightTerrain> terrain;
    // GetRandomDestination's navigation: the one triangle in each of the eight material buffers LoadArrays
    // binds (RetailRandomPosition requires all eight), over the shared `random` stream.
    CityMesh destinationMesh;
    CityNavigation destinationNavigation;
    std::unique_ptr<RetailHeightTerrain> destinationTerrain;
    std::unique_ptr<RetailRandomPosition> destinations;
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked objects
    VehicleHost vehicleHost;
    PlayerHost playerHost;
    RetailPlayerGlobals playerGlobals;
    RetailFactions factions;
    RetailPhysicsOwnerState playerOwner{8, 0, 0, 0};
    NoWeapons weaponObjects;
    StrictWeaponHost weaponHost;
    StrictWeaponManagerHost weaponManagerHost;
    RetailPlayerObject *playerObject = nullptr;
    // The K21 AIManager owner.
    RetailEventManager events;
    RetailWantedLevelManager wanted;
    AiCharacters aiCharacters;
    AiSeats aiSeats;
    AiAttributes aiAttributes;
    AiSight aiSight;
    AiSound aiSound;
    NoPlayerHost aiPlayerHost;
    Seats seats;
    RetailWorldAi ai{RetailWorldAiOwners{[this]() -> RetailEventManager & { return events; },
                                         []() -> RetailPlayerObject * { return nullptr; },
                                         [this]() -> RetailWantedLevelManager & { return wanted; }, []() {},
                                         []() { return false; }, []() -> RetailGameObjectManager * { return nullptr; },
                                         [this]() -> RetailLevelObjectTables & { return tables; },
                                         []() -> RetailHeightTerrain * { return nullptr; },
                                         [this]() -> RetailScenePoolTimer & { return timer; }, random,
                                         {aiCharacters, aiSeats, seats,
                                          [this]() -> RetailPlayerObjectHost & { return aiPlayerHost; }, aiAttributes,
                                          aiSight, aiSound}}};
    // The K39 dependencies.
    NpcVehicles npcVehicles{log};
    Physics physics{log};
    Bindings bindings{ai, log};
    Mission mission{log};
    bool withLists = true;
    RetailGameObjectManager *manager = nullptr; // GameObjectManager::s_gom (NULL unless a test sets it)
    Host host{RetailWorldSideMissionWorldOwners{[this]() { return manager; },
                                                [this]() { return withLists ? &gom : nullptr; },
                                                [this]() -> RetailLevelObjectTables & { return tables; },
                                                [this]() { return playerObject; }, random,
                                                [this]() -> RetailRandomPosition & { return *destinations; }, seats,
                                                npcVehicles, physics, bindings, npcHost, mission},
              log};

    Rig() {
        tables.setup();
        // The fixtures' objects keep the unresolved metatype byte (255): give it the Checkpoint category
        // (s_type 6) so RemoveAndDestroy's RemoveGameObjectOfType has a count to decrement.
        tables.category[RetailLevelObject::unresolvedMetatype] = 6;
        for (int i = 0; i < 8; ++i)
            gom.addGameObjectOfType(6);
        lifetime.log = &log;
        targets.playerTarget = std::make_unique<RetailCharacterTarget>(*playerStandIn);
        mesh.positions = {{0, 0, 10}, {100, 0, 10}, {0, 100, 10}};
        mesh.buffers.push_back({"", {0, 1, 2}});
        navigation.buffers.resize(1);
        for (std::size_t i = 0; i < 8; ++i)
            navigation.buffers[0].neighbors[i] = {std::uint16_t(i < 6 ? UINT16_MAX : 0)};
        navigation.buffers[0].roadFlags = {0};
        navigation.buffers[0].overlaps.resize(1);
        navigation.cliffVertexKeys.resize(6);
        navigation.materialBuffers.fill(0);
        terrain = std::make_unique<RetailHeightTerrain>(mesh, navigation);
        // Two triangles in each buffer: offset 0 centre (100/3, 100/3, 10), offset 3 centre (3100/3, 100/3, 10).
        destinationMesh.positions = {{0, 0, 10}, {100, 0, 10}, {0, 100, 10}, {1000, 0, 10}, {1100, 0, 10}, {1000, 100, 10}};
        destinationMesh.buffers.resize(8);
        destinationNavigation.buffers.resize(8);
        for (std::size_t b = 0; b < 8; ++b) {
            destinationMesh.buffers[b].indices = {0, 1, 2, 3, 4, 5};
            auto &data = destinationNavigation.buffers[b];
            for (std::size_t i = 0; i < 8; ++i)
                data.neighbors[i].assign(2, std::uint16_t(i < 6 ? UINT16_MAX : 0));
            data.roadFlags.resize(2);
            data.overlaps.resize(2);
            destinationNavigation.materialBuffers[b] = static_cast<std::uint32_t>(b);
        }
        destinationNavigation.cliffVertexKeys.resize(destinationMesh.positions.size() * 2);
        destinationTerrain = std::make_unique<RetailHeightTerrain>(destinationMesh, destinationNavigation);
        destinations = std::make_unique<RetailRandomPosition>(*destinationTerrain, random);
        playerHost.rig = this;
    }
    ~Rig() {
        lifetime.tearingDown = true;
        gom.destroyLists();
    }
    template <class T> T &adopt(std::shared_ptr<T> object, const std::string &name, std::int32_t list) {
        lifetime.owned[object.get()] = {name, object};
        gom.add(*object, list);
        return *object;
    }
    RetailLevelObject &plain(const std::string &name, std::int32_t list) {
        return adopt(std::make_shared<RetailLevelObject>(level), name, list);
    }
    TestCheckpoint &checkpoint(const std::string &name, std::int32_t list) {
        auto &cp = adopt(std::make_shared<TestCheckpoint>(kinds), name, list);
        cp.log = &log;
        return cp;
    }
    // NPC / Vehicle objects are never destroyed (their D2 reaches the strict K17 / K08 owners).
    TestNpc &npc(std::int32_t list) {
        auto &owned = *new std::shared_ptr<TestNpc>(std::make_shared<TestNpc>(npcWorld));
        gom.add(*owned, list);
        return *owned;
    }
    RetailVehicle &vehicle(std::int32_t list) {
        auto &owned = *new std::shared_ptr<RetailVehicle>(std::make_shared<RetailVehicle>(level, *world, vehicleHost));
        gom.add(*owned, list);
        return *owned;
    }
    RetailPlayerObject &player() {
        if (!playerObject) {
            auto *weapons = new RetailWeaponManager(ammo, weaponObjects, weaponHost, weaponManagerHost);
            auto *world9 = new RetailPlayerWorld{character, playerGlobals, playerHost, *weapons, playerContext,
                                                 playerOwner, factions};
            auto &owned = *new std::shared_ptr<RetailPlayerObject>(std::make_shared<RetailPlayerObject>(*world9, *world));
            playerObject = owned.get();
        }
        return *playerObject;
    }
};
std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}

RetailSideMissionObject h(const RetailLevelObject &o) { return RetailWorldSideMissionWorld::handle(&o); }

// ------------------------------------------------------------------ spawnNPC 0x316385
void spawnAt() {
    const auto rows = section("spawnAt");
    require(rows.size() == 20, "oracle: two spawnNPC cases");
    for (std::size_t c = 0; c < 2; ++c) {
        const std::vector<std::string> expected(rows.begin() + 10 * c, rows.begin() + 10 * (c + 1));
        // case <metatype> <behavior> <x> <y> <z> <region> <surface> <height>
        const bool first = c == 0;
        const std::array<float, 3> position = first ? std::array<float, 3>{100.5f, 200.25f, 7.0f}
                                                    : std::array<float, 3>{-1500.75f, 300.0f, -2.5f};
        const std::uint16_t region = first ? 3 : 0, surface = first ? 12 : 65535;
        const float height = first ? 42.5f : -11.125f;
        const std::int32_t metatype = first ? -1 : 27, behavior = first ? -1 : 2;
        require(expected[0] == "case " + std::to_string(metatype) + " " + std::to_string(behavior) + " " + v3(position) +
                                   " " + std::to_string(region) + " " + std::to_string(surface) + " " + g(height),
                "oracle case " + expected[0]);
        require(expected[1] == "spawnNPC " + std::to_string(metatype) + " " + std::to_string(behavior) + " -1",
                "oracle: spawnNPC(metatype, behavior, -1) 0x316215 first");
        Rig rig;
        rig.tables.category[0x31] = 5;
        auto &probe = rig.adopt(std::make_shared<SpawnProbe>(rig.level, rig.log), "npc", 0);
        rig.physics.expected = &probe;
        rig.physics.result = height;
        const auto before = rig.gom.typeCount(5);
        auto &result = retailGameObjectManagerPlaceSpawnedNpc(probe, rig.gom, rig.physics, rig.tables, position, region,
                                                              surface);
        if (rig.gom.typeCount(5) == before + 1)
            rig.log.push_back("AddGameObjectOfType 5");
        rig.log.push_back(&result == &probe ? "return npc" : "return ?");
        const std::vector<std::string> tail(expected.begin() + 2, expected.end());
        require(rig.log == tail, "spawnNPC 0x316385 order and arguments (case " + std::to_string(c) + ")");
    }
    // The whole method needs s_gom (CreateGameObjectFromMetatype through SpawnGameObject).
    Rig rig;
    require(mentions(rejection([&] { rig.host.spawnNpc(-1, -1, {0, 0, 0}, 0, 0); }), "NULL GameObjectManager::s_gom"),
            "spawnNPC before GameObjectManager::Setup throws");
    require(mentions(rejection([&] { rig.host.createGameObject(27); }), "NULL GameObjectManager::s_gom"),
            "CreateGameObjectFromMetatype before GameObjectManager::Setup throws");
}

// ------------------------------------------------------------------ playerVehicle (GetPlayer vt+0x1c)
void playerVehicle() {
    require(section("playerVehicle") == std::vector<std::string>{"GetPlayer", "GetPlayer vt+0x1c", "state 1"},
            "oracle: SideMission::update reads GetPlayer() vt+0x1c and returns on NULL");
    Rig rig;
    require(mentions(rejection([&] { rig.host.playerVehicle(); }), "PlayerTest::GetPlayer() is NULL"),
            "playerVehicle without the step-9 Player throws");
    auto &player = rig.player();
    require(rig.host.playerVehicle() == 0, "PlayerTest::getVehicle NULL -> 0");
    auto &taxi = rig.vehicle(0);
    rig.seats.map[rig.playerHost.seat.get()] = &taxi;
    player.setVehicleWord(testWord("taxi"));
    require(rig.host.playerVehicle() == h(taxi), "PlayerTest::getVehicle -> the K20 Vehicle of the seat");
    // Update with no vehicle: the ported SideMission::update returns after updateTimer.
    Probe mission(rig.log);
    player.setVehicleWord({});
    mission.start(rig.host);
    rig.log.clear();
    mission.update(rig.host, 16);
    require(rig.log.empty() && mission.fields().activeState == 1, "SideMission::update with no vehicle returns");
}

// ------------------------------------------------------------------ isInCheckpointRange (+0x54)
void inRange() {
    const auto rows = section("inRange");
    require(rows.size() == 6, "oracle: six isInCheckpointRange rows");
    Rig rig;
    Probe mission(rig.log);
    auto &cp = rig.checkpoint("checkpoint", 2);
    for (const auto &row : rows) {
        int radius;
        float c[3], p[3];
        int result;
        char calls[32];
        require(std::sscanf(row.c_str(), "radius %d cp %f %f %f pos %f %f %f calls %31s -> %d", &radius, &c[0], &c[1],
                            &c[2], &p[0], &p[1], &p[2], calls, &result) == 9,
                "oracle row " + row);
        cp.setRadius(radius);
        cp.setPosition({c[0], c[1], c[2]});
        require(rig.host.checkpointRadius(h(cp)) == radius, "Checkpoint +0x54 radius");
        require(rig.host.position(h(cp)) == std::array<float, 3>{c[0], c[1], c[2]}, "vt+0x30 GetPosition");
        const bool native = Probe::isInCheckpointRange(rig.host, {p[0], p[1], p[2]}, h(cp));
        require(native == (result != 0), "isInCheckpointRange: " + row);
    }
    auto &plain = rig.plain("plain", 2);
    require(mentions(rejection([&] { rig.host.checkpointRadius(h(plain)); }), "not a native Checkpoint"),
            "Checkpoint +0x54 of a non-Checkpoint throws");
}

// ------------------------------------------------------------------ removeCheckpoint
void removeCheckpoint() {
    Rig rig;
    Probe mission(rig.log);
    auto &cp = rig.checkpoint("checkpoint", 2);
    RetailSideMissionObject slot = h(cp);
    Probe::removeCheckpoint(rig.host, slot);
    rig.log.push_back("slot " + std::to_string(slot));
    rig.log.push_back("null calls 0 slot 0");
    Probe::removeCheckpoint(rig.host, slot);
    require(rig.log == section("removeCheckpoint"), "removeCheckpoint: displayOnMinimap, vt+0x78, s_gom vt+0xc");
    require(rig.lifetime.owned.empty() && rig.gom.first(2) == nullptr, "RemoveAndDestroy destroyed the Checkpoint");
}

// ------------------------------------------------------------------ SideMission::stop (passenger)
// The fixtures have no Character::s_timelineController (RetailActorAnimationGlobals) and no NPC weapon:
// the passenger's current animation (+124) is stored directly.
void stop() {
    const auto rows = section("stop");
    require(rows.size() == 19, "oracle: two stop cases");
    const auto expectedFor = [&](bool current163) {
        std::vector<std::string> expected;
        bool in = false;
        for (const auto &row : rows) {
            if (row.rfind("case ", 0) == 0) {
                in = row == std::string("case current163=") + (current163 ? "1" : "0");
                continue;
            }
            if (in)
                expected.push_back(row);
        }
        return expected;
    };
    // current163: Remove / Add, then vt+0xa0 setAnimation(-1, 1.0f, false, false, false) and vt+0xa8 die(false).
    {
        require(expectedFor(true) == std::vector<std::string>{"unlockFrozenScripts", "s_gom vt+0x8 passenger flags 0x91",
                                                              "Add passenger 0", "isCurrentAnimation passenger 163",
                                                              "passenger vt+0xa0 -1 1 0 0 0", "passenger vt+0xa8 0",
                                                              "clean", "setText 15 0"},
                "oracle: stop with the passenger in animation 163");
        Rig rig;
        auto &passenger = rig.npc(2);
        passenger.storeFlags4(0x11);
        passenger.movementState().animation.animation = 163;
        Probe mission(rig.log);
        mission.setPassenger(h(passenger));
        mission.start(rig.host);
        rig.log.clear();
        mission.stop(rig.host, false);
        require(rig.log == Log{"unlockFrozenScripts", "passenger vt+0xa8 0", "clean", "setText 15 0"},
                "stop(current163): vt+0xa8 NPC::die(false) between unlockFrozenScripts and clean");
        require(passenger.flags() == 0x91u && passenger.objectList() == &rig.gom.getObjectList(0) &&
                    rig.gom.first(0) == &passenger,
                "LevelObject +4 |= 0x80, GameObjectManager::Remove then Add(passenger, 0)");
        // vt+0xa0 setAnimation(-1, ...): the animation request -1 is accepted without a timeline.
        require(passenger.isCurrentAnimation(-1), "vt+0xa0 setAnimation(-1, 1.0f, false, false, false)");
    }
    // otherwise: goToIdle, removeAI, addAI(1). Character::goToIdle 0x2f1cfd's getSpecificAnimation(165)
    // reads the NPC's weapon, which the fixture NPC has none of (the original NULL dereference): the
    // stop reaches it after Remove / Add, and removeAI / addAI(1) are then run as the next two statements.
    {
        require(expectedFor(false) == std::vector<std::string>{"unlockFrozenScripts", "s_gom vt+0x8 passenger flags 0x91",
                                                               "Add passenger 0", "isCurrentAnimation passenger 163",
                                                               "goToIdle passenger", "removeAI passenger",
                                                               "addAI passenger 1", "clean", "setText 15 0"},
                "oracle: stop with the passenger in another animation");
        Rig rig;
        auto &passenger = rig.npc(2);
        passenger.storeFlags4(0x11);
        Probe mission(rig.log);
        mission.setPassenger(h(passenger));
        mission.start(rig.host);
        rig.host.addAi(h(passenger), 1); // the AI the passenger had (removeAI's first match)
        const auto &controllers = rig.ai.manager().npcControllers();
        require(controllers.size() == 1, "addAI(passenger, 1) builds one controller (category 0)");
        rig.log.clear();
        const auto why = rejection([&] { mission.stop(rig.host, false); });
        require(mentions(why, "getSpecificAnimation") && rig.log == Log{"unlockFrozenScripts"},
                "stop: Character::goToIdle reached after Remove / Add: " + why);
        require(passenger.flags() == 0x91u && rig.gom.first(0) == &passenger,
                "LevelObject +4 |= 0x80, Add(passenger, 0) before goToIdle");
        rig.host.removeAi(h(passenger));
        require(controllers.empty(), "AIManager::removeAI(passenger) deleted its controller");
        rig.host.addAi(h(passenger), 1);
        // A new controller (the list was emptied above; its allocation may reuse the deleted one's address).
        require(controllers.size() == 1 && rig.log == Log{"unlockFrozenScripts", "K21 npc view", "K21 npc view"},
                "AIManager::addAI(passenger, 1) over the passenger's K21 AI view");
    }
}

// ------------------------------------------------------------------ the s_gom paths
// The derived creators of CreateGameObjectFromMetatype: the K39 fixtures reach only the basic LevelObject.
struct StrictCreators final : RetailGameObjectFactory {
    [[noreturn]] static void no(const char *what) { throw std::logic_error(std::string(what) + " (not reached)"); }
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld &, RetailVehicleRecord) override { no("Vehicle"); }
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld &, RetailWeaponRecord) override { no("Weapon"); }
    std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld &, RetailNpcRecord) override { no("NPC"); }
    std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld &, RetailCheckpointRecord) override {
        no("Checkpoint");
    }
    std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld &, RetailCheckpointRecord) override { no("Shop"); }
    std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld &, RetailSceneCameraRecord) override {
        no("SceneCamera");
    }
    std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld &, RetailMarkerRecord) override {
        no("Transformation");
    }
    std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld &, RetailRocketRecord) override { no("Rocket"); }
    std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld &, RetailPathRecord) override { no("Path"); }
    std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld &, RetailItemRecord) override { no("Item"); }
    void createSpawnPoint(RetailLevelObjectWorld &, RetailSpawnPointRecord) override { no("SpawnPoint"); }
};

// One basic metatype record (the Structs::Basic stream CreateGameObjectFromMetatype reads; big-endian words),
// tagged -2 so the manager builds a basic LevelObject: name "cp_basic", flags 1, list 2, no scene.
CityMetatypeRecord basicRecord() {
    std::vector<unsigned char> out;
    const auto i = [&](std::int32_t v) {
        for (int s = 24; s >= 0; s -= 8)
            out.push_back(static_cast<unsigned char>(static_cast<std::uint32_t>(v) >> s));
    };
    const auto str = [&](const std::string &v) {
        i(static_cast<std::int32_t>(v.size()));
        out.insert(out.end(), v.begin(), v.end());
    };
    i(-2);
    str("cp_basic");
    i(1);
    i(2);
    i(0x77);
    i(-1);
    str("");
    str("");
    i(3);
    for (int k = 0; k < 9; ++k)
        i(k < 6 ? 10 * k : 100);
    CityMetatypeRecord r;
    r.type = -2;
    r.name = "cp_basic";
    r.sourceNameLength = 8;
    r.encoded = std::move(out);
    return r;
}

void managerPaths() {
    Rig rig;
    rig.metatypes.records.push_back(basicRecord());
    StrictCreators creators;
    RetailGameObjectManager manager{{rig.tables, rig.metatypes, rig.pools, rig.graph, rig.targets, rig.targets,
                                     rig.gameFactory, creators}};
    rig.manager = &manager;
    // CreateGameObjectFromMetatype 0x315969: the manager's own object, Loaded and never Added.
    const auto created = rig.host.createGameObject(0);
    auto &object = rig.host.object(created, "test");
    require(manager.owns(object) && object.cachedMetatype() == 0 && std::string(object.name()) == "cp_basic" &&
                !object.linked(),
            "CreateGameObjectFromMetatype 0x315969 creates (not Adds) the metatype's object");
    // spawnNPC 0x316385 over K21 spawnNPC(metatype, behavior, -1) 0x316215 = SpawnGameObject 0x315a15 (an
    // explicit metatype draws nothing): the object is Added to its list (+40) with its name released, then
    // vt+0x18 OnSpawn (+4 |= 0x81) and vt+0x40 SetPosition (no scene: no-op) run; vt+0x30 GetPosition is the
    // original's NULL scene dereference on this scene-less fixture.
    const auto owned = manager.ownedCount();
    require(mentions(rejection([&] { rig.host.spawnNpc(0, 1, {1.0f, 2.0f, 3.0f}, 3, 12); }),
                     "LevelObject position requires its current scene"),
            "spawnNPC 0x316385 reaches vt+0x30 GetPosition of the spawned object");
    require(manager.ownedCount() == owned + 1, "spawnNPC created one object");
    auto *spawned = manager.lists().first(2);
    auto *level = dynamic_cast<RetailLevelObject *>(spawned);
    require(level && level != &object && level->cachedMetatype() == 0 && level->name() == nullptr &&
                (level->flags() & 0x81u) == 0x81u && rig.log.empty(),
            "SpawnGameObject Added it to list 2 and released its name; OnSpawn set +4 0x81; no PhysicAttributes call");
}

// ------------------------------------------------------------------ the other K39 rows
void rows() {
    Rig rig;
    // GameObjectManager::GetFirst + LevelObject +0xc, s_type[+0x24], GetMetatype, LevelObject +4.
    auto &a = rig.plain("a", 2);
    auto &b = rig.checkpoint("b", 2);
    rig.plain("c", 0);
    require(rig.host.gameObjects(2) == std::vector<RetailSideMissionObject>{h(a), h(b)}, "GetFirst(2) chain");
    require(rig.host.objectType(h(a)) == rig.tables.category[a.cachedMetatype()], "s_type[+0x24]");
    rig.metatypes.records.resize(3);
    rig.metatypes.records[2].type = 6;
    rig.metatypes.records[2].name = "cp_taxi";
    rig.metatypes.records[2].sourceNameLength = 7;
    rig.tables.category[2] = 6; // GetMetatype caches the index in +0x24
    a.setName("cp_taxi");
    require(rig.host.metatype(h(a)) == 2, "GetMetatype 0x316a51 (the catalogue index of the name)");
    require(rig.host.objectFlags(h(a)) == a.flags(), "LevelObject +4");
    // vt+0x74 / vt+0x78 on a LevelObject (no pool, no scene): flags4 |= 3, then &= ~3 (LevelObject::disable).
    rig.host.enable(h(a));
    require((a.flags() & 3u) == 3u, "vt+0x74 enable");
    rig.host.disable(h(a));
    require((a.flags() & 1u) == 0u, "vt+0x78 disable");
    // vt+0x40 SetPosition on the Checkpoint (its stored position).
    rig.host.setPosition(h(b), {1.0f, 2.0f, 3.0f});
    require(rig.host.position(h(b)) == std::array<float, 3>{1.0f, 2.0f, 3.0f}, "vt+0x40 / vt+0x30");
    // Remove (vt+0x8) / Add 0x31502d.
    rig.host.removeObject(h(a));
    require(rig.host.gameObjects(2) == std::vector<RetailSideMissionObject>{h(b)}, "GameObjectManager::Remove");
    rig.host.addObject(h(a), 0);
    require(a.objectList() == &rig.gom.getObjectList(0), "GameObjectManager::Add(object, 0)");
    // The LevelObject +4 store (str [obj, #4]) on any kind: RetailLevelObject::storeFlags4.
    rig.host.setObjectFlags(h(a), 0x80);
    require(a.flags() == 0x80u && rig.host.objectFlags(h(a)) == 0x80u, "LevelObject +4 store on a LevelObject");
    // PlayerTest::addCash 0x301389: the K30 host.
    rig.log.clear();
    rig.host.addCash(750, 3000);
    require(rig.log == Log{"PlayerTest::addCash 750 3000"}, "addCash -> K30 PlayerTest::addCash");
    // Vehicle rows.
    auto &taxi = rig.vehicle(0);
    require(!rig.host.immobilized(h(taxi)), "Vehicle +1006");
    rig.host.stopVehicle(h(taxi)); // Vehicle::Stop 0x309ead: a disabled Vehicle returns at once
    // Vehicle::immobilize 0x30a231 / mobilize 0x30a3e5: RetailVehicle::immobilize / mobilize (OG-252). With
    // blocking commands skipped only Stop runs (+1006 unchanged); otherwise the three bodies are dereferenced,
    // NULL on this unloaded Vehicle (the original's NULL dereference throws, naming each original).
    rig.vehicleHost.skipped = true;
    rig.vehicleHost.asked = 0;
    rig.host.immobilize(h(taxi));
    require(rig.vehicleHost.asked == 1 && !rig.host.immobilized(h(taxi)),
            "Vehicle::immobilize: areBlockingCommandsSkipped, then Stop only");
    rig.host.mobilize(h(taxi));
    require(rig.vehicleHost.asked == 2 && !rig.host.immobilized(h(taxi)),
            "Vehicle::mobilize: areBlockingCommandsSkipped, then Stop only");
    rig.vehicleHost.skipped = false;
    require(mentions(rejection([&] { rig.host.immobilize(h(taxi)); }), "Vehicle::immobilize 0x30a231 dereferences"),
            "Vehicle::immobilize reaches RetailVehicle::immobilize's body reads");
    require(mentions(rejection([&] { rig.host.mobilize(h(taxi)); }), "Vehicle::mobilize 0x30a3e5 dereferences"),
            "Vehicle::mobilize reaches RetailVehicle::mobilize's body reads");
    require(rig.vehicleHost.asked == 4, "both read areBlockingCommandsSkipped");
    rig.vehicleHost.skipped = true;
    require(mentions(rejection([&] { rig.host.immobilize(h(a)); }), "not a native Vehicle"),
            "Vehicle::immobilize on a non-Vehicle throws");
    require(mentions(rejection([&] { rig.host.stopVehicle(h(a)); }), "not a native Vehicle"),
            "Vehicle::Stop on a non-Vehicle throws");
    // PhysicAttributes::GetRandomDestination 0x31aa5d: RetailRandomPosition::randomDestination over the
    // two-triangle-per-material terrain and the shared stream (one lrand48 roll), against the same query on a
    // second stream with the same seed. Origin (0, 0, 0): [0, 1200] holds the first centre (offset 0);
    // [500, 2000] only the second (offset 3); both answers change if minimum and maximum were exchanged.
    for (const auto &[minimum, maximum, offset] :
         {std::tuple{0.f, 1200.f, std::uint16_t(0)}, std::tuple{500.f, 2000.f, std::uint16_t(3)}}) {
        RetailRandom48 expectedStream;
        expectedStream.srand48(0x2271);
        rig.random.srand48(0x2271);
        RetailRandomPosition expectedQuery(*rig.destinationTerrain, expectedStream);
        std::uint16_t expectedSurface = 77, surface = 77;
        const RetailSideMissionVector expected =
            expectedQuery.randomDestination(0, expectedSurface, {0, 0, 0}, minimum, maximum);
        const RetailSideMissionVector destination = rig.host.randomDestination(0, surface, {0, 0, 0}, minimum, maximum);
        require(destination == expected && surface == expectedSurface && surface == offset,
                "GetRandomDestination: RetailRandomPosition::randomDestination's triangle and centre");
        const float x = offset ? 3100.f / 3.f : 100.f / 3.f;
        require(std::abs(destination[0] - x) < 1e-3f && std::abs(destination[1] - 100.f / 3.f) < 1e-3f &&
                    destination[2] == 10.f,
                "GetRandomDestination returns the chosen triangle's centre");
        require(rig.random.state() == expectedStream.state(), "GetRandomDestination consumes one shared lrand48 roll");
    }
    // The passenger NPC.
    auto &npc = rig.npc(0);
    rig.log.clear();
    rig.host.setObjectFlags(h(npc), 0x5);
    require(npc.flags() == 0x5u, "LevelObject +4 store on the NPC (RetailNpc::storeFlags4)");
    // OG-349: Character::show 0x2f4659 is RetailCharacter::show: +4 |= 2, then (not the Player, no +188 seat)
    // objectList Remove and GameObjectManager::Add(this, 0).
    rig.host.show(h(npc));
    require(npc.flags() == 0x7u && npc.objectList() == &rig.gom.getObjectList(0), "Character::show (+4 |= 2, list 0)");
    rig.host.getOutOfVehicle(h(npc), false, false);
    rig.host.die(h(npc), true);
    require(rig.log == Log{"Character::getOutOfVehicle 0 0", "passenger vt+0xa8 1"},
            "Character::getOutOfVehicle (K17), vt+0xa8 NPC::die");
    require(mentions(rejection([&] { rig.host.setAnimation(h(npc), 181, 1.0f, true, false, false); }),
                     "s_timelineController"),
            "vt+0xa0 Character::setAnimation reaches the native Character (no timeline in the fixtures)");
    npc.movementState().animation.animation = 181;
    require(rig.host.isCurrentAnimation(h(npc), 181) && !rig.host.isCurrentAnimation(h(npc), 163),
            "Character::isCurrentAnimation (+124)");
    rig.host.hide(h(npc));
    require((npc.flags() & 2u) == 0 && npc.objectList() == &rig.gom.getObjectList(2), "Character::hide (+4, list 2)");
    rig.host.removeCollisions(h(npc));
    rig.host.resetCollisions(h(npc));
    // Character::turnToward 0x2f3e99 reaches the native heading code: its first statement is vt+0x30
    // GetPosition (0x2f3eac), whose scene read is the original NULL dereference on this scene-less NPC.
    const auto turned = rejection([&] { rig.host.turnToward(h(npc), {10.0f, 20.0f, 0.0f}); });
    require(mentions(turned, "LevelObject position requires its current scene"),
            "Character::turnToward reaches RetailCharacter::turnToward: " + turned);
    require(mentions(rejection([&] { rig.host.turnToward(h(a), {0, 0, 0}); }), "not a native Character"),
            "Character::turnToward on a non-Character throws");
    rig.log.clear();
    require(mentions(rejection([&] { rig.host.goToVehicle(h(npc), h(taxi), false, true, true, false); }), "K20"),
            "NPC::goToVehicle reaches the K20 RetailNpcVehicle of the Vehicle");
    require(rig.log == Log{"K20 npcVehicle"}, "NPC::goToVehicle asks K20 for the Vehicle view");
    require(mentions(rejection([&] { rig.host.goToIdle(h(a)); }), "not a native Character"),
            "Character rows on a non-Character throw");
    require(mentions(rejection([&] { rig.host.removeAi(h(a)); }), "not a native NPC"), "removeAI on a non-NPC throws");
    // NULL and foreign handles.
    require(mentions(rejection([&] { rig.host.position(0); }), "NULL LevelObject"), "NULL handle throws");
    rig.withLists = false;
    require(mentions(rejection([&] { rig.host.gameObjects(2); }), "NULL GameObjectManager::s_gom"),
            "GetFirst before GameObjectManager::Setup throws");
}
} // namespace

int main() {
    try {
        spawnAt();
        playerVehicle();
        inRange();
        removeCheckpoint();
        stop();
        managerPaths();
        rows();
    } catch (const std::exception &e) {
        std::cerr << "world_host_side_mission_world: " << e.what() << '\n';
        return 1;
    }
    std::cout << "world_host_side_mission_world: ok\n";
    return 0;
}
