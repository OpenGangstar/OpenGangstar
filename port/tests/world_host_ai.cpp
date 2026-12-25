// OG-209 (K21): RetailWorldAi, the AIManager owner, and the production AI hosts (world_host_ai.h).
// world_host_ai_original.inc is the original ARM code run under unicorn
// (port/build/og209/og209_oracle.py): AIManager::getInstance 0x2dbae9 (the guarded first-call
// AIManager() 0x340129 and its four attaches), AIManager::addAI(Vehicle*) 0x340305 / addAI(NPC*)
// 0x340455 (controller, transition table, state, the cop onEvent, list), removeAI 0x340671 /
// 0x3407e5, GameObjectManager::spawnNPC 0x316215, GameObjectManager::spawnNPCInVehicle 0x316331,
// Vehicle::setDriver 0x308e49, Character::isPlayer 0x2f1999, ScriptManager::isInCinematic
// 0x33d04d and ISceneNode::isVisible 0x272881. The test runs the production owner against those
// rows and checks every K21 method's binding to its native owner or its other-cluster dependency.
#include "world_host_ai.h"

#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_actor_graph.h"
#include "retail_character.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"
#include "retail_weapon_manager.h"
#include "world_session_strict_hosts.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_ai_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> bool rejected(F f) {
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}
std::vector<std::string> section(const char *name) {
    std::vector<std::string> out;
    for (const auto &l : oracle)
        if (std::strcmp(l.section, name) == 0)
            out.emplace_back(l.line);
    return out;
}
bool has(const char *name, const std::string &line) {
    for (const auto &l : section(name))
        if (l == line)
            return true;
    return false;
}

// ---- LevelObject world (genuine owners, test-owned lock/highlight).
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K21 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K21 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t now = 0;
    std::uint32_t getRealTime() override { return now; }
};
struct Scripted final : RetailRandomPositionSource {
    std::vector<std::int32_t> draws;
    std::int32_t lrand48() override {
        if (draws.empty())
            throw std::logic_error("unscripted lrand48 draw");
        const auto v = draws.front();
        draws.erase(draws.begin());
        return v;
    }
};

// ---- the other-cluster dependencies, recording.
struct Calls {
    std::vector<std::string> lines;
    void add(std::string line) { lines.push_back(std::move(line)); }
};
struct Characters final : RetailWorldAiCharacterCallees {
    Calls &calls;
    explicit Characters(Calls &c) : calls(c) {}
    RetailNpcCombatContext combat(RetailNpc &) override { throw std::logic_error("K17 combat context (recorded)"); }
    void show(RetailNpc &) override { calls.add("Character::show"); }
    void getOutOfVehicle(RetailNpc &, bool a, bool b) override {
        calls.add("Character::getOutOfVehicle " + std::to_string(a) + " " + std::to_string(b));
    }
};
struct NpcVehicles final : RetailWorldAiSeats {
    Calls &calls;
    explicit NpcVehicles(Calls &c) : calls(c) {}
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) override {
        calls.add("K20 npcVehicle");
        return nullptr;
    }
};
struct Seats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override { throw std::logic_error("no seat in the K21 fixtures"); }
};
struct Attributes final : RetailWorldAiVehicleAttributes {
    RetailHeightController &heightController(RetailVehiclePhysicAttributes &) override {
        throw std::logic_error("K45 controller (not reached)");
    }
};
struct Sight final : RetailWorldAiSight {
    Calls &calls;
    explicit Sight(Calls &c) : calls(c) {}
    bool canSeeLevelObject(RetailLevelObject &, RetailLevelObject &, RetailAiPoint &point) override {
        calls.add("canSeeLevelObject");
        point = {1.0f, 2.0f, 3.0f};
        return true;
    }
};
struct Sound final : RetailWorldAiSound {
    std::vector<std::int32_t> played;
    void playCombatSfx(std::int32_t id) override { played.push_back(id); }
};
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *who = nullptr;
    RetailCharacter *player() override { return who; }
};

// ---- the AI views of the addAI / removeAI rows: lenient (recording) NPC and Vehicle.
struct LenientNpc final : RetailAiNpc {
    RetailAiObject self;
    std::int32_t category;
    std::uint32_t flags = 0, movement = 0;
    std::vector<std::string> log;
    LenientNpc(RetailAiObject o, std::int32_t c) : self(o), category(c) {}
    RetailAiObject object() override { return self; }
    std::uint32_t &flags356() override { return flags; }
    std::int32_t category428() override { return category; }
    std::uint32_t flags4() override { return 0; }
    std::uint32_t &movementFlags() override { return movement; }
    RetailAiObject target() override { return nullptr; }
    RetailAiPoint searchOrigin() override { return {}; }
    std::array<float, 4> rotation372() override { return {0, 0, 0, 1}; }
    void goToNextPoint(bool) override { log.push_back("goToNextPoint"); }
    void wait(std::int32_t) override { log.push_back("wait"); }
    void goToLocation(const RetailAiPoint &) override { log.push_back("goToLocation"); }
    void runToLocation(const RetailAiPoint &) override { log.push_back("runToLocation"); }
    void setTarget(RetailAiObject) override { log.push_back("setTarget"); }
    void attackTarget(RetailAiObject) override { log.push_back("attackTarget"); }
    void goToVehicle(RetailAiObject, bool, bool, bool, bool) override { log.push_back("goToVehicle"); }
    void clearOnAlert() override { log.push_back("clearOnAlert"); }
    void freeze() override { log.push_back("freeze"); }
    void flee(const RetailAiPoint &) override { log.push_back("flee"); }
    void goToIdle() override { log.push_back("goToIdle"); }
    bool canSeeLevelObject(RetailAiObject, RetailAiPoint &) override { return false; }
    void setRotation(const std::array<float, 4> &) override { log.push_back("setRotation"); }
    std::int32_t weaponType() override { return 0; }
    RetailAiPoint position() override { return {}; }
    RetailAiPoint nextRandomPos(std::int32_t, std::int32_t, const RetailAiPoint &p) override { return p; }
    bool isEnabled() override { return true; }
    void enable() override { log.push_back("enable"); }
    void disable() override { log.push_back("disable"); }
    bool sceneVisible() override { return false; }
    void show() override { log.push_back("show"); }
    void getOutOfVehicle(bool, bool) override { log.push_back("getOutOfVehicle"); }
};
struct LenientVehicle final : RetailAiVehicle {
    RetailAiObject self;
    std::int32_t kind;
    std::uint32_t flags = 0;
    RetailAiObject target = nullptr;
    LenientVehicle(RetailAiObject o, std::int32_t k) : self(o), kind(k) {}
    RetailAiObject object() override { return self; }
    std::int32_t kind240() override { return kind; }
    std::uint32_t &flags344() override { return flags; }
    RetailAiObject aiTarget() override { return target; }
    void setAiTarget(RetailAiObject t) override { target = t; }
    float unknown188() override { return 0; }
    float unknown780Value() override { return 0; }
    void setAiSpeed(float) override {}
    RetailAiNpc *driver() override { return nullptr; }
    void setDriver(RetailAiNpc *) override {}
    RetailAiPoint position() override { return {}; }
    RetailAiPoint nextRandomPos(std::int32_t, std::int32_t, const RetailAiPoint &p) override { return p; }
    const RetailNpcPath *pathToFollow() override { return nullptr; }
    void setCurrentWaypoint(std::int32_t) override {}
    bool isLoopingOnPathToFollow() override { return false; }
    void wait(std::int32_t) override {}
    void freeze() override {}
    void driveToLocation(const RetailAiPoint &, bool) override {}
    void flee(const RetailAiPoint &) override {}
    void clearOnAlert() override {}
    void stopSiren() override {}
};

struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K21 fixtures"); }
};
struct TestNpc final : RetailNpc {
    using RetailNpc::RetailNpc;
};
struct Receiver final : RetailEventReceiver {
    std::vector<std::string> seen;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        const auto *ai = dynamic_cast<const RetailAiEvent *>(&event);
        seen.push_back(std::to_string(event.eventId()) + " " + (ai ? std::to_string(ai->value()) : "-"));
        subject = ai ? ai->subject() : nullptr;
    }
    RetailAiObject subject = nullptr;
};

// The Player (PlayerTest(b2World*) 0x303701) over test-owned K03 / K04 owners: GuardController
// and the PlayerTest reads need GetPlayer().
struct Rig;
struct PlayerHost final : StrictPlayerObjectHost,
                          RetailPlayerTargetHost,
                          RetailPlayerTargetCamera,
                          RetailPlayerTargetLock {
    Rig *rig = nullptr;
    std::int32_t realTime() override { return 0; }
    bool isInCinematic() override { return false; } // PlayerTest::getVehicle's ScriptManager test
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &owner) override;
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

struct Rig {
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    Calls calls;
    Characters characters{calls};
    NpcVehicles npcVehicles{calls};
    Seats seats;
    PlayerHost playerHost;
    RetailPlayerObject *playerObject = nullptr;
    RetailPlayerGlobals playerGlobals;
    RetailFactions factions;
    RetailPhysicsOwnerState playerOwner{8, 0, 0, 0};
    NoWeapons weaponObjects;
    StrictWeaponHost weaponHost;
    StrictWeaponManagerHost weaponManagerHost;
    Attributes attributes;
    Sight sight{calls};
    Sound sound;
    RetailEventManager events;
    RetailRandom48 random;
    RetailWantedLevelManager wanted;
    std::int32_t processed = 0;
    bool cinematic = false;
    // Character / NPC owners.
    RetailCharacterGlobals characterGlobals;
    CharacterHost characterHost;
    std::int32_t playerContext = 0;
    RetailWeaponAmmo ammo{playerContext};
    StrictWeaponReloadSound reloadSound;
    RetailNpcGlobals npcGlobals;
    StrictNpcHost npcHost;
    RetailCharacterWorld character{level, characterGlobals, characterHost, random, ammo, reloadSound};
    RetailNpcWorld npcWorld{character, npcGlobals, npcHost};
    // A one-triangle terrain and world for the NPC's PhysicAttributes (its physics identity).
    CityMesh mesh;
    CityNavigation navigation;
    std::unique_ptr<RetailHeightTerrain> terrain;
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked objects
    RetailPhysicsOwnerState npcOwner{5, 0, 0, 0};
    StrictVehicleHost vehicleHost;

    Rig() {
        tables.setup();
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
        // GetMetatype 0x316a51 of the driver NPC: catalogue index 77 by name.
        metatypes.records.resize(78);
        metatypes.records[77].type = 5;
        metatypes.records[77].name = "npc_driver";
        metatypes.records[77].sourceNameLength = 11;
    }
    RetailWorldAiOwners owners() {
        return RetailWorldAiOwners{[this]() -> RetailEventManager & { return events; },
                                   [this]() { return playerObject; },
                                   [this]() -> RetailWantedLevelManager & { return wanted; },
                                   [this]() { ++processed; },
                                   [this]() { return cinematic; },
                                   []() -> RetailGameObjectManager * { return nullptr; },
                                   [this]() -> RetailLevelObjectTables & { return tables; },
                                   []() -> RetailHeightTerrain * { return nullptr; },
                                   [this]() -> RetailScenePoolTimer & { return timer; },
                                   random,
                                   {characters, npcVehicles, seats,
                                    [this]() -> RetailPlayerObjectHost & { return playerHost; }, attributes,
                                    sight, sound}};
    }
    // GS3DStuff::load step 9's PlayerTest (never destroyed, as the objects below).
    RetailPlayerObject &player() {
        if (!playerObject) {
            playerHost.rig = this;
            auto *weapons = new RetailWeaponManager(ammo, weaponObjects, weaponHost, weaponManagerHost);
            auto *world9 = new RetailPlayerWorld{character, playerGlobals, playerHost, *weapons, playerContext,
                                                 playerOwner, factions};
            auto &owned = *new std::shared_ptr<RetailPlayerObject>(std::make_shared<RetailPlayerObject>(*world9, *world));
            playerObject = owned.get();
            characterHost.who = playerObject;
        }
        return *playerObject;
    }
    // Objects are never destroyed: their D2 reaches the strict K08 / K17 owners.
    std::shared_ptr<RetailLevelObject> &plain() {
        return *new std::shared_ptr<RetailLevelObject>(std::make_shared<RetailLevelObject>(level));
    }
    TestNpc &npc() {
        auto &owned = *new std::shared_ptr<TestNpc>(std::make_shared<TestNpc>(npcWorld));
        owned->adoptCharacterPhysics(std::make_unique<TestPhysics>(*terrain, *world, npcOwner));
        return *owned;
    }
    RetailVehicle &vehicle() {
        auto &owned = *new std::shared_ptr<RetailVehicle>(std::make_shared<RetailVehicle>(level, *world, vehicleHost));
        return *owned;
    }
};

std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}

const char *controllerClass(const RetailEventReceiver &c) {
    if (dynamic_cast<const RetailCopVehicleController *>(&c))
        return "CopVehicleController";
    if (dynamic_cast<const RetailVehicleController *>(&c))
        return "VehicleController";
    if (dynamic_cast<const RetailCivPassiveController *>(&c))
        return "CivPassiveController";
    if (dynamic_cast<const RetailCivAgressiveController *>(&c))
        return "CivAgressiveController";
    if (dynamic_cast<const RetailCopController *>(&c))
        return "CopController";
    if (dynamic_cast<const RetailGuardController *>(&c))
        return "GuardController";
    return "?";
}

// ------------------------------------------------------------------ AIManager::getInstance
void getInstance() {
    Rig rig;
    RetailWorldAi ai(rig.owners());
    require(!ai.managerBuilt() && rig.events.pendingAttachCount() == 0, "no AIManager before the first getInstance");
    require(has("getInstance", "first aim") && has("getInstance", "guard acquire=1 release=1 atexit=1"),
            "oracle: the first getInstance constructs the static once");
    auto &first = ai.manager();
    require(ai.managerBuilt() && rig.events.pendingAttachCount() == 4, "AIManager() 0x340129 attaches four ids");
    rig.events.refresh();
    std::vector<std::string> attaches;
    for (std::int32_t g = 0; g < rig.events.groupCount(); ++g)
        for (auto *r : rig.events.receivers(g))
            attaches.push_back("attach " + std::to_string(rig.events.groupEventId(g)) +
                               (r == static_cast<RetailEventReceiver *>(&first) ? " aim" : " ?"));
    std::vector<std::string> expected;
    for (const auto &l : section("getInstance"))
        if (l.rfind("attach", 0) == 0)
            expected.push_back(l);
    require(attaches == expected, "getInstance attaches 17, 18, 20, 21 with the manager, in order");
    auto &second = ai.manager();
    require(&second == &first && rig.events.pendingAttachCount() == 0 && has("getInstance", "second aim attaches=0"),
            "the second getInstance returns the same manager and attaches nothing");
    require(first.npcControllers().empty() && first.vehicleControllers().empty() &&
                has("getInstance", "lists 1 1 word20 0"),
            "AIManager() leaves both lists empty");
    // AIManager::clean 0x3406a9 (GS3DStuff::unload 0x2de944): the instance survives, detached.
    ai.clean();
    require(&ai.manager() == &first && rig.events.pendingDetachCount() == 4, "clean detaches the same instance");
}

// ------------------------------------------------------------------ AIManager::addAI
void addAi() {
    std::size_t rows = 0;
    for (const auto &line : section("addVehicle")) {
        Rig rig;
        rig.player();
        RetailWorldAi ai(rig.owners());
        int kind = 0, state = 0;
        char cls[64] = {}, table[64] = {}, events[32] = {};
        int st = 0, list = 0;
        if (std::sscanf(line.c_str(), "kind %d state %d -> %63s %63s %d events %31s list %d", &kind, &state, cls, table,
                        &st, events, &list) != 7) {
            require(std::sscanf(line.c_str(), "kind %d state %d -> none list %d", &kind, &state, &list) == 3,
                    "oracle row " + line);
            std::strcpy(cls, "none");
        }
        auto object = rig.plain();
        LenientVehicle view(object.get(), kind);
        ai.manager().addAI(view, static_cast<std::uint32_t>(state));
        const auto &controllers = ai.manager().vehicleControllers();
        require(static_cast<int>(controllers.size()) == list, "addAI(Vehicle*) list size: " + line);
        if (list) {
            const auto &c = *controllers.back();
            require(std::string(controllerClass(c)) == cls && &c.controlled() == &view,
                    "addAI(Vehicle*) controller: " + line + " (native " + controllerClass(c) + ")");
        }
        ai.clean();
        ++rows;
    }
    for (const auto &line : section("addNpc")) {
        Rig rig;
        rig.player();
        RetailWorldAi ai(rig.owners());
        int category = 0, state = 0, list = 0, st = 0;
        char cls[64] = {}, table[64] = {}, events[32] = {};
        const bool none = line.find("-> none") != std::string::npos;
        if (none)
            require(std::sscanf(line.c_str(), "category %d state %d -> none list %d", &category, &state, &list) == 3,
                    "oracle row " + line);
        else
            require(std::sscanf(line.c_str(), "category %d state %d -> %63s %63s %d events %31s list %d", &category,
                                &state, cls, table, &st, events, &list) == 7,
                    "oracle row " + line);
        auto object = rig.plain();
        LenientNpc view(object.get(), category);
        ai.manager().addAI(view, static_cast<std::uint32_t>(state));
        const auto &controllers = ai.manager().npcControllers();
        require(static_cast<int>(controllers.size()) == list, "addAI(NPC*) list size: " + line);
        if (none)
            require(line.find("AIManager was asked to addAI on an invalid AI Type: %i\\n' " + std::to_string(category)) !=
                        std::string::npos,
                    "oracle: the invalid-type printf (RetailWorldAiWorld::invalidAiType prints it)");
        else {
            const auto &c = *controllers.back();
            require(std::string(controllerClass(c)) == cls && &c.controlled() == &view,
                    "addAI(NPC*) controller: " + line + " (native " + controllerClass(c) + ")");
        }
        ai.clean();
        ++rows;
    }
    require(rows == section("addVehicle").size() + section("addNpc").size() && rows == 30, "every addAI row");
}

// ------------------------------------------------------------------ AIManager::removeAI
template <class View, class List>
std::string targets(const List &list, const std::vector<RetailLevelObject *> &objects) {
    std::string out;
    for (const auto &c : list)
        for (std::size_t i = 0; i < objects.size(); ++i)
            if (c->controlled().object() == objects[i])
                out += static_cast<char>('a' + i);
    return out;
}
void removeAi() {
    for (const char *which : {"vehicle", "npc"}) {
        Rig rig;
        rig.player();
        RetailWorldAi ai(rig.owners());
        auto &m = ai.manager();
        std::vector<std::shared_ptr<RetailLevelObject>> keep{rig.plain(), rig.plain(), rig.plain(), rig.plain()};
        std::vector<RetailLevelObject *> objects{keep[0].get(), keep[1].get(), keep[2].get()};
        std::string line = std::string(which) + " ";
        if (std::string(which) == "vehicle") {
            LenientVehicle a(objects[0], 0), b(objects[1], 0), a2(objects[0], 0), c(objects[2], 0), x(keep[3].get(), 0);
            for (auto *v : {&a, &b, &a2, &c})
                m.addAI(*v, 0);
            line += targets<LenientVehicle>(m.vehicleControllers(), objects);
            m.removeAI(a);
            line += " -a " + targets<LenientVehicle>(m.vehicleControllers(), objects);
            m.removeAI(x);
            line += " -none " + targets<LenientVehicle>(m.vehicleControllers(), objects);
            m.removeAI(c);
            line += " -c " + targets<LenientVehicle>(m.vehicleControllers(), objects);
            ai.clean();
        } else {
            LenientNpc a(objects[0], 0), b(objects[1], 0), a2(objects[0], 0), c(objects[2], 0), x(keep[3].get(), 0);
            for (auto *v : {&a, &b, &a2, &c})
                m.addAI(*v, 0);
            line += targets<LenientNpc>(m.npcControllers(), objects);
            m.removeAI(a);
            line += " -a " + targets<LenientNpc>(m.npcControllers(), objects);
            m.removeAI(x);
            line += " -none " + targets<LenientNpc>(m.npcControllers(), objects);
            m.removeAI(c);
            line += " -c " + targets<LenientNpc>(m.npcControllers(), objects);
            ai.clean();
        }
        line += " deleted ac";
        require(has("remove", line), "removeAI deletes the first matching controller: " + line);
    }
}

// ------------------------------------------------------------------ GameObjectManager::spawnNPC
void spawnNpc() {
    std::size_t rows = 0;
    for (const auto &line : section("spawnNpc")) {
        std::istringstream in(line);
        std::int32_t metatype, variant, chance, expected;
        std::string word, draws, arrow;
        in >> metatype >> variant >> chance >> word >> draws >> arrow >> expected;
        require(word == "draws" && arrow == "->", "oracle row " + line);
        Scripted source;
        if (draws != "-") {
            std::istringstream d(draws);
            std::string item;
            while (std::getline(d, item, ','))
                source.draws.push_back(static_cast<std::int32_t>(std::stol(item)));
        }
        const auto native = retailGameObjectManagerSpawnNpcMetatype(source, metatype, variant, chance);
        require(native == expected && source.draws.empty(),
                "spawnNPC metatype: " + line + " (native " + std::to_string(native) + ")");
        ++rows;
    }
    require(rows == 403, "every spawnNPC row");
    const auto order = section("spawnInVehicle");
    require(order == std::vector<std::string>{"spawnNPC 48 -1 -1", "OnSpawn npc", "initInVehicle npc vehicle",
                                              "AddGameObjectOfType 5", "return npc"},
            "oracle: spawnNPCInVehicle order (spawnNPC(metatype, behavior, -1), vt+0x18, initInVehicle, "
            "AddGameObjectOfType(s_type[+36]))");
}

// ------------------------------------------------------------------ Vehicle::setDriver
void setDriver() {
    Rig rig;
    RetailWorldAi ai(rig.owners());
    auto &vehicle = rig.vehicle();
    auto &npc = rig.npc();
    npc.setName("npc_driver");
    npc.setDriverBehavior(3);
    auto &host = ai.vehicleHost();
    // Vehicle +968 / +972 (RetailVehicle::Tuning driverMetatype / driverBehavior) before any driver.
    const auto record = [&] { return std::make_pair(vehicle.tuning().driverMetatype, vehicle.tuning().driverBehavior); };
    const auto unchanged = record();
    // null: +696 = 0 only.
    retailVehicleSetDriver(vehicle, nullptr);
    require(vehicle.driverObject() == nullptr && record() == unchanged &&
                has("setDriver", "null calls - +696 0 +968 unchanged +972 unchanged"),
            "setDriver(NULL): +696 = 0, no isPlayer, no +968 / +972");
    // the Player: +696 only.
    rig.characterHost.who = &npc;
    host.setDriver(vehicle, &ai.npcView(npc));
    require(vehicle.driverObject() == &npc && record() == unchanged &&
                has("setDriver", "player calls isPlayer +696 driver +968 unchanged +972 unchanged"),
            "setDriver(Player): +696, no +968 / +972");
    // an NPC: +696, +968 = GetMetatype, +972 = Character +240.
    rig.characterHost.who = nullptr;
    host.setDriver(vehicle, &ai.npcView(npc));
    require(vehicle.driverObject() == &npc &&
                record() == std::make_pair(std::int32_t(77), std::int32_t(3)) &&
                has("setDriver", "npc calls isPlayer,GetMetatype +696 driver +968 77 +972 3") &&
                has("isPlayer", "no player -> 0") && has("isPlayer", "player+4 -> 1"),
            "setDriver(NPC): +696, +968 = 77, +972 = 3");
    require(host.driverNpc(vehicle) == &ai.npcView(npc), "driverNpc is Vehicle +696's AI view");
    host.setDriver(vehicle, nullptr);
    require(vehicle.driverObject() == nullptr && host.driverNpc(vehicle) == nullptr, "setDriver(NULL) through the host");
    require(rejected([&] { host.nextRandomPos(vehicle, 0, 1, {0, 0, 0}); }),
            "Vehicle GetNextRandomPos without PhysicAttributes (+24) rejects");
}

// ------------------------------------------------------------------ hosts
void hosts() {
    Rig rig;
    RetailWorldAi ai(rig.owners());
    auto &npc = rig.npc();
    auto &vehicle = rig.vehicle();
    auto plain = rig.plain();
    // ---- views
    require(&ai.npcView(npc) == &ai.npcView(npc) && &ai.npc(npc) == &ai.npcView(npc) &&
                &ai.vehicle(vehicle) == &ai.vehicleView(vehicle),
            "one AI view per object");
    require(rejected([&] { ai.npc(*plain); }) && rejected([&] { ai.vehicle(npc); }), "a view of the wrong kind rejects");
    auto *loose = new TestNpc(rig.npcWorld); // never destroyed (its D2 reaches the strict K17 host)
    require(rejected([&] { ai.npcView(*loose); }), "a view of an object no shared owner holds rejects");
    // ---- RetailAiWorld
    auto &world = ai.world();
    require(world.player() == nullptr && rejected([&] { world.playerFlags240(); }) &&
                rejected([&] { world.playerVehicle(); }) && rejected([&] { world.playerUnknown312(); }) &&
                rejected([&] { world.playerUnknown368(); }) && rejected([&] { world.playerUnknown372(); }),
            "PlayerTest reads reject before the Player exists (the original dereferences GetPlayer())");
    rig.wanted.level = 4;
    require(&world.wantedLevel() == &rig.wanted.level && world.wantedLevel() == 4, "wantedLevel is WantedLevelManager +8");
    world.processWantedLevel();
    require(rig.processed == 1, "processWantedLevel runs _processWantedLevel");
    RetailRandom48 reference;
    require(world.lrand48() == reference.lrand48() && ai.combatSfx().sfxRand48() == reference.lrand48(),
            "lrand48 / sfxRand48 consume the one application stream");
    require(world.npc(nullptr) == nullptr && world.npc(&vehicle) == nullptr && world.npc(&npc) == &ai.npcView(npc) &&
                world.vehicle(&npc) == nullptr && world.vehicle(&vehicle) == &ai.vehicleView(vehicle),
            "npc / vehicle are the AI views, NULL for another kind");
    // vt+0x30 LevelObject::GetPosition 0x31684d reads the scene's cached absolute position.
    require(rejected([&] { world.objectPosition(plain.get()); }) && rejected([&] { world.objectPosition(nullptr); }),
            "objectPosition is vt+0x30 GetPosition (no scene / NULL reject)");
    LenientNpc lenient(plain.get(), 0);
    require(rejected([&] { world.gomAdd(lenient, 0); }) && rejected([&] { world.gomRemove(lenient); }) &&
                rejected([&] { world.spawnNpcInVehicle(ai.vehicleView(vehicle), 48, -1); }),
            "GameObjectManager calls reject before step 2 (s_gom NULL)");
    world.invalidAiType(9); // printf
    // ---- RetailAiDetectHost
    auto &detect = ai.detect();
    rig.cinematic = true;
    require(detect.inCinematic() && has("isInCinematic", "1 -> 1"), "inCinematic is ScriptManager::isInCinematic");
    rig.cinematic = false;
    require(!detect.inCinematic(), "inCinematic follows the ScriptManager");
    require(!detect.objectHasSceneNode(plain.get()) && rejected([&] { detect.objectHasSceneNode(nullptr); }),
            "objectHasSceneNode is LevelObject +16 != NULL");
    rig.tables.category[255] = 8;
    require(detect.objectCategory(plain.get()) == 8, "objectCategory is s_type[+36]");
    npc.movementState().movementFlags = 0x80000400u;
    require(detect.objectMovementFlags(&npc) == 0x80000400u && rejected([&] { detect.objectMovementFlags(plain.get()); }),
            "objectMovementFlags is Character +236");
    require(detect.objectVehicle(&npc) == nullptr && rejected([&] { detect.objectVehicle(plain.get()); }),
            "objectVehicle is vt+0xbc getVehicle");
    require(detect.detectPlayer() == nullptr && rejected([&] { detect.detectPlayerFlags240(); }),
            "detectPlayer NULL without a Player");
    // ---- RetailAiCombatSfxHost
    auto &sfx = ai.combatSfx();
    rig.timer.now = 123456;
    require(sfx.realTime() == 123456, "realTime is the device timer");
    sfx.playSound(87);
    require(rig.sound.played == std::vector<std::int32_t>{87}, "playSound is the K12 SoundManager call");
    require(rejected([&] { sfx.category5Objects(); }), "category5Objects rejects before step 2");
    // ---- RetailAiNpcBindingHost
    auto &npcHost = ai.npcHost();
    require(npcHost.npcVehicle(nullptr) == nullptr && rejected([&] { npcHost.npcVehicle(plain.get()); }),
            "npcVehicle of NULL / a non-Vehicle");
    npcHost.npcVehicle(&vehicle);
    RetailAiPoint point{};
    require(npcHost.canSeeLevelObject(npc, plain.get(), point) && point == RetailAiPoint{1.0f, 2.0f, 3.0f} &&
                rejected([&] { npcHost.canSeeLevelObject(npc, nullptr, point); }),
            "canSeeLevelObject is LevelObject::canSeeLevelObject 0x317381");
    require(rejected([&] { npcHost.nextRandomPos(npc, 0, 0, {0, 0, 0}); }),
            "NPC GetNextRandomPos rejects before step 6 (no terrain)");
    require(!npcHost.sceneVisible(npc) && has("isVisible", "+0x12c 0x0 -> 0"), "sceneVisible without a scene node");
    npcHost.show(npc);
    npcHost.getOutOfVehicle(npc, true, false);
    require(rig.calls.lines == std::vector<std::string>{"K20 npcVehicle", "canSeeLevelObject", "Character::show",
                                                        "Character::getOutOfVehicle 1 0"},
            "K20 / LevelObject / K17 dependencies: " + std::to_string(rig.calls.lines.size()));
    require(rejected([&] { npcHost.combat(npc); }), "combat is the K17 dependency");
    Receiver receiver;
    rig.events.attach(16, &receiver);
    npcHost.raiseNpcEvent(18, npc);
    require(receiver.seen == std::vector<std::string>{"16 18"} && receiver.subject == &npc,
            "raiseNpcEvent raises EvNPC(state, npc)");
    // ---- the AI ops over the production hosts (OG-113 retailNpcTriggerCombatSFX / retailNpcDetect).
    RetailAiGlobals &globals = ai.globals();
    globals.combatSfxTimer = 0;
    rig.timer.now = 1000; // < 0 + 5000: nothing
    retailNpcTriggerCombatSFX(globals, sfx, 1);
    require(rig.sound.played.size() == 1, "triggerCombatSFX waits 5000 ms");
    retailNpcDetect(ai.npcView(npc), detect); // no target: only the cinematic flag
    require((ai.npcView(npc).flags356() & 0x800000u) == 0, "_detect clears 0x800000 outside a cinematic");
    // ---- the Player (GS3DStuff::load step 9): GetPlayer() +4 and the PlayerTest words.
    auto &player = rig.player();
    require(world.player() == &player && detect.detectPlayer() == &player, "player is GetPlayer() as LevelObject");
    player.movementState().movementFlags = 0x80000400u;
    require(world.playerFlags240() == 0x80000400u && detect.detectPlayerFlags240() == 0x80000400u,
            "playerFlags240 is PlayerTest +240 (Character +236)");
    require(world.playerVehicle() == nullptr, "playerVehicle: PlayerTest::getVehicle without a vehicle is NULL");
    require(world.playerUnknown312() == nullptr && world.playerUnknown368() == nullptr && !world.playerUnknown372(),
            "PlayerTest +312 / +368 / +372 unset");
    // OG-255: +312 / +368 hold the Vehicle itself (the Player's object words), a spawned unnamed car included.
    auto &car = rig.vehicle();
    require(car.name() == nullptr, "an unnamed (spawned) Vehicle");
    player.scriptState().nearVehicle = player.objectWords().word(car);
    player.scriptState().moveToTarget = player.scriptState().nearVehicle;
    require(world.playerUnknown312() == &car && world.playerUnknown368() == &car,
            "PlayerTest +312 / +368 are the Vehicle the Player's object word holds");
    player.scriptState().nearVehicle = RetailPlayerObjectWord(9999);
    require(rejected([&] { world.playerUnknown312(); }), "a word the Player never issued throws");
    player.carState().carState = 3;
    require(world.playerUnknown372(), "PlayerTest +372 != 0");
}
} // namespace

int main() {
    try {
        getInstance();
        addAi();
        removeAi();
        spawnNpc();
        setDriver();
        hosts();
    } catch (const std::exception &e) {
        std::cerr << "world_host_ai: " << e.what() << '\n';
        return 1;
    }
    std::cout << "world_host_ai: K21 owner / host checks and " << std::size(oracle) << " original rows passed\n";
    return 0;
}
