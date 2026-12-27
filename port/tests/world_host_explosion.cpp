// OG-211 (K15): RetailWorldExplosion, the production RetailExplosionHost (world_host_explosion.h).
// world_host_explosion_original.inc is the original ARM code run under unicorn
// (port/build/reviews/OG-211/og211_oracle.py): Explosion::loadExplosion 0x32f669, ExplosionAnimCallback
// 0x32f611 and Explosion::applyExplosionDamage 0x32f769 over one victim per case.
//
// Always: the applyExplosionDamage cases that do not reach Lock run retailApplyExplosionDamage
// (retail_weapon_effects.cpp) over the production host, whose rows reach native objects: canonical
// RetailNpc victims / sources in the GameObjectManager lists, their PhysicAttributes identities on real
// Box2D bodies in the native s_world (RetailPhysicAttributesWorld), LevelObject::s_type, the Character
// host's GetPlayer. A recording decorator turns the host calls into the oracle's rows. Then each row's
// boundaries (NULL objects / nodes, non-Character reads, s_world before InitWorld, an unknown owner) and
// the Vehicle / Rocket vtable rows.
//
// --assets: the Lock cases over Lock::s_lock (./sfx_lock.bdae), loadExplosion over the retail
// ./p_explosion_00.bdae (CColladaFactory scene, animator, material flags / type, root edge), the
// drawExplosion scene rows and ExplosionAnimCallback over that scene, and objectPosition / objectSceneNode
// of a LevelObject with a scene.
#include "world_host_explosion.h"

#include "Box2D.h"
#include "metatype_loader.h"
#include "navigation_loader.h"
#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_character.h"
#include "retail_collada_animator.h"
#include "retail_game_object_list.h"
#include "retail_height.h"
#include "retail_level_object.h"
#include "retail_lock.h"
#include "retail_npc.h"
#include "retail_random48.h"
#include "retail_scene_pool.h"
#include "retail_timeline.h"
#include "retail_vehicle.h"
#include "retail_weapon_effects.h"
#include "retail_world_load.h"
#include "world_host_targets.h"
#include "world_host_visibility.h"
#include "world_session_strict_hosts.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <process.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_explosion_original.inc"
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
void rejects(const std::string &what, const std::string &needle, const std::string &message) {
    require(!what.empty() && what.find(needle) != std::string::npos, message + " (got: '" + what + "')");
}
std::vector<std::string> section(const std::string &name) {
    std::vector<std::string> out;
    for (const auto &l : oracle)
        if (name == l.section)
            out.emplace_back(l.line);
    require(!out.empty(), "no oracle rows for " + name);
    return out;
}
std::string join(const std::vector<std::string> &lines) {
    std::string out;
    for (const auto &l : lines)
        out += "    " + l + "\n";
    return out;
}
void compare(const std::string &name, const std::vector<std::string> &expected, const std::vector<std::string> &port) {
    if (expected != port)
        throw std::runtime_error("K15 mismatch: " + name + "\n  original:\n" + join(expected) + "  port:\n" + join(port));
    checks += port.size();
}
std::string fmt(const char *format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return buffer;
}
std::string g9(float v) { return fmt("%.9g", static_cast<double>(v)); }

// ---- the LevelObject / Character world (genuine owners, test-owned lock / highlight hosts)
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K15 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K15 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
// PlayerTest::GetPlayer as the Character (Character::isPlayer 0x2f1999 compares it).
struct CharacterHost final : StrictCharacterHost {
    RetailCharacter *who = nullptr;
    RetailCharacter *player() override { return who; }
};
struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { throw std::logic_error("PhysicInfo::Reset is not part of the K15 fixtures"); }
};
// The Character +188 vehicle an NPC in a vehicle (+236 bit 0x400) reports its position through
// (NPC::GetPosition 0x2fd70d): the oracle's GetPosition values.
struct Seat final : RetailCharacterVehicle {
    RetailActorHeadingPoint at{};
    void setDriver(RetailCharacter *) override { throw std::logic_error("seat: setDriver"); }
    bool isLowVehicle() override { throw std::logic_error("seat: isLowVehicle"); }
    std::int32_t seatedAnimation() override { throw std::logic_error("seat: seatedAnimation"); }
    RetailActorHeadingPoint getPosition() override { return at; }
    RetailActorHeadingPoint getRight() override { throw std::logic_error("seat: getRight"); }
    RetailActorHeadingPoint getFront() override { throw std::logic_error("seat: getFront"); }
    RetailSceneMatrix absoluteTransformation() override { throw std::logic_error("seat: absoluteTransformation"); }
    RetailActorHeadingPoint leftDoorAbsolutePosition() override { throw std::logic_error("seat: leftDoor"); }
    RetailActorHeadingPoint rightDoorAbsolutePosition() override { throw std::logic_error("seat: rightDoor"); }
    RetailLevelObject *driver() override { throw std::logic_error("seat: driver"); }
};
// A LevelObject class with no vt+0x84 / vt+0x50 / Character rows (and a scene store for --assets).
struct PlainObject final : RetailLevelObject {
    explicit PlainObject(RetailLevelObjectWorld &w) : RetailLevelObject(w) {}
    void adoptScene(std::shared_ptr<RetailActorScene> scene) { storeSceneNode(std::move(scene)); }
    void setType(std::uint8_t type) { storeObjectType(type); }
};
// Vehicle::applyDamage 0x30a2e1's PlayerTest::GetPlayer (as the Character) against the driver (+696).
struct VehicleHost final : StrictVehicleHost {
    const RetailLevelObject *who = nullptr;
    const RetailLevelObject *player() override { return who; }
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
    // PhysicAttributes::s_world with the base Box2D listener / filter (InitWorld's own statements).
    b2ContactListener listener;
    b2ContactFilter filter;
    RetailPhysicAttributesWorld physics;
    CharacterHost characterHost;
    RetailCharacterGlobals characterGlobals;
    std::int32_t context = 0;
    RetailWeaponAmmo ammo{context};
    StrictWeaponReloadSound reloadSound;
    RetailRandom48 random;
    RetailCharacterWorld character{level, characterGlobals, characterHost, random, ammo, reloadSound};
    RetailNpcGlobals npcGlobals;
    StrictNpcHost npcHost;
    RetailNpcWorld npcWorld{character, npcGlobals, npcHost};
    VehicleHost vehicleHost;
    CityMesh mesh;
    CityNavigation navigation;
    std::unique_ptr<RetailHeightTerrain> terrain;
    ResourceFileSystem files;
    RetailColladaAnimatorDatabase animators{files};
    RetailLockInstance locks{RetailLockWorld{files, animators, graph, timer, tables}};
    RetailLockExplosionTargets lockRows{locks};
    bool listed = true; // GameObjectManager::Setup ran (s_gom's lists exist)
    // SpawnPoint::s_spawnPool (released spawn objects; NULL before step 2).
    std::array<RetailLevelObject *, RetailWorldExplosionOwners::spawnPoolSize> spawnPool{};
    bool pooled = true;
    RetailWorldExplosion host{RetailWorldExplosionOwners{files, animators, graph, physics, tables, lockRows,
                                                         [this]() { return listed ? &gom : nullptr; },
                                                         []() -> RetailPlayerObject * { return nullptr; },
                                                         [this]() { return pooled ? &spawnPool : nullptr; }}};
    std::vector<std::shared_ptr<Seat>> seats;
    std::vector<std::unique_ptr<RetailPhysicsBodyData>> records;

    explicit Rig(const std::filesystem::path &root) : files(root) {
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
    }
    void initWorld() { physics.initWorld(listener, filter); }

    // A canonical NPC in a vehicle at `at` (cm), with its PhysicAttributes identity, listed in GameObjectManager
    // list 0. Never destroyed (~NPC reaches the strict K17 host), as the vehicles of tests/world_host_camera.cpp.
    RetailNpc &npc(const RetailActorHeadingPoint &at) {
        auto &owned = *new std::shared_ptr<RetailNpc>(std::make_shared<RetailNpc>(npcWorld));
        auto seat = std::make_shared<Seat>();
        seat->at = at;
        seats.push_back(seat);
        owned->setVehicle(seat);
        owned->movementState().movementFlags = 0x400;
        owned->storeFlags4(1);
        owned->adoptCharacterPhysics(std::make_unique<TestPhysics>(*terrain, physics.world(), owned->physicsIdentity()));
        gom.add(*owned, 0);
        return *owned;
    }
    // A body at `at` (cm) whose user data is a PhysicsBodyData naming `owner` (none: no user data).
    void body(const RetailActorHeadingPoint &at, RetailPhysicsOwnerState *owner, bool data = true) {
        b2BodyDef def;
        def.position.Set(at[0] / 100.0f, at[1] / 100.0f);
        auto *b = physics.world().CreateBody(&def);
        b2CircleDef circle;
        circle.radius = 0.5f;
        b->CreateShape(&circle);
        if (data) {
            records.push_back(std::make_unique<RetailPhysicsBodyData>(
                RetailPhysicsBodyData{owner, std::nullopt, {0, 0, 0, 0}, false}));
            b->SetUserData(records.back().get());
        }
    }
};

// The host calls of retailApplyExplosionDamage as the oracle's rows, forwarded to the production host.
struct Recorder final : RetailExplosionHost {
    RetailWorldExplosion &real;
    RetailEffectObject victim = nullptr, source = nullptr;
    std::vector<std::string> log;
    explicit Recorder(RetailWorldExplosion &r) : real(r) {}
    std::string name(RetailEffectObject o) const {
        return o == victim ? "victim" : o == source ? "source" : o ? "other" : "NULL";
    }
    std::vector<RetailEffectObject> queryOwners(float lx, float ly, float ux, float uy) override {
        log.push_back("Query " + g9(lx) + "," + g9(ly) + "," + g9(ux) + "," + g9(uy));
        return real.queryOwners(lx, ly, ux, uy);
    }
    RetailEffectPoint objectPosition(RetailEffectObject o) override {
        log.push_back("GetPosition " + name(o));
        return real.objectPosition(o);
    }
    void objectApplyDamage(RetailEffectObject o, std::int32_t amount, RetailEffectObject s, bool flag) override {
        log.push_back(fmt("applyDamage %d %s %d", amount, name(s).c_str(), flag ? 1 : 0));
        real.objectApplyDamage(o, amount, s, flag);
    }
    std::int32_t objectCategory(RetailEffectObject o) override { return real.objectCategory(o); }
    std::uint32_t objectFlags240(RetailEffectObject o) override { return real.objectFlags240(o); }
    std::int32_t objectHealth(RetailEffectObject o) override {
        log.push_back("getHealth");
        return real.objectHealth(o);
    }
    std::uint32_t objectFlags4(RetailEffectObject o) override { return real.objectFlags4(o); }
    void storeObjectFlags4(RetailEffectObject o, std::uint32_t v) override { real.storeObjectFlags4(o, v); }
    void *objectSceneNode(RetailEffectObject o) override { return real.objectSceneNode(o); }
    void *objectShadowNode(RetailEffectObject o) override { return real.objectShadowNode(o); }
    bool objectIsPlayer(RetailEffectObject o) override {
        log.push_back("isPlayer " + name(o));
        return real.objectIsPlayer(o);
    }
    RetailEffectObject lockTarget() override {
        log.push_back("Lock::getInstance");
        return real.lockTarget();
    }
    void lockClearTarget() override {
        // RetailLockExplosionTargets::lockClearTarget: Lock::getInstance()->setTarget(0).
        log.push_back("Lock::getInstance");
        log.push_back("Lock::setTarget NULL");
        real.lockClearTarget();
    }
    void setNodeVisible(void *node, bool visible) override {
        log.push_back(fmt("setVisible %d", visible ? 1 : 0));
        real.setNodeVisible(node, visible);
    }
    void loadExplosion(RetailExplosionGlobals &g) override { real.loadExplosion(g); }
    void setNodePosition(void *node, const RetailEffectPoint &p) override { real.setNodePosition(node, p); }
    void updateNodeAbsolutePosition(void *node, bool r) override { real.updateNodeAbsolutePosition(node, r); }
    void setMaterialFlag(void *node, std::uint32_t f, bool v) override { real.setMaterialFlag(node, f, v); }
    bool restartExplosionTimeline(void *node) override { return real.restartExplosionTimeline(node); }
};

// ---------------------------------------------------------------- Explosion::applyExplosionDamage
// Each oracle case's first row configures the victim; the rest are compared.
struct Case {
    std::string name;
    RetailActorHeadingPoint offset{};
    std::int32_t category = 0, health = 0;
    std::uint32_t flags240 = 0;
    bool player = false;
    std::string lock;
};
Case parse(const std::string &name, const std::string &row) {
    Case c;
    c.name = name;
    char lock[16] = {};
    unsigned flags = 0;
    int player = 0;
    require(std::sscanf(row.c_str(), "victim offset=%f,%f,%f category=%d flags240=%x health=%d player=%d lock=%15s",
                        &c.offset[0], &c.offset[1], &c.offset[2], &c.category, &flags, &c.health, &player, lock) == 8,
            "oracle case row: " + row);
    c.flags240 = flags;
    c.player = player != 0;
    c.lock = lock;
    return c;
}

const RetailActorHeadingPoint sourcePosition{100.0f, -50.0f, 3.0f};

void damageCase(const Case &c, const std::filesystem::path &root) {
    auto rig = std::make_unique<Rig>(root);
    rig->initWorld();
    const RetailActorHeadingPoint at{sourcePosition[0] + c.offset[0], sourcePosition[1] + c.offset[1],
                                     sourcePosition[2] + c.offset[2]};
    auto &source = rig->npc(sourcePosition);
    auto &victim = rig->npc(at);
    // LevelObject::s_type[objectType]: both NPCs keep the unresolved byte (255).
    rig->tables.category[victim.cachedMetatype()] = c.category;
    victim.movementState().movementFlags = c.flags240;
    victim.setHealth(c.health);
    if (c.player)
        rig->characterHost.who = &victim;
    rig->body(at, &victim.physicsIdentity());
    if (c.name == "other") { // the skipped entries: no PhysicsBodyData, a NULL owner, the source itself
        rig->body(at, nullptr, false);
        rig->body(at, nullptr);
        rig->body(sourcePosition, &source.physicsIdentity());
    }
    if (c.lock == "victim")
        rig->locks.getInstance().setTarget(&victim);
    else if (c.lock == "other")
        rig->locks.getInstance().setTarget(&source);
    Recorder recorder(rig->host);
    recorder.victim = &victim;
    recorder.source = &source;
    retailApplyExplosionDamage(recorder, &source, sourcePosition, 700.0f, 800);
    auto port = recorder.log;
    port.push_back(fmt("= flags4 %u", victim.flags()));
    auto expected = section("damage " + c.name);
    expected.erase(expected.begin());
    compare("damage " + c.name, expected, port);
    // NPC::applyDamage 0x2fed91 is the victim's own slot: with LevelObject +4 bit 2 clear it changes nothing.
    require(victim.healthField() == c.health, c.name + ": NPC::applyDamage without +4 bit 2 keeps the health");
    if (c.lock == "victim")
        require(rig->locks.getInstance().knownNull(), c.name + ": Lock::setTarget(0) cleared the Lock target");
    if (c.lock == "other")
        require(rig->locks.getInstance().target() == &source, c.name + ": the other Lock target is kept");
}

void damageRows(const std::filesystem::path &root, bool withLock) {
    std::size_t run = 0;
    for (const auto &l : oracle) {
        const std::string sec = l.section;
        if (sec.rfind("damage ", 0) != 0 || std::string(l.line).rfind("victim ", 0) != 0)
            continue;
        const auto c = parse(sec.substr(7), l.line);
        if (!c.lock.empty() && c.lock != "none" && !withLock)
            continue; // Lock::getInstance constructs ./sfx_lock.bdae (--assets)
        damageCase(c, root);
        ++run;
    }
    require(run >= (withLock ? 7u : 5u), "applyExplosionDamage oracle cases run");
    std::cout << "applyExplosionDamage: " << run << " original cases\n";
}

// The amounts of two explosions in the missions (OG-424, OG-427), with radius 700 and damage 800 (Vehicle::explode): 0x32f7ee..
// 0x32f80a is (int)(damage * clamp((radius - distance) / radius, 0, 1)), the distance in space (GetPosition 0x32f85e, 0x32f864), in floats.
// The pickup of mission C3M2 at Marker_PimpCar_C3M2_01 with Loco_02 552.5 cm away: 800 * 0.2106 = 168; Loco_01 705 cm away
// is inside the square of the query and gets a hit of 0; a man 100 cm away: 800 * 600 / 700 = 685.
void missionAmounts(const std::filesystem::path &root) {
    struct Hit {
        const char *name;
        RetailActorHeadingPoint car, victim;
        std::int32_t amount;
    };
    const RetailActorHeadingPoint pickup{21335.f, -36134.f, 118.694f};
    for (const auto &[name, car, at, amount] :
         {Hit{"Loco_02", pickup, {20785.f, -36081.f, 118.694f}, 168}, Hit{"Loco_01", pickup, {20670.f, -35900.f, 118.694f}, 0},
          Hit{"a man at 100 cm", {0.f, 0.f, 0.f}, {100.f, 0.f, 0.f}, 685},
          Hit{"a man 100 cm above", {0.f, 0.f, 0.f}, {0.f, 0.f, 100.f}, 685}}) {
        auto rig = std::make_unique<Rig>(root);
        rig->initWorld();
        auto &source = rig->npc(car);
        auto &victim = rig->npc(at);
        rig->body(at, &victim.physicsIdentity());
        Recorder recorder(rig->host);
        recorder.victim = &victim;
        recorder.source = &source;
        retailApplyExplosionDamage(recorder, &source, car, 700.0f, 800);
        std::vector<std::string> hits;
        for (const auto &call : recorder.log)
            if (call.rfind("applyDamage", 0) == 0)
                hits.push_back(call);
        compare(name, {fmt("applyDamage %d NULL 1", amount)}, hits);
    }
}

// ---------------------------------------------------------------- the rows' boundaries
void boundaryRows(const std::filesystem::path &root) {
    auto rig = std::make_unique<Rig>(root);
    auto &host = rig->host;
    // queryOwners before PhysicAttributes::InitWorld: s_world is NULL in the original.
    rejects(rejection([&] { host.queryOwners(0, 0, 1, 1); }), "before PhysicAttributes::InitWorld",
            "queryOwners before InitWorld");
    rig->initWorld();
    require(host.queryOwners(0, 0, 1, 1).empty(), "queryOwners over an empty s_world");
    // NULL PhysicsBodyData and a NULL owner both give NULL (applyExplosionDamage skips them).
    rig->body({50, 50, 0}, nullptr, false);
    rig->body({50, 50, 0}, nullptr);
    auto owners = host.queryOwners(0, 0, 1, 1);
    require(owners.size() == 2 && !owners[0] && !owners[1], "queryOwners: no data / NULL owner are NULL");
    // An identity no live LevelObject carries.
    RetailPhysicsOwnerState stray{5, 0, 0, 0};
    rig->body({-300, -300, 0}, &stray);
    rejects(rejection([&] { host.queryOwners(-4, -4, -2, -2); }), "no live LevelObject", "queryOwners: unknown owner");
    // An NPC body resolves to the NPC while it is listed; before GameObjectManager::Setup it is unknown.
    auto &npc = rig->npc({300, 300, 0});
    rig->body({300, 300, 0}, &npc.physicsIdentity());
    owners = host.queryOwners(2, 2, 4, 4);
    require(owners.size() == 1 && owners[0] == &npc, "queryOwners resolves the NPC's PhysicAttributes identity");
    require(host.resolveOwner(npc.physicsIdentity()) == &npc, "resolveOwner: the NPC");
    rig->listed = false;
    rejects(rejection([&] { host.resolveOwner(npc.physicsIdentity()); }), "no live LevelObject",
            "resolveOwner without s_gom");
    // SpawnPoint::releaseSpawnObject 0x306569 unlinks the object and parks it in s_spawnPool; its body stays.
    rig->spawnPool[3] = &npc;
    require(host.resolveOwner(npc.physicsIdentity()) == &npc, "resolveOwner: a released object in s_spawnPool");
    rig->pooled = false;
    rejects(rejection([&] { host.resolveOwner(npc.physicsIdentity()); }), "no live LevelObject",
            "resolveOwner without s_gom or s_spawnPool");
    rig->pooled = true;
    rig->spawnPool[3] = nullptr;
    rig->listed = true;
    // A Vehicle's ownerIdentity (Vehicle::Load's Box2DUserInfo owner). Never destroyed (~Vehicle reaches
    // the strict K08 host).
    auto &vehicle = **new std::shared_ptr<RetailVehicle>(
        std::make_shared<RetailVehicle>(rig->level, rig->physics.world(), rig->vehicleHost));
    rig->gom.add(vehicle, 1);
    rig->body({600, 600, 0}, &vehicle.ownerIdentity());
    owners = host.queryOwners(5, 5, 7, 7);
    require(owners.size() == 1 && owners[0] == &vehicle, "queryOwners resolves a Vehicle's owner identity");

    // vt+0x84 / vt+0x50 of the Vehicle: Vehicle::applyDamage 0x30a2e1 (LevelObject +4 bit 2 or the
    // Player as driver) and Vehicle::getHealth 0x307b69 (+920).
    auto plain = std::make_shared<PlainObject>(rig->level);
    rig->vehicleHost.who = plain.get(); // a Player that does not drive it
    vehicle.setHealth(70);
    host.objectApplyDamage(&vehicle, 30, nullptr, true);
    require(host.objectHealth(&vehicle) == 70, "Vehicle::applyDamage without +4 bit 2 or the Player driving: no damage");
    host.storeObjectFlags4(&vehicle, host.objectFlags4(&vehicle) | 4u);
    host.objectApplyDamage(&vehicle, 30, nullptr, true);
    require(host.objectHealth(&vehicle) == 40 && vehicle.tuning().health == 40, "Vehicle::applyDamage: health -= amount");

    // The NPC rows: NPC::applyDamage 0x2fed91 (+4 bit 2: health -= amount, then EvNPC 9 through the K17 host),
    // Character::getHealth, +236, +176, Character::isPlayer, LevelObject +4.
    npc.setHealth(50);
    host.objectApplyDamage(&npc, 20, nullptr, true);
    require(host.objectHealth(&npc) == 50, "NPC::applyDamage without +4 bit 2: no damage");
    npc.storeFlags4(4 | 2);
    rejects(rejection([&] { host.objectApplyDamage(&npc, 20, nullptr, true); }), "RetailCharacterHost::raiseNpcEvent",
            "NPC::applyDamage raises EvNPC 9 through the Character host");
    require(host.objectHealth(&npc) == 30, "NPC::applyDamage: health -= amount before the EvNPC");
    require(host.objectFlags4(&npc) == (4u | 2u), "objectFlags4: LevelObject +4");
    host.storeObjectFlags4(&npc, host.objectFlags4(&npc) & ~2u);
    require(npc.flags() == 4, "storeObjectFlags4 stores LevelObject +4");
    npc.movementState().movementFlags = 0x10400;
    require(host.objectFlags240(&npc) == 0x10400, "objectFlags240: Character +236");
    require(host.objectShadowNode(&npc) == nullptr, "objectShadowNode: Character +176 (unbound)");
    require(host.objectSceneNode(&npc) == nullptr, "objectSceneNode: LevelObject +16 (none)");
    require(!host.objectIsPlayer(&npc), "Character::isPlayer: GetPlayer is another object");
    rig->characterHost.who = &npc;
    require(host.objectIsPlayer(&npc), "Character::isPlayer: GetPlayer");
    rig->tables.category[npc.cachedMetatype()] = 5;
    require(host.objectCategory(&npc) == 5, "objectCategory: s_type[+36]");

    // A LevelObject that is neither a Character, a Vehicle nor a Rocket.
    plain->setType(9);
    rig->tables.category[9] = 3;
    require(host.objectCategory(plain.get()) == 3, "objectCategory of a plain LevelObject");
    rejects(rejection([&] { host.objectFlags240(plain.get()); }), "not a Character", "objectFlags240 on a non-Character");
    rejects(rejection([&] { host.objectShadowNode(plain.get()); }), "not a Character", "objectShadowNode on a non-Character");
    rejects(rejection([&] { host.objectIsPlayer(plain.get()); }), "not a Character", "objectIsPlayer on a non-Character");
    rejects(rejection([&] { host.objectApplyDamage(plain.get(), 1, nullptr, true); }), "vt+0x84",
            "applyDamage on an unported class");
    rejects(rejection([&] { host.objectHealth(plain.get()); }), "vt+0x50", "getHealth on an unported class");
    rejects(rejection([&] { host.objectPosition(plain.get()); }), "requires its current scene",
            "GetPosition of a LevelObject without a scene");
    // NULL objects and nodes (the original dereferences them).
    rejects(rejection([&] { host.objectPosition(nullptr); }), "NULL LevelObject", "objectPosition(NULL)");
    rejects(rejection([&] { host.objectFlags4(nullptr); }), "NULL LevelObject", "objectFlags4(NULL)");
    rejects(rejection([&] { host.storeObjectFlags4(nullptr, 0); }), "NULL LevelObject", "storeObjectFlags4(NULL)");
    rejects(rejection([&] { host.objectCategory(nullptr); }), "NULL LevelObject", "objectCategory(NULL)");
    rejects(rejection([&] { host.setNodeVisible(nullptr, false); }), "NULL ISceneNode", "setNodeVisible(NULL)");
    rejects(rejection([&] { host.setNodePosition(nullptr, {}); }), "NULL ISceneNode", "setNodePosition(NULL)");
    rejects(rejection([&] { host.updateNodeAbsolutePosition(nullptr, true); }), "NULL ISceneNode",
            "updateNodeAbsolutePosition(NULL)");
    rejects(rejection([&] { host.setMaterialFlag(nullptr, 2, false); }), "NULL ISceneNode", "setMaterialFlag(NULL)");
    rejects(rejection([&] { host.restartExplosionTimeline(nullptr); }), "NULL ISceneNode",
            "restartExplosionTimeline(NULL)");
    RetailTimeline timeline;
    rejects(rejection([&] { retailExplosionAnimCallback(timeline, nullptr); }), "NULL ISceneNode",
            "ExplosionAnimCallback(NULL)");
    // Missing resource: CResFileManager has no ./p_explosion_00.bdae in an empty root.
    if (!std::filesystem::exists(root / RetailWorldExplosion::sceneName)) {
        RetailExplosionGlobals globals;
        require(!rejection([&] { rig->host.loadExplosion(globals); }).empty() && !globals.explosion,
                "loadExplosion without ./p_explosion_00.bdae throws and leaves s_explosion NULL");
    }
    std::cout << "boundaries: queryOwners, Vehicle / NPC / plain rows, NULL objects and nodes\n";
}

// ---------------------------------------------------------------- --assets
bool materials(const RetailActorSceneNode &node, bool (*test)(const RetailActorMaterial &)) {
    for (std::size_t i = 0; i < node.materialCount(); ++i)
        if (!test(*node.materialOwner(i)))
            return false;
    for (const auto *child : node.children())
        if (!materials(*child, test))
            return false;
    return true;
}
std::size_t materialTotal(const RetailActorSceneNode &node) {
    std::size_t n = node.materialCount();
    for (const auto *child : node.children())
        n += materialTotal(*child);
    return n;
}

void sceneRows(const std::filesystem::path &root) {
    auto rig = std::make_unique<Rig>(root);
    auto &host = rig->host;
    RetailExplosionGlobals globals;
    host.loadExplosion(globals);
    // Observable state of each original row of `loadExplosion first`.
    std::vector<std::string> port;
    const auto &scene = host.explosionScene();
    require(scene && globals.explosion == &scene->root(), "loadExplosion stores s_explosion");
    {
        // OG-274: GS3DStuff::updateVisibility's s_explosion read (RetailWorldVisibilityNodes) is this scene's root.
        RetailWorldVisibilityNodes nodes(RetailWorldVisibilityPartOwners{
            [&]() { return &host; }, []() -> RetailWorldCharacterCombat * { return nullptr; }});
        require(&nodes.explosionNode(globals.explosion) == &scene->root(), "s_explosion's node is the K15 scene root");
        require(!rejection([&] { nodes.explosionNode(scene->root().children().empty() ? nullptr
                                                                                       : scene->root().children()[0]); })
                     .empty(),
                "an s_explosion that is not the loadExplosion scene is refused");
    }
    auto &node = scene->root();
    if (retailFirstAnimatorTimeline(node))
        port.push_back(std::string("constructScene ") + RetailWorldExplosion::sceneName + " 1 DefaultFactory");
    require(materialTotal(node) > 0, "the explosion scene has materials");
    if (materials(node, [](const RetailActorMaterial &m) { return !(m.state().flags & 2u); }))
        port.push_back("SetMaterialFlag s_explosion 2 0");
    if (materials(node, [](const RetailActorMaterial &m) { return (m.state().flags & 16u) != 0; }))
        port.push_back("SetMaterialFlag s_explosion 16 1");
    if (materials(node, [](const RetailActorMaterial &m) { return m.type() == 13u; }))
        port.push_back("SetMaterialType s_explosion 13");
    if (!node.locallyVisible())
        port.push_back("setVisible s_explosion 0");
    port.push_back("getSceneManager");
    port.push_back("getRootSceneNode");
    for (auto *child : rig->graph.root().children())
        if (child == &node)
            port.push_back("root addChild s_explosion");
    port.push_back("= s_explosion s_explosion");
    compare("loadExplosion first", section("loadExplosion first"), port);
    // The second call changes nothing.
    auto *before = globals.explosion;
    const auto children = rig->graph.root().children().size();
    host.loadExplosion(globals);
    port.clear();
    if (globals.explosion == before && host.explosionScene() == scene && rig->graph.root().children().size() == children)
        port.push_back("= s_explosion s_explosion");
    compare("loadExplosion loaded", section("loadExplosion loaded"), port);

    // drawExplosion 0x32f6dd over the scene (retailDrawExplosion, the OG-198 K10 rows): visible, position,
    // absolute update, flag 2 off, the timeline restart and the shake timer.
    auto *timeline = retailFirstAnimatorTimeline(node);
    require(timeline != nullptr, "the explosion root carries its constructScene(true) animator timeline");
    timeline->setLoop(true);
    timeline->jumpTo(timeline->startTime() + 1);
    const RetailEffectPoint at{100.0f, -50.0f, 3.0f};
    retailDrawExplosion(globals, host, at);
    require(node.locallyVisible(), "drawExplosion: setVisible(true)");
    require(node.position() == at, "drawExplosion: setPosition");
    require(node.absolute()[12] == at[0] && node.absolute()[13] == at[1] && node.absolute()[14] == at[2],
            "drawExplosion: updateAbsolutePosition(true)");
    require(materials(node, [](const RetailActorMaterial &m) { return !(m.state().flags & 2u); }),
            "drawExplosion: SetMaterialFlag(2, false)");
    require(!timeline->getLoop() && timeline->timeMs() == timeline->startTime(), "drawExplosion: setLoop(false), jumpTo(start)");
    require(globals.cameraShakeTimer == 1000.0f, "drawExplosion: s_cameraShakeTimer = 1000");
    // ExplosionAnimCallback 0x32f611 through the callback drawExplosion installed.
    retailExplosionAnimCallback(*timeline, globals.explosion);
    port.clear();
    if (!node.locallyVisible())
        port.push_back("setVisible data 0");
    compare("ExplosionAnimCallback", section("ExplosionAnimCallback"), port);
    // The scene rows directly.
    host.setNodeVisible(&node, true);
    require(node.locallyVisible(), "setNodeVisible(true)");
    host.setMaterialFlag(&node, 2, true);
    require(materials(node, [](const RetailActorMaterial &m) { return (m.state().flags & 2u) != 0; }),
            "setMaterialFlag(2, true) on every material");
    require(host.restartExplosionTimeline(&node), "restartExplosionTimeline with a timeline");

    // objectPosition / objectSceneNode of a LevelObject with a scene (GetPosition 0x31684d: the cached
    // absolute translation).
    auto resource = RetailActorLoadedResource::load(rig->files, RetailWorldExplosion::sceneName);
    auto own = std::make_shared<RetailActorScene>(resource, RetailActorNodeFactory::colladaDefault);
    auto plain = std::make_shared<PlainObject>(rig->level);
    plain->adoptScene(own);
    host.setNodePosition(&own->root(), {7.0f, 8.0f, 9.0f});
    host.updateNodeAbsolutePosition(&own->root(), true);
    require(host.objectSceneNode(plain.get()) == &own->root(), "objectSceneNode: the LevelObject scene root");
    require(host.objectPosition(plain.get()) == RetailEffectPoint{7.0f, 8.0f, 9.0f}, "objectPosition: GetPosition");

    // Lock rows over Lock::s_lock.
    require(host.lockTarget() == nullptr, "Lock::getInstance()->target starts NULL");
    rig->locks.getInstance().setTarget(plain.get());
    require(host.lockTarget() == plain.get(), "lockTarget: Lock +4");
    host.lockClearTarget();
    require(host.lockTarget() == nullptr, "lockClearTarget: Lock::setTarget(0)");
    std::cout << "assets: loadExplosion, drawExplosion, ExplosionAnimCallback, LevelObject scene, Lock rows\n";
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
                throw std::invalid_argument("usage: world_host_explosion_test [--assets <dir>]");
        }
        require(sizeof oracle / sizeof oracle[0] == 64, "oracle rows");
        // A per-process empty directory: world_host_explosion and world_host_explosion_assets run concurrently.
        const auto empty =
            std::filesystem::temp_directory_path() / ("opengangstar_og211_empty_" + std::to_string(_getpid()));
        std::filesystem::create_directories(empty);
        damageRows(empty, false);
        missionAmounts(empty);
        boundaryRows(empty);
        std::filesystem::remove_all(empty);
        if (!assetsDir.empty()) {
            damageRows(assetsDir, true);
            sceneRows(assetsDir);
        }
        std::cout << "world_host_explosion: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "world_host_explosion_test: " << error.what() << '\n';
        return 1;
    }
}
