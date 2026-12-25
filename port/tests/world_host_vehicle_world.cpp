// OG-198 (K10): RetailWorldVehicleWorld, the RetailVehicleHost player / mission / event part
// (world_host_vehicle_world.h). world_host_vehicle_world_original.inc is the original ARM code run
// under unicorn (port/build/reviews/OG-198/og198_oracle.py): PlayerTest::driftFinished 0x301821 /
// jumpFinished 0x3017ed / addDistanceDriven 0x301855 / addCurrentDriftDistance 0x300e2d /
// addCurrentJumpDistance 0x300e4d, Vehicle::explode's GetPlayer()->health store 0x31333e,
// Vehicle::cleanupTargetDetection 0x310881's EvNPCVehicle, ScriptManager::taggedKilled 0x33cfed /
// areBlockingCommandsSkipped 0x33d03d, Explosion::drawExplosion 0x32f6dd / applyExplosionDamage
// 0x32f769, LevelObject::GetSpeed 0x2f1431 / Vehicle::GetSpeed 0x307ba5 and irr::os::Randomizer::rand
// 0x1e07ed. The test runs the production part over native owners (the Player, the K13 state, the
// EventManager, the ScriptManager state, the K21 owner) against those rows.
//
// --assets: the same statistics rows over the retail AchievementManager catalogue (constants), and the
// ScriptManager rows over the retail Script table (loadCityScriptProgram).
#include "world_host_vehicle_world.h"

#include "metatype_loader.h"
#include "navigation_loader.h"
#include "script_program.h"
#include "filesystem.h"
#include "retail_achievements.h"
#include "retail_actor_graph.h"
#include "retail_character.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_mission.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_randomizer.h"
#include "retail_script_vm.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"
#include "world_host_ai.h"
#include "world_session_strict_hosts.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_vehicle_world_original.inc"
};

std::size_t checks = 0;
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
    ++checks;
}
template <class F> std::string rejection(F f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}
std::vector<std::string> section(const std::string &name) {
    std::vector<std::string> out;
    for (const auto &l : oracle)
        if (name == l.section)
            out.emplace_back(l.line);
    return out;
}
std::vector<std::string> sectionsStarting(const char *prefix) {
    std::vector<std::string> out;
    for (const auto &l : oracle)
        if (std::strncmp(l.section, prefix, std::strlen(prefix)) == 0 &&
            (out.empty() || out.back() != l.section))
            out.emplace_back(l.section);
    return out;
}
std::string join(const std::vector<std::string> &lines) {
    std::string out;
    for (const auto &l : lines)
        out += l + "\n";
    return out;
}
std::uint32_t bits(float f) {
    std::uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}
float fromBits(std::uint32_t b) {
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}
std::string g9(float x) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.9g", static_cast<double>(x));
    return buffer;
}

// ---- LevelObject world (genuine owners, test-owned lock/highlight), as tests/world_host_ai.cpp.
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K10 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K10 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};

// ---- the K21 owner's other-cluster dependencies (none is reached except the sight row).
struct Characters final : RetailWorldAiCharacterCallees {
    RetailNpcCombatContext combat(RetailNpc &) override { throw std::logic_error("K17 combat (not reached)"); }
    void show(RetailNpc &) override { throw std::logic_error("K17 show (not reached)"); }
    void getOutOfVehicle(RetailNpc &, bool, bool) override { throw std::logic_error("K17 getOutOfVehicle (not reached)"); }
};
struct NpcVehicles final : RetailWorldAiSeats {
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) override { throw std::logic_error("K20 (not reached)"); }
};
struct Seats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override { throw std::logic_error("no seat in the K10 fixtures"); }
};
struct Attributes final : RetailWorldAiVehicleAttributes {
    RetailHeightController &heightController(RetailVehiclePhysicAttributes &) override {
        throw std::logic_error("K45 controller (not reached)");
    }
};
struct Sight final : RetailWorldAiSight {
    std::vector<std::pair<RetailLevelObject *, RetailLevelObject *>> asked;
    bool answer = true;
    bool canSeeLevelObject(RetailLevelObject &self, RetailLevelObject &other, RetailAiPoint &point) override {
        asked.emplace_back(&self, &other);
        point = {1.0f, 2.0f, 3.0f};
        return answer;
    }
};
struct Sound final : RetailWorldAiSound {
    void playCombatSfx(std::int32_t) override { throw std::logic_error("K12 (not reached)"); }
};
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *who = nullptr;
    RetailCharacter *player() override { return who; }
};

struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K10 fixtures"); }
};
struct Receiver final : RetailEventReceiver {
    std::vector<std::string> seen;
    RetailVehicle *vehicle = nullptr;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        const auto *ai = dynamic_cast<const RetailAiEvent *>(&event);
        require(ai != nullptr, "EvNPCVehicle is an AI event");
        seen.push_back("raise id=" + std::to_string(event.eventId()) + " +8=" + std::to_string(ai->value()) +
                       " +12=" + (ai->subject() == vehicle ? std::string("vehicle") : std::string("other")));
    }
};

// K15 (the Explosion bodies' callees), recording at the granularity of RetailExplosionHost.
struct ExplosionHost final : StrictExplosionHost {
    std::vector<std::string> log;
    int node = 0;
    std::vector<RetailEffectObject> queryOwners(float lx, float ly, float ux, float uy) override {
        log.push_back("Query " + g9(lx) + "," + g9(ly) + "," + g9(ux) + "," + g9(uy));
        return {};
    }
    void setNodeVisible(void *n, bool v) override {
        require(n == &node, "s_explosion");
        log.push_back("setVisible " + std::to_string(v ? 1 : 0));
    }
    void loadExplosion(RetailExplosionGlobals &globals) override {
        log.push_back("loadExplosion");
        if (!globals.explosion)
            globals.explosion = &node;
    }
    void setNodePosition(void *n, const RetailEffectPoint &p) override {
        require(n == &node, "s_explosion");
        log.push_back("setPosition " + g9(p[0]) + "," + g9(p[1]) + "," + g9(p[2]));
    }
    void updateNodeAbsolutePosition(void *n, bool v) override {
        require(n == &node, "s_explosion");
        log.push_back("updateAbsolutePosition " + std::to_string(v ? 1 : 0));
    }
    void setMaterialFlag(void *n, std::uint32_t f, bool v) override {
        require(n == &node, "s_explosion");
        log.push_back("SetMaterialFlag " + std::to_string(f) + " " + std::to_string(v ? 1 : 0));
    }
    bool restartExplosionTimeline(void *n) override {
        require(n == &node, "s_explosion");
        log.push_back("restartExplosionTimeline");
        return true;
    }
};

struct Rig;
struct PlayerHost final : StrictPlayerObjectHost, RetailPlayerTargetHost, RetailPlayerTargetCamera, RetailPlayerTargetLock {
    Rig *rig = nullptr;
    std::int32_t realTime() override { return 0; }
    bool isInCinematic() override { return false; }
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

RetailAchievements smallCatalog() {
    RetailAchievements catalog;
    catalog.stats.resize(50);
    return catalog;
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
    Characters characters;
    NpcVehicles npcVehicles;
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
    Sight sight;
    Sound sound;
    RetailEventManager events;
    RetailRandom48 random;
    RetailWantedLevelManager wanted;
    RetailCharacterGlobals characterGlobals;
    CharacterHost characterHost;
    std::int32_t playerContext = 0;
    RetailWeaponAmmo ammo{playerContext};
    StrictWeaponReloadSound reloadSound;
    RetailCharacterWorld character{level, characterGlobals, characterHost, random, ammo, reloadSound};
    CityMesh mesh;
    CityNavigation navigation;
    std::unique_ptr<RetailHeightTerrain> terrain;
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked objects
    StrictVehicleHost vehicleHost;
    std::unique_ptr<RetailWorldAi> ai;
    // the K10 part's owners
    std::unique_ptr<RetailAchievementState> achievementState;
    RetailScriptVm *scripts = nullptr;
    RetailExplosionGlobals explosion;
    ExplosionHost explosionHost;
    RetailIrrlichtRandomizer randomizer;
    std::unique_ptr<RetailWorldVehicleWorld> part;

    explicit Rig(RetailAchievements catalog = smallCatalog()) {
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
        ai = std::make_unique<RetailWorldAi>(RetailWorldAiOwners{
            [this]() -> RetailEventManager & { return events; }, [this]() { return playerObject; },
            [this]() -> RetailWantedLevelManager & { return wanted; }, []() {}, []() { return false; },
            []() -> RetailGameObjectManager * { return nullptr; },
            [this]() -> RetailLevelObjectTables & { return tables; }, []() -> RetailHeightTerrain * { return nullptr; },
            [this]() -> RetailScenePoolTimer & { return timer; }, random,
            {characters, npcVehicles, seats, [this]() -> RetailPlayerObjectHost & { return playerHost; }, attributes,
             sight, sound}});
        achievementState = std::make_unique<RetailAchievementState>(std::move(catalog));
        part = std::make_unique<RetailWorldVehicleWorld>(RetailWorldVehicleWorldOwners{
            [this]() { return playerObject; },
            [this]() -> RetailAchievementState & { return *achievementState; },
            [this]() -> RetailEventManager & { return events; }, [this]() { return scripts; }, explosion,
            explosionHost, *ai, randomizer});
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
    std::shared_ptr<RetailLevelObject> &plain() {
        return *new std::shared_ptr<RetailLevelObject>(std::make_shared<RetailLevelObject>(level));
    }
    RetailVehicle &vehicle() {
        auto &owned = *new std::shared_ptr<RetailVehicle>(std::make_shared<RetailVehicle>(level, *world, vehicleHost));
        return *owned;
    }
};

std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<TestPhysics>(*rig->terrain, *rig->world, owner);
}

// ------------------------------------------------------------------ PlayerTest statistics
std::int32_t &statWord(RetailPlayerObject &p, const std::string &name) {
    if (name == "addDistanceDriven")
        return p.statDistanceDriven;
    if (name == "addCurrentDriftDistance" || name == "driftFinished")
        return p.statDriftDistance;
    return p.statJumpDistance;
}

// The AchievementManager rows the original body called, as the K13 state records them from a zero
// state: recordDrift(m) 0x345a31 = setMaxStat(15, m) + incrementStat(43, 1); recordJump(m) 0x345871 =
// setMaxStat(16, m); recordKmDriven 0x345ab5 = incrementStat(17, 1).
void requireRecorded(const RetailAchievementState &state, const std::vector<std::string> &rows,
                     const std::string &where) {
    std::int32_t drift = 0, driftCount = 0, jump = 0, km = 0;
    for (const auto &row : rows) {
        int value = 0;
        if (std::sscanf(row.c_str(), "recordDrift %d", &value) == 1) {
            drift = std::max(drift, value);
            ++driftCount;
        } else if (std::sscanf(row.c_str(), "recordJump %d", &value) == 1) {
            jump = std::max(jump, value);
        } else if (row == "recordKmDriven") {
            ++km;
        }
    }
    require(state.stat(15) == drift && state.stat(43) == driftCount && state.stat(16) == jump && state.stat(17) == km,
            where + ": the AchievementManager calls differ from the original (" + join(rows) + ")");
}

void statistics(RetailAchievements catalog, const char *label) {
    std::size_t cases = 0;
    for (const char *prefix : {"driftFinished", "jumpFinished", "addDistanceDriven", "addCurrentDriftDistance",
                               "addCurrentJumpDistance"}) {
        for (const auto &name : sectionsStarting(prefix)) {
            char fn[64] = {};
            int word = 0;
            unsigned d = 0;
            const int fields = std::sscanf(name.c_str(), "%63s word=%d d=%x", fn, &word, &d);
            if (std::string(fn) != prefix)
                continue;
            Rig rig(catalog);
            auto &player = rig.player();
            player.statDistanceDriven = 7;
            player.statDriftDistance = 11;
            player.statJumpDistance = 13;
            statWord(player, fn) = word;
            const std::string f(fn);
            if (f == "driftFinished")
                rig.part->driftFinished();
            else if (f == "jumpFinished")
                rig.part->jumpFinished();
            else {
                require(fields == 3, name + ": oracle distance");
                const float distance = fromBits(d);
                if (f == "addDistanceDriven")
                    rig.part->addDistanceDriven(distance);
                else if (f == "addCurrentDriftDistance")
                    rig.part->addCurrentDriftDistance(distance);
                else
                    rig.part->addCurrentJumpDistance(distance);
            }
            auto rows = section(name);
            const auto last = rows.back();
            rows.pop_back();
            const std::string got = "= driven " + std::to_string(player.statDistanceDriven) + " drift " +
                                    std::to_string(player.statDriftDistance) + " jump " +
                                    std::to_string(player.statJumpDistance);
            require(got == last, std::string(label) + " " + name + ": " + got + ", original " + last);
            requireRecorded(*rig.achievementState, rows, std::string(label) + " " + name);
            ++cases;
        }
    }
    require(cases == 9 * 2 + 14 * 3, "every statistics row replayed");
    std::printf("%s: %zu PlayerTest statistics cases\n", label, cases);
}

void playerRows() {
    Rig rig;
    // No Player (before step 9): every PlayerTest row throws (the original dereferences NULL).
    require(!rejection([&] { rig.part->driftFinished(); }).empty() && !rejection([&] { rig.part->jumpFinished(); }).empty() &&
                !rejection([&] { rig.part->addDistanceDriven(1.0f); }).empty() &&
                !rejection([&] { rig.part->addCurrentDriftDistance(1.0f); }).empty() &&
                !rejection([&] { rig.part->addCurrentJumpDistance(1.0f); }).empty() &&
                !rejection([&] { rig.part->killPlayer(); }).empty() &&
                !rejection([&] { rig.part->playerUnknown312(); }).empty() &&
                !rejection([&] { rig.part->playerUnknown372(); }).empty(),
            "GetPlayer() NULL throws");
    auto &player = rig.player();
    require(player.statDistanceDriven == 0 && player.statDriftDistance == 0 && player.statJumpDistance == 0,
            "PlayerTest(b2World*) 0x303834..0x303844: the statistics words start at 0");
    // killPlayer: +0xe0 (Character health) = 0, +0xdc (max health) untouched.
    for (const auto &name : sectionsStarting("killPlayer")) {
        int health = 0, maxHealth = 0;
        require(std::sscanf(name.c_str(), "killPlayer health=%d max=%d", &health, &maxHealth) == 2, name);
        player.setMaxHealth(maxHealth);
        player.setHealth(health);
        rig.part->killPlayer();
        const auto expected = "= +0xe0 " + std::to_string(player.healthField()) + " +0xdc " +
                              std::to_string(player.maxHealthField()) + " ";
        require(section(name).at(0).rfind(expected, 0) == 0, name + ": " + expected);
    }
    // PlayerTest +312 / +372 through the K21 world rows (the same Player words).
    require(rig.part->playerUnknown312() == nullptr && !rig.part->playerUnknown372(), "+312 NULL, +372 0");
    player.carState().carState = 5;
    require(rig.part->playerUnknown372(), "PlayerTest +372 != 0");
    // OG-255: +312 holds the Vehicle itself (the Player's object word), an unnamed spawned car included.
    auto &car = rig.vehicle();
    player.scriptState().nearVehicle = player.objectWords().word(car);
    require(car.name() == nullptr && rig.part->playerUnknown312() == &car,
            "PlayerTest +312 is the Vehicle the Player's object word holds");
    player.scriptState().nearVehicle = RetailPlayerObjectWord(9999);
    require(!rejection([&] { rig.part->playerUnknown312(); }).empty(),
            "PlayerTest +312 with a word the Player never issued throws");
}

// ------------------------------------------------------------------ EventManager / ScriptManager
void eventRows() {
    Rig rig;
    Receiver receiver;
    auto &vehicle = rig.vehicle();
    receiver.vehicle = &vehicle;
    rig.events.attach(19, &receiver);
    rig.part->raiseVehicleEvent(vehicle, 19);
    // The oracle's trailing "= flags" row is the Vehicle's own (cleanupTargetDetection clears bit 14).
    auto rows = section("cleanupTargetDetection flags=0x4000");
    require(rows.size() == 2 && rows.back() == "= flags 0x0", "oracle cleanupTargetDetection");
    rows.pop_back();
    require(receiver.seen == rows, "EvNPCVehicle words: " + join(receiver.seen));
    for (const std::int32_t type : {1, 5, 18, 23, 24, 25}) {
        receiver.seen.clear();
        rig.part->raiseVehicleEvent(vehicle, type);
        require(receiver.seen == std::vector<std::string>{"raise id=19 +8=" + std::to_string(type) + " +12=vehicle"},
                "EvNPCVehicle type " + std::to_string(type));
    }
}

std::vector<std::uint8_t> scriptText(const std::string &value) {
    const auto n = static_cast<std::uint32_t>(value.size());
    std::vector<std::uint8_t> bytes{static_cast<std::uint8_t>(n >> 24), static_cast<std::uint8_t>(n >> 16),
                                    static_cast<std::uint8_t>(n >> 8), static_cast<std::uint8_t>(n)};
    bytes.insert(bytes.end(), value.begin(), value.end());
    return bytes;
}

void scriptRows() {
    Rig rig;
    // Before loadScript (no ScriptManager state): taggedKilled throws, the blocking test is the
    // constructor's +0x14 = 0.
    require(!rejection([&] { rig.part->taggedKilled(); }).empty() && !rig.part->blockingCommandsSkipped(),
            "no ScriptManager state");
    // ScriptManager +0x60 from five TagForKill 0x33a59c commands (two NPCs, A tagged three times).
    RetailScriptObjectIndex objects;
    objects.category.fill(-1);
    std::int32_t metatype = 0;
    for (const char *name : {"A", "B"}) {
        RetailScriptObjectRecord record;
        record.tag = 5;
        record.metatype = metatype;
        objects.category[metatype++] = 5;
        objects.objects.emplace(name, record);
    }
    RetailTravelHooks travel;
    travel.objects = &objects;
    RetailMissionHooks mission;
    mission.tagKillTarget = [](std::string_view) {};
    mission.actorKilled = [](std::string_view) { return false; };
    mission.clearKilledTarget = [](std::string_view) {};
    const CityScriptCommand a{85, scriptText("A")}, b{85, scriptText("B")};
    RetailScriptExecution scripts({{a, b, a, b, a, {91, {}}}});
    scripts.unlock(0, 0, 0);
    scripts.execute(0, 0, 0, [](const CityScriptCommand &, std::int32_t) { return false; }, [] {}, [] {}, false, &travel,
                    {}, &mission);
    rig.scripts = &scripts.vm();
    require(scripts.vm().manager().taggedCount == 5, "five TagForKill commands");
    std::set<std::string> replayed;
    for (std::int32_t count = 5; count >= 0; --count) {
        require(scripts.vm().manager().taggedCount == count, "tag count");
        rig.part->taggedKilled();
        const auto row = "count=" + std::to_string(count) + " -> " + std::to_string(scripts.vm().manager().taggedCount);
        for (const auto &l : section("taggedKilled"))
            if (l.rfind("count=" + std::to_string(count) + " ", 0) == 0) {
                require(l == row, "taggedKilled " + row + ", original " + l);
                replayed.insert(l);
            }
    }
    require(replayed.size() == 3, "taggedKilled rows 5, 1 and 0 replayed (the negative row is not reachable natively)");
    // +0x14: RetailScriptVm::skipBlockingCommands 0x33d035 raises it one at a time.
    RetailScriptVm vm({});
    rig.scripts = &vm;
    std::size_t matched = 0;
    for (std::int32_t cursor = 0; cursor <= 7; ++cursor) {
        const auto row = "cursor=" + std::to_string(cursor) + " -> " + std::to_string(rig.part->blockingCommandsSkipped() ? 1 : 0);
        for (const auto &l : section("blockingCommandsSkipped"))
            if (l.rfind("cursor=" + std::to_string(cursor) + " ", 0) == 0) {
                require(l == row, "blockingCommandsSkipped " + row + ", original " + l);
                ++matched;
            }
        vm.skipBlockingCommands();
    }
    require(matched == 3, "blockingCommandsSkipped rows 0, 1 and 7 replayed");
}

// ------------------------------------------------------------------ Explosion
void explosionRows() {
    std::size_t draws = 0, damages = 0;
    for (const auto &name : sectionsStarting("drawExplosion")) {
        Rig rig;
        float p[3], s[3];
        require(std::sscanf(name.c_str(), "drawExplosion pos=%f,%f,%f size=%f,%f,%f", &p[0], &p[1], &p[2], &s[0], &s[1],
                            &s[2]) == 6,
                name);
        rig.part->drawExplosion({p[0], p[1], p[2]}, {s[0], s[1], s[2]});
        auto rows = section(name);
        const auto last = rows.back();
        rows.pop_back();
        require(rig.explosionHost.log == rows, name + ": " + join(rig.explosionHost.log));
        require(last == "= shake " + g9(rig.explosion.cameraShakeTimer) + " size unread 1" &&
                    rig.explosion.explosion == &rig.explosionHost.node,
                name + ": s_cameraShakeTimer / s_explosion");
        ++draws;
    }
    for (const auto &name : sectionsStarting("applyExplosionDamage")) {
        Rig rig;
        float p[3], radius;
        int damage;
        require(std::sscanf(name.c_str(), "applyExplosionDamage pos=%f,%f,%f radius=%f damage=%d", &p[0], &p[1], &p[2],
                            &radius, &damage) == 5,
                name);
        auto &vehicle = rig.vehicle();
        rig.part->applyExplosionDamage(vehicle, {p[0], p[1], p[2]}, radius, damage);
        require(rig.explosionHost.log == section(name), name + ": " + join(rig.explosionHost.log));
        ++damages;
    }
    require(draws == 3 && damages == 3, "every Explosion row replayed");
}

// ------------------------------------------------------------------ the AI target
void targetRows() {
    Rig rig;
    auto &vehicle = rig.vehicle();
    auto &other = rig.plain();
    // LevelObject vt+0x58: 0.0f for a LevelObject; Vehicle::GetSpeed for a Vehicle.
    const auto speeds = section("getSpeed");
    char hex[16];
    std::snprintf(hex, sizeof hex, "%08x", static_cast<unsigned>(bits(rig.part->objectSpeed(*other))));
    require(speeds.at(0) == "LevelObject -> " + std::string(hex), "LevelObject::GetSpeed 0x2f1431");
    require(rig.part->objectSpeed(vehicle) == vehicle.getSpeedKmh() && speeds.at(1) == "Vehicle 00000000 -> 00000000" &&
                bits(rig.part->objectSpeed(vehicle)) == 0,
            "Vehicle::GetSpeed 0x307ba5 of a stopped Vehicle");
    // The +976 conversion RetailVehicle::getSpeedKmh evaluates (speed / 1000.0f * 3600.0f), against
    // every original row (+976 is the Vehicle's Update state, not settable here).
    for (std::size_t i = 1; i < speeds.size(); ++i) {
        unsigned in = 0, result = 0;
        require(std::sscanf(speeds[i].c_str(), "Vehicle %x -> %x", &in, &result) == 2, speeds[i]);
        const volatile float speed = fromBits(in);
        require(bits(speed / 1000.0f * 3600.0f) == result, "Vehicle::GetSpeed " + speeds[i]);
    }
    // irr::os::Randomizer::rand from the application's seed.
    std::string draws = "seed 0x0f0f0f0f ->";
    for (int i = 0; i < 6; ++i)
        draws += " " + std::to_string(rig.part->randomizerRand());
    require(section("randomizer") == std::vector<std::string>{draws}, "Randomizer::rand 0x1e07ed: " + draws);
    // LevelObject::canSeeLevelObject 0x317381: the K21 sight dependency, with this vehicle as self.
    RetailVehiclePoint point{};
    require(rig.part->canSeeLevelObject(vehicle, *other, point) && point == RetailVehiclePoint{1.0f, 2.0f, 3.0f} &&
                rig.sight.asked.size() == 1 && rig.sight.asked[0].first == &vehicle &&
                rig.sight.asked[0].second == other.get(),
            "canSeeLevelObject forwards to the K21 sight dependency");
    rig.sight.answer = false;
    require(!rig.part->canSeeLevelObject(vehicle, *other, point), "canSeeLevelObject answers the dependency's result");
}

void assets(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory);
    statistics(readRetailAchievements(files), "world_host_vehicle_world_assets (retail AchievementManager catalogue)");
    // The retail Script table: its ScriptManager state before any script ran (+0x14 = 0, +0x60 = 0).
    RetailScriptExecution scripts(loadCityScriptProgram(files));
    require(scripts.vm().scriptCount() > 0, "the retail Script table");
    Rig rig;
    rig.scripts = &scripts.vm();
    require(!rig.part->blockingCommandsSkipped(), "retail ScriptManager +0x14 = 0");
    rig.part->taggedKilled();
    require(scripts.vm().manager().taggedCount == 0 && section("taggedKilled").at(0) == "count=0 -> 0",
            "retail ScriptManager::taggedKilled at +0x60 = 0");
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::string assetsDir;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--assets" && i + 1 < argc)
                assetsDir = argv[++i];
            else
                throw std::invalid_argument("usage: world_host_vehicle_world_test [--assets <dir>]");
        }
        require(sizeof oracle / sizeof oracle[0] == 123, "oracle rows");
        statistics(smallCatalog(), "world_host_vehicle_world");
        playerRows();
        eventRows();
        scriptRows();
        explosionRows();
        targetRows();
        if (!assetsDir.empty())
            assets(assetsDir);
        std::cout << "world_host_vehicle_world: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "world_host_vehicle_world_test: " << error.what() << '\n';
        return 1;
    }
}
