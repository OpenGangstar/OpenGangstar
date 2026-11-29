// OG-108 Vehicle physics core and OG-109 Vehicle state machine: replays
// original-execution evidence produced by port/build/reviews/OG-108/
// og108_vehicle.py and port/build/reviews/OG-109/og109_vehicle.py (unicorn,
// retail ARM Vehicle functions plus the retail Box2D 2.0.1 compiled into
// libsanangeles.so).
#include "retail_vehicle.h"

#include "retail_actor_deformation.h"
#include "retail_deformation.h"

#include "city_assets.h"
#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
std::uint32_t bits(float value) {
    std::uint32_t r;
    std::memcpy(&r, &value, 4);
    return r;
}
float number(std::uint32_t value) {
    float r;
    std::memcpy(&r, &value, 4);
    return r;
}
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const char *message) {
    bool failed = false;
    try {
        action();
    } catch (const std::exception &) {
        failed = true;
    }
    require(failed, message);
}

struct Hash {
    std::uint64_t value = 1469598103934665603ull;
    std::uint64_t words = 0;
    void add(std::uint32_t word) {
        for (int i = 0; i < 4; ++i) {
            value ^= (word >> (8 * i)) & 0xffu;
            value *= 1099511628211ull;
        }
        ++words;
    }
    void add(float f) { add(bits(f)); }
};

#include "retail_vehicle_original.inc"

// ---- Deterministic terrain shared literally with the original harness.
struct Terrain {
    std::uint32_t kind = 0; // 0 flat, 1 plane
    float base = 0, sx = 0, sy = 0;
    std::array<std::uint16_t, 5> material{};
    std::array<RetailVehiclePoint, 5> normal{};
    std::array<bool, 5> heightmap{};
    float jumpX = 1e30f;
    std::int32_t jumpFlags = 0;
    float at(const RetailVehiclePoint &p) const {
        if (kind == 0)
            return base;
        return p[0] * sx + p[1] * sy + base;
    }
};

using Log = std::vector<std::uint32_t>;

// Host-only boundaries (13..16: loadScene, finishLoadScene, loadExplosion,
// initSounds) are native host calls without an original observable; every
// other entry is an original call the harness records at the same point.
Log observable(const Log &log) {
    static const std::map<std::uint32_t, std::size_t> sizes{{1, 7}, {2, 7}, {3, 5}, {4, 3}, {5, 1}, {6, 1}, {7, 2}, {8, 2},
                                                           {9, 2}, {10, 2}, {11, 2}, {12, 1}, {13, 1}, {14, 1}, {15, 1}, {16, 3}};
    Log out;
    for (std::size_t i = 0; i < log.size();) {
        const auto n = sizes.at(log[i]);
        if (log[i] <= 12)
            out.insert(out.end(), log.begin() + i, log.begin() + i + n);
        i += n;
    }
    return out;
}

struct Attributes final : RetailVehiclePhysicAttributes {
    const Terrain &terrain;
    Log &log;
    std::int32_t slotIndex;
    std::array<bool, 5> ground{};
    Attributes(const Terrain &t, Log &l, std::int32_t i) : terrain(t), log(l), slotIndex(i) {}
    ~Attributes() override { log.push_back(75); } // ~PhysicAttributes0x321325 (host-owned teardown)
    std::uint16_t materialType(std::size_t slot) override { return terrain.material.at(slot); }
    bool hasHeightmap(std::size_t slot) override { return terrain.heightmap.at(slot); }
    RetailVehiclePoint normal(std::size_t slot) override { return terrain.normal.at(slot); }
    float height(const RetailVehiclePoint &p, std::size_t slot, bool detailed) override {
        const float r = terrain.at(p);
        log.insert(log.end(), {1u, bits(p[0]), bits(p[1]), bits(p[2]), std::uint32_t(slot), std::uint32_t(detailed), bits(r)});
        return r;
    }
    float heightFrom(std::size_t source, const RetailVehiclePoint &p, std::size_t target) override {
        const float r = terrain.at(p) + 1.0f; // Distinct non-heightmap lookup.
        log.insert(log.end(), {2u, std::uint32_t(source), bits(p[0]), bits(p[1]), bits(p[2]), std::uint32_t(target), bits(r)});
        return r;
    }
    bool isPositionOnJump(const RetailVehiclePoint &p) override {
        const bool r = p[0] > terrain.jumpX;
        log.insert(log.end(), {3u, bits(p[0]), bits(p[1]), bits(p[2]), std::uint32_t(r)});
        return r;
    }
    std::int32_t jumpFlags() override { return terrain.jumpFlags; }
    void setIsOnGround(std::size_t slot, bool value) override {
        ground.at(slot) = value;
        log.insert(log.end(), {4u, std::uint32_t(slot), std::uint32_t(value)});
    }
    std::int32_t index() override { return slotIndex; }
};

using Node = RetailVehicleNode;
std::uint32_t nodeId(Node n) { return static_cast<std::uint32_t>(n); }

struct Host final : RetailVehicleHost {
    const Terrain &terrain;
    Log &log;
    const RetailLevelObject *playerIdentity = nullptr;
    RetailVehicle *playerCar = nullptr;
    std::int32_t index = 6;
    bool loadBoundaries = true; // OG-108 host-only codes 13..16
    // OG-109 configuration (og109_vehicle.py scenario).
    std::uint32_t nodes = 0;    // bit per RetailVehicleNode present
    bool glassTimeline = true, lightTimeline = true, explosionTimeline = false;
    std::int32_t playing = -1, channel = 3;
    std::uint32_t rand = 1234567, time = 1000;
    std::int32_t carMode = 0;
    std::array<bool, 4> trails{true, true, true, true};
    RetailPhysicsOwnerState *playerHit = nullptr;
    std::vector<RetailPhysicsOwnerState *> characters;
    Host(const Terrain &t, Log &l) : terrain(t), log(l) {}
    void put(std::initializer_list<std::uint32_t> words) { log.insert(log.end(), words); }
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(int count, b2Body &) override {
        require(count == 5, "Vehicle PhysicAttributes has five slots");
        return std::make_unique<Attributes>(terrain, log, index);
    }
    const RetailLevelObject *player() override { return playerIdentity; }
    RetailVehicle *playerVehicle() override { return playerCar; }
    void driftFinished() override { log.push_back(5); }
    void jumpFinished() override { log.push_back(6); }
    void addDistanceDriven(float d) override { put({7u, bits(d)}); }
    void addCurrentDriftDistance(float d) override { put({8u, bits(d)}); }
    void addCurrentJumpDistance(float d) override { put({9u, bits(d)}); }
    void recordOnJump(std::int32_t f) override { put({10u, std::uint32_t(f)}); }
    bool hasLightMounts(RetailVehicle &) override { return false; }
    float rearDamage(RetailVehicle &) override { throw std::logic_error("no light mounts"); }
    std::array<RetailVehiclePoint, 2> lightMountOffsets(RetailVehicle &) override {
        throw std::logic_error("no light mounts");
    }
    void setLightMounts(RetailVehicle &, const RetailVehiclePoint &, const RetailVehiclePoint &) override {
        throw std::logic_error("no light mounts");
    }
    void selectLights(RetailVehicle &, std::int32_t) override { throw std::logic_error("no light mounts"); }
    void lightsOff(RetailVehicle &) override { throw std::logic_error("no light mounts"); }
    // The original writes unknown76 of every present trail; the harness
    // observes the first trail's write.
    void stopTrails(RetailVehicle &) override {
        if (trails[0])
            log.push_back(12);
    }
    void siren(RetailVehicle &, bool) override { throw std::logic_error("no siren fixture"); }
    void loadScene(RetailVehicle &, RetailActorScene &, const CityVehicleDefinition &) override {
        if (loadBoundaries)
            log.push_back(13);
    }
    void finishLoadScene(RetailVehicle &, RetailActorScene &) override {
        if (loadBoundaries)
            log.push_back(14);
    }
    void loadExplosion(RetailVehicle &) override {
        if (loadBoundaries)
            log.push_back(15);
    }
    void initSounds(RetailVehicle &, std::int32_t type, std::int32_t speed) override {
        if (loadBoundaries)
            put({16u, std::uint32_t(type), std::uint32_t(speed)});
    }
    // ---- OG-109 callees (codes shared with og109_vehicle.py).
    bool hasNode(RetailVehicle &, Node n) override { return (nodes >> nodeId(n)) & 1u; }
    void present(Node n) {
        if (!((nodes >> nodeId(n)) & 1u))
            throw std::logic_error("original dereferences an absent vehicle node");
    }
    void setVisible(RetailVehicle &, Node n, bool v) override {
        present(n);
        put({21u, nodeId(n), std::uint32_t(v)});
    }
    void setMaterialType(RetailVehicle &, Node n, std::int32_t t) override { put({22u, nodeId(n), std::uint32_t(t)}); }
    void setMaterialFlag(RetailVehicle &, Node n, std::int32_t f, bool v) override {
        put({23u, nodeId(n), std::uint32_t(f), std::uint32_t(v)});
    }
    void setAlpha(RetailVehicle &, Node n, std::uint8_t a, std::int32_t c) override {
        put({24u, nodeId(n), std::uint32_t(a), std::uint32_t(c)});
    }
    void setColor(RetailVehicle &, Node n, std::uint32_t argb, std::int32_t c) override {
        put({25u, nodeId(n), argb, std::uint32_t(c)});
    }
    void setMaterialFiltering(RetailVehicle &, Node n, bool a, bool b) override {
        put({26u, nodeId(n), std::uint32_t(a), std::uint32_t(b)});
    }
    void setBodyTexture(RetailVehicle &, bool damaged) override {
        present(Node::repairMaterial);
        put({27u, std::uint32_t(damaged)});
    }
    void resetTransform(RetailVehicle &, Node n) override { put({28u, nodeId(n)}); }
    std::optional<RetailVehicleTimeline> timeline(RetailVehicle &, Node n) override {
        present(n);
        put({29u, nodeId(n)});
        if (n == Node::repairGlass && glassTimeline)
            return RetailVehicleTimeline{100, 900};
        if (n == Node::repairLight && lightTimeline)
            return RetailVehicleTimeline{40, 400};
        return std::nullopt;
    }
    void jumpTimeline(RetailVehicle &, Node n, std::int32_t t) override { put({30u, nodeId(n), std::uint32_t(t)}); }
    void setTimelineScale(RetailVehicle &, Node n, float s) override { put({31u, nodeId(n), bits(s)}); }
    bool hasExplosionTimeline(RetailVehicle &) override { return explosionTimeline; }
    void enableSkinning(RetailVehicle &, bool v) override { put({32u, std::uint32_t(v)}); }
    void toggleInterior(RetailVehicle &, bool v) override { put({33u, std::uint32_t(v)}); }
    void enableBackfaceCulling(RetailVehicle &, bool v) override { put({34u, std::uint32_t(v)}); }
    void startExplosionAnimation(RetailVehicle &) override { log.push_back(35); }
    void removeExplosionAnimation(RetailVehicle &) override { log.push_back(36); }
    void resetLights(RetailVehicle &) override { log.push_back(37); }
    void setWheelsVisible(RetailVehicle &, bool v) override { put({38u, std::uint32_t(v)}); }
    void setDoorSoundSuppression(RetailVehicle &, std::int32_t) override {}
    bool isDoorOpened(RetailVehicle &, bool left) override {
        put({63u, std::uint32_t(left)});
        return false;
    }
    bool doorInTransition(RetailVehicle &, bool) override { return false; }
    void closeDoor(RetailVehicle &, bool left) override { put({64u, std::uint32_t(left)}); }
    bool isSoundPlaying(std::int32_t id) override {
        put({40u, std::uint32_t(id)});
        return id == playing;
    }
    std::int32_t playSound(std::int32_t id, bool loop, bool flag) override {
        put({41u, std::uint32_t(id), std::uint32_t(loop), std::uint32_t(flag)});
        return channel;
    }
    void stopSound(std::int32_t id) override { put({42u, std::uint32_t(id)}); }
    std::int32_t lrand48() override {
        rand = (rand * 1103515245u + 12345u) & 0x7fffffffu; // og109_vehicle.py's deterministic stand-in
        put({43u, rand});
        return static_cast<std::int32_t>(rand);
    }
    void saveAndStopRadio(RetailVehicle &) override { log.push_back(44); }
    std::int32_t carSoundMode(RetailVehicle &) override { return carMode; }
    void stopCarSounds(RetailVehicle &) override { carMode = 2; }
    void updateCarSounds(RetailVehicle &, float pitch, std::uint32_t gear) override {
        put({46u, bits(pitch), gear, std::uint32_t(carMode)});
        if (carMode == 2) // UpdateCarSounds0x30822d mode-2 tail (OG-129)
            carMode = 0;
    }
    void stopSiren(RetailVehicle &) override { log.push_back(47); }
    void checkDestination(RetailVehicle &) override { log.push_back(50); }
    void processAIFlags(RetailVehicle &) override { log.push_back(51); }
    std::uint32_t realTime() override {
        put({52u, time});
        return time;
    }
    void killPlayer() override { log.push_back(53); }
    void vehicleDestroyed(RetailVehicle &) override { log.push_back(54); }
    void targetDetectionEnded(RetailVehicle &) override { put({55u, 19u}); }
    void displayOnMinimap(RetailVehicle &, bool a, bool b) override { put({56u, std::uint32_t(a), std::uint32_t(b)}); }
    void taggedKilled() override { log.push_back(57); }
    void recordVehicleSpeed(std::int32_t n) override { put({58u, std::uint32_t(n)}); }
    void recordDamage(std::int32_t n) override { put({59u, std::uint32_t(n)}); }
    void recordDestroyedVehicle(RetailVehicle &) override { log.push_back(60); }
    bool blockingCommandsSkipped() override {
        log.push_back(61);
        return false;
    }
    void freeTrails(RetailVehicle &) override {
        for (std::uint32_t i = 0; i < 4; ++i)
            if (trails[i]) {
                put({62u, i});
                trails[i] = false;
            }
    }
    void drawExplosion(const RetailVehiclePoint &p, const RetailVehiclePoint &size) override {
        put({65u, bits(p[0]), bits(p[1]), bits(p[2]), bits(size[0]), bits(size[1]), bits(size[2])});
    }
    void applyExplosionDamage(RetailVehicle &, const RetailVehiclePoint &p, float radius, std::int32_t d) override {
        put({66u, bits(p[0]), bits(p[1]), bits(p[2]), bits(radius), std::uint32_t(d)});
    }
    std::vector<RetailPhysicsOwnerState **> characterLastHitVehicles() override {
        std::vector<RetailPhysicsOwnerState **> result;
        for (auto &c : characters)
            result.push_back(&c);
        return result;
    }
    RetailPhysicsOwnerState *&playerLastHitVehicle() override { return playerHit; }
    const RetailVehicle *playerMoveTarget() override { return nullptr; }
    void playerLeaveDestroyedVehicle() override { log.push_back(70); }
    void playerStopMovingTo() override { log.push_back(71); }
    void destroyCarSounds(RetailVehicle &) override { log.push_back(72); }
    void dropExplosionAnimator(RetailVehicle &) override { log.push_back(73); }
    void removeShadow(RetailVehicle &) override { log.push_back(74); }
    void vehicleDeactivated(RetailVehicle &) override { log.push_back(79); }
    void setTrailSegmentWidth(float w) override { put({80u, bits(w)}); }
    void startCarSounds(RetailVehicle &) override { carMode = 1; }
    void setupSceneNode(RetailVehicle &, int, RetailActorScene &, int, void **) override {
        throw std::logic_error("Vehicle::setupSceneNode is not reached by the vehicle fixtures.");
    }
};

// ---- LevelObject world (genuine owners, test-owned player/lock/highlight).
struct NoLock final : RetailLevelObjectLock {
    Log *log = nullptr;
    const RetailTargetEntity *target = nullptr; // Lock+4
    void setTarget(const std::shared_ptr<RetailTargetEntity> &value) override {
        target = value.get();
        if (log)
            log->insert(log->end(), {68u, value ? 1u : 0u});
    }
    bool targets(const RetailTargetEntity &e) override { return target == &e; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in OG-108 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("metatype factory not part of OG-108");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};

std::shared_ptr<const RetailActorSceneSource> carSource(const RetailSkinBoundingBox &box,
                                                        const RetailVehiclePoint &front,
                                                        const RetailVehiclePoint &rear) {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "og108_car.bdae";
    m.materialCatalog = {{"material", CityMaterial{}}};
    CityMesh mesh;
    mesh.name = "car_body-mesh-morpher-skin";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.buffers.push_back({"symbol", {0, 1, 2}});
    mesh.rawBoundsCm = box;
    m.meshes.push_back(mesh);
    auto node = [](const std::string &name, const RetailVehiclePoint &t) {
        CityNode n{};
        n.name = name;
        n.parent = 0;
        n.translation = t;
        n.rotation = {0, 0, 0, 1};
        n.scale = {1, 1, 1};
        return n;
    };
    CityNode body = node("car_body-node", {0, 0, 0});
    body.parent = -1;
    m.nodes.push_back(body);
    CityNode skin = node("car_body-mesh-morpher-skin-holder", {0, 0, 0});
    skin.geometry.push_back({"", "car_body-mesh-morpher-skin", {{"", "", 0}}});
    skin.instances.push_back({3, 0, "", "car_body-mesh-morpher-skin", false});
    m.nodes.push_back(skin);
    m.nodes.push_back(node("wheel_front_left-node", front));
    m.nodes.push_back(node("wheel_front_right-node", {-front[0], front[1], front[2]}));
    m.nodes.push_back(node("wheel_back_left-node", rear));
    m.nodes.push_back(node("wheel_back_right-node", {-rear[0], rear[1], rear[2]}));
    m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    return result;
}

struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source;
    std::shared_ptr<RetailActorLoadedResource> loaded;
    std::vector<std::shared_ptr<RetailActorScene>> made;
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        auto scene = loaded ? std::make_shared<RetailActorScene>(loaded) : std::make_shared<RetailActorScene>(source);
        made.push_back(scene);
        return scene;
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        throw std::logic_error("constructNode not used by vehicle fixtures");
    }
};

// DestroyBody observation: Box2D says goodbye to every shape of a body being
// destroyed; the first shape of each body records its identity (code 76).
struct Goodbye final : b2DestructionListener {
    Log *log = nullptr;
    std::array<const b2Body *, 3> bodies{};
    const b2Body *last = nullptr;
    void SayGoodbye(b2Joint *) override {}
    void SayGoodbye(b2Shape *shape) override {
        const b2Body *body = shape->GetBody();
        if (!log || body == last)
            return;
        last = body;
        for (std::uint32_t i = 0; i < 3; ++i)
            if (bodies[i] == body)
                log->insert(log->end(), {76u, i});
    }
};

// Physics world exactly as PhysicAttributes::InitWorld builds it.
struct PhysicsWorld {
    Goodbye goodbye;
    b2AABB bounds() {
        b2AABB b;
        b.lowerBound.Set(-2000.0f, -2000.0f);
        b.upperBound.Set(2000.0f, 2000.0f);
        return b;
    }
    b2World world{bounds(), b2Vec2(0.0f, 0.0f), true};
    PhysicsWorld() {
        world.SetDestructionListener(&goodbye);
        world.SetPositionCorrection(true);
        world.SetContinuousPhysics(false);
        b2BodyDef ground;
        world.CreateBody(&ground);
    }
};

struct Rig {
    Log log;
    Terrain terrain;
    Host host{terrain, log};
    PhysicsWorld physics;
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    Factory factory;
    std::shared_ptr<RetailVehicle> vehicle;
    Rig() { tables.setup(); }
    ~Rig() { vehicle.reset(); }
};

// ---- Scenario controls: the same literal script as og108_vehicle.py.
RetailVehicleControls script(const OriginalScenario &s, int frame, float speed, const RetailVehicle::Tuning &t) {
    RetailVehicleControls c;
    c.speed = speed;
    c.direction = 1;
    c.aiSpeed = s.ai ? 12.0f : 0.0f;
    std::uint32_t extra = s.ai ? 0x800u : 0u;
    if (s.chase)
        extra |= 0x10000000u;
    if (frame < 60) {
        c.coasting = true;
    } else if (frame < 240) {
        c.driveForce = t.forwardForce;
        c.flags = 1;
    } else if (frame < 360) {
        c.driveForce = t.forwardForce;
        c.flags = 1 | 4;
        c.turnLeft = true;
        c.turnAmount = 0.6f;
    } else if (frame < 420) {
        c.driveForce = -t.brakeForce;
        c.flags = 2 | 4;
        c.turnLeft = true;
        c.turnAmount = 1.0f;
    } else if (frame < 480) {
        c.driveForce = t.forwardForce * 0.5f;
        c.flags = 1 | 4;
        c.turnLeft = false;
        c.turnAmount = 0.35f;
    } else if (frame < 540) {
        c.driveForce = -t.reverseForce;
        c.flags = 2;
        c.direction = 3;
    } else {
        c.coasting = true;
    }
    c.flags |= extra;
    c.stopDrag = s.stopDragFrame >= 0 && frame == s.stopDragFrame;
    return c;
}

void addBody(Hash &h, std::vector<std::uint32_t> *out, const b2Body &b) {
    const b2XForm &x = b.GetXForm();
    const float words[] = {x.position.x, x.position.y, x.R.col1.x, x.R.col1.y, x.R.col2.x, x.R.col2.y,
                           b.GetWorldCenter().x, b.GetWorldCenter().y, b.GetLocalCenter().x, b.GetLocalCenter().y,
                           b.GetAngle(), b.GetLinearVelocity().x, b.GetLinearVelocity().y, b.GetAngularVelocity(),
                           b.GetMass(), b.GetInertia()};
    for (float f : words) {
        h.add(f);
        if (out)
            out->push_back(bits(f));
    }
    const std::uint32_t sleeping = b.IsSleeping() ? 1u : 0u;
    h.add(sleeping);
    if (out)
        out->push_back(sleeping);
}

std::vector<std::uint32_t> vehicleWords(RetailVehicle &v) {
    std::vector<std::uint32_t> w;
    for (const auto &p : v.wheelPositions())
        for (float f : p)
            w.push_back(bits(f));
    for (const auto *a : {&v.suspension(), &v.previousSuspension(), &v.wheelVelocity(), &v.groundHeights()})
        for (float f : *a)
            w.push_back(bits(f));
    for (bool c : v.wheelContacts())
        w.push_back(c);
    for (const auto &k : v.springs())
        for (float f : {k.mass, k.offset, k.velocity})
            w.push_back(bits(f));
    for (float f : {v.skid(), v.objectGroundHeight(), v.settleTimer()})
        w.push_back(bits(f));
    w.push_back(v.onJump());
    w.push_back(v.airborne());
    w.push_back(v.stopFlags());
    w.push_back(v.vehicleFlags());
    for (float f : v.previousPosition())
        w.push_back(bits(f));
    for (float f : v.eulerDegrees())
        w.push_back(bits(f));
    auto &root = v.sceneNode()->root();
    for (float f : root.rotation())
        w.push_back(bits(f));
    for (float f : root.position())
        w.push_back(bits(f));
    for (float f : root.absolute())
        w.push_back(bits(f));
    return w;
}

struct Outcome {
    std::vector<std::uint64_t> frameHashes;
    std::uint64_t createHash = 0, loadHash = 0;
    std::uint64_t words = 0;
    std::vector<std::uint32_t> finalState;
};

// Vehicle definition from the recorded payload words; strings are not used by
// the physics core (host loadScene receives the definition).
CityVehicleDefinition definitionOf(const OriginalScenario &s) {
    CityVehicleDefinition d{};
    d.name = s.name;
    d.model = "og108_car.bdae";
    d.objectFields = {s.objectFlags, s.fields[0], s.fields[1], s.fields[2]};
    d.poolSize = 1;
    d.position = {s.position[0], s.position[1], s.position[2]};
    d.rotation = {s.rotation[0], s.rotation[1], s.rotation[2]};
    d.scale = {1, 1, 1};
    std::copy(std::begin(s.words), std::end(s.words), d.vehicleWords.begin());
    for (std::uint32_t offset : {84u, 108u, 116u, 132u, 172u})
        d.textFields[offset] = "";
    return d;
}

Hash tuneHash(const RetailVehicle::Tuning &t) {
    Hash h;
        for (std::uint32_t w : {std::uint32_t(t.vehicleIndex), std::uint32_t(t.value928), std::uint32_t(t.kind),
                            std::uint32_t(t.gearProfile), bits(t.forwardForce), bits(t.brakeForce),
                            bits(t.reverseForce), t.mass, bits(t.weight), bits(t.coastDrag), bits(t.steeringLimit),
                            bits(t.skidThreshold), bits(t.maxSpeed), std::uint32_t(t.defaultRadioStation),
                            t.sensorWidth, t.sensorLength, bits(t.springRate), bits(t.damping),
                            bits(t.upperTravel), bits(t.lowerTravel), t.tireWidth, t.tireLength,
                            std::uint32_t(t.repairPrice), bits(t.steerSpeedFactor), bits(t.steerScale),
                            bits(t.damageFactor), std::uint32_t(t.maxHealth), std::uint32_t(t.health)})
        h.add(w);
    for (auto c : t.camera)
        h.add(std::uint32_t(c));
    h.add(bits(t.entryAnimationScale));
    h.add(bits(t.doorAnimationScale));
    h.add(std::uint32_t(t.driverMetatype));
    h.add(std::uint32_t(t.driverBehavior));
    return h;
}

Outcome run(const OriginalScenario &s, bool trace) {
    Rig rig;
    rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
    auto &record = rig.metatypes.records[s.metatype];
    record.type = 3;
    record.name = s.name;
    record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
    rig.terrain.kind = s.terrainKind;
    rig.terrain.base = s.terrain[0];
    rig.terrain.sx = s.terrain[1];
    rig.terrain.sy = s.terrain[2];
    rig.terrain.jumpX = s.terrain[3];
    rig.terrain.jumpFlags = s.jumpFlags;
    for (int i = 0; i < 5; ++i) {
        rig.terrain.material[i] = s.material[i];
        rig.terrain.heightmap[i] = s.heightmap[i] != 0;
        rig.terrain.normal[i] = {s.normal[i][0], s.normal[i][1], s.normal[i][2]};
    }
    rig.factory.source = carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}},
                                   {s.front[0], s.front[1], s.front[2]}, {s.rear[0], s.rear[1], s.rear[2]});
    rig.vehicle = std::make_shared<RetailVehicle>(rig.level, rig.physics.world, rig.host);
    RetailVehicle &v = *rig.vehicle;
    // A distinct LevelObject identity stands for the Player Character.
    auto playerObject = std::make_shared<RetailLevelObject>(rig.level);
    rig.host.playerIdentity = playerObject.get();
    if (s.playerDriver)
        v.setDriver(playerObject.get());
    if (s.chase)
        rig.host.playerCar = &v;
    v.load(definitionOf(s), 3, rig.factory);
    Outcome out;
    {
        const Hash h = tuneHash(v.tuning());
        out.loadHash = h.value;
        out.words += h.words;
    }
    {
        Hash h;
        std::vector<std::uint32_t> dump;
        for (b2Body *b : {v.body(), v.frontWheelBody(), v.rearWheelBody()})
            addBody(h, trace ? &dump : nullptr, *b);
        for (auto w : vehicleWords(v)) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : observable(rig.log))
            h.add(w);
        out.createHash = h.value;
        out.words += h.words;
        if (trace) {
            std::printf("create");
            for (auto w : dump)
                std::printf(" %08x", w);
            std::printf(" | log");
            for (auto w : observable(rig.log))
                std::printf(" %x", w);
            std::printf("\n");
        }
    }
    struct Vehicles final : RetailWorldVehicles {
        RetailVehicle &v;
        explicit Vehicles(RetailVehicle &x) : v(x) {}
        std::size_t size() const override { return 1; }
        void updateFrame(std::size_t, std::int32_t) override {}
        void updatePhysics(std::size_t, float seconds) override { v.updatePhysic(seconds); }
        void synchronizePhysics(std::size_t) override { v.stepPhysic(); }
    } vehicles{v};
    RetailWorldStepState state;
    RetailWorldUpdate update(rig.physics.world, state);
    for (int frame = 0; frame < s.frames; ++frame) {
        rig.log.clear();
        const b2Vec2 velocity = v.body()->GetLinearVelocity();
        const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
        v.applyControls(script(s, frame, speed, v.tuning()));
        // One fixed step per frame: 17 ms after a 0 ms start leaves the
        // accumulator below the next step, exactly once per frame here.
        state.accumulatorSeconds = 0;
        update.advance(17, vehicles);
        require(state.completedSteps == 1, "one fixed physics step per scripted frame");
        Hash h;
        std::vector<std::uint32_t> dump;
        for (b2Body *b : {v.body(), v.frontWheelBody(), v.rearWheelBody()})
            addBody(h, trace ? &dump : nullptr, *b);
        for (auto w : vehicleWords(v)) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : observable(rig.log))
            h.add(w);
        out.frameHashes.push_back(h.value);
        out.words += h.words;
        if (frame + 1 == s.frames)
            out.finalState = dump;
        if (trace) {
            std::printf("frame %d", frame);
            for (auto w : dump)
                std::printf(" %08x", w);
            std::printf(" | log");
            for (auto w : observable(rig.log))
                std::printf(" %x", w);
            std::printf("\n");
        }
    }
    return out;
}

// ---- OG-109: Update / collision / explode / repair / ~Vehicle replay.
// Same nested ordinary/morph/skin body shape as the retail vehicle resources
// (retail_car_factory.cpp): a CarFactory CCarMorphingMesh with two authored
// damage targets, bound as the vehicle's repairVisualState.
std::shared_ptr<RetailActorSceneSource> damageFixture() {
    auto source = std::make_shared<RetailActorSceneSource>();
    auto &model = source->model;
    model.path = "og109_damage.bdae";
    model.materialCatalog.push_back({"material", {}});
    for (const char *uid : {"base", "front", "back"}) {
        CityMesh mesh;
        mesh.name = uid;
        mesh.floatNormals = true;
        for (unsigned i = 0; i < 16; ++i) {
            mesh.positions.push_back({float(i + 1), float(i + 2), float(i + 3)});
            mesh.normals.push_back({0, 1, 0});
        }
        mesh.buffers.push_back({"", {2, 3, 4, 4, 5, 6}});
        mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -2, -3}, {4, 5, 6}}};
        model.meshes.push_back(std::move(mesh));
    }
    model.morphControllers.push_back({"morph", "base", 0, {{1, 0}, {2, 0}}});
    auto node = [](const char *uid, const char *scope) {
        CityNode result{};
        result.name = uid;
        result.jointName = scope;
        result.parent = -1;
        result.rotation = {0, 0, 0, 1};
        result.scale = {1, 1, 1};
        return result;
    };
    model.nodes = {node("body", ""), node("Bip01-node", "Bone")};
    model.nodes[0].geometry.push_back({{}, "base", {{{}, "material", 0}}});
    model.nodes[0].instances.push_back({2, 0, {}, "skin", false});
    model.visualScenes.push_back({"visual", "visual", 0, model.nodes.size()});
    CitySkin skin{};
    skin.meshName = "base";
    skin.controllerUid = "skin";
    skin.sourceUid = "morph";
    skin.bindShape = retailSceneIdentity;
    skin.joints.push_back({1, retailSceneIdentity, "Bone"});
    skin.vertices.resize(16, {{0, 1}});
    skin.jointBoundsCm = std::vector<RetailSkinBoundingBox>{};
    source->skins.push_back(std::move(skin));
    return source;
}

struct DamageMorph {
    std::shared_ptr<RetailActorScene> scene;
    std::shared_ptr<RetailActorDeformationPipeline> pipeline;
    RetailDeformationMesh *morph = nullptr;
    DamageMorph() {
        scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(damageFixture()));
        pipeline = RetailActorDeformationPipeline::create(scene, RetailColladaFactory::carFactory);
        for (const auto &resource : scene->meshes())
            if (resource->skin() && resource->baseMesh().morphRuntime())
                morph = &pipeline->process(resource->baseMesh());
        require(morph && morph->carMorph(), "CarFactory CCarMorphingMesh fixture");
    }
    float weight(std::size_t i) const { return morph->morphRuntime()->controller().targets.at(i).weight; }
};

std::vector<std::uint32_t> words109(RetailVehicle &v, const Host &host, const DamageMorph *morph) {
    const auto s = v.state();
    std::vector<std::uint32_t> w;
    for (float f : {s.driveForce, s.speed})
        w.push_back(bits(f));
    for (std::int32_t i : {s.direction, s.previousDirection})
        w.push_back(std::uint32_t(i));
    w.push_back(s.gear);
    for (float f : {s.gearProgress, s.enginePitchSpeed, s.enginePitchFalloff, s.accelerationAmount, s.brakeAmount,
                    s.brakeTimer})
        w.push_back(bits(f));
    w.push_back(std::uint32_t(s.stopTime));
    w.push_back(std::uint32_t(s.driveSfxState));
    w.push_back(bits(s.impactSpeed));
    for (float f : s.impactFront)
        w.push_back(bits(f));
    for (float f : s.heading)
        w.push_back(bits(f));
    for (float f : {s.energy, s.energyDelta, s.wheelSpin})
        w.push_back(bits(f));
    for (std::int32_t i : {s.waitElapsed, s.deathTimer, s.health, s.maxHealth})
        w.push_back(std::uint32_t(i));
    w.push_back(v.driveFlags());
    w.push_back(bits(v.steeringAmount()));
    for (std::uint32_t b : {std::uint32_t(s.coasting), std::uint32_t(s.airborneSound), std::uint32_t(v.stopFlags()),
                            std::uint32_t(s.exploding), std::uint32_t(s.explosionFinished), std::uint32_t(s.explosionFlag),
                            std::uint32_t(s.skidSoundPlaying), std::uint32_t(s.damageTexture),
                            std::uint32_t(s.immobilized), std::uint32_t(v.steeringLeft())})
        w.push_back(b);
    auto &root = v.sceneNode()->root();
    for (const char *uid : {"wheel_front_left-node", "wheel_front_right-node", "wheel_back_left-node",
                            "wheel_back_right-node"})
        for (float f : root.findUid(uid)->rotation())
            w.push_back(bits(f));
    if (morph) {
        w.push_back(bits(morph->weight(0)));
        w.push_back(bits(morph->weight(1)));
        w.push_back(morph->morph->carPreparationArmed() ? 1u : 0u);
    } else {
        w.insert(w.end(), {0u, 0u, 0u});
    }
    w.push_back(v.flags()); // the real LevelObject flags4 word
    return w;
}

struct Outcome109 {
    std::vector<std::uint64_t> frameHashes;
    std::vector<std::uint32_t> teardown;
    std::uint64_t words = 0;
    std::uint32_t morphStores = 0;
};

Outcome109 run109(const OriginalScenario109 &t, bool trace) {
    const OriginalScenario &s = originalScenarios[t.base];
    Outcome109 out;
    auto rig = std::make_unique<Rig>();
    rig->host.loadBoundaries = false;
    rig->metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
    auto &record = rig->metatypes.records[s.metatype];
    record.type = 3;
    record.name = s.name;
    record.sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
    rig->terrain.kind = s.terrainKind;
    rig->terrain.base = s.terrain[0];
    rig->terrain.sx = s.terrain[1];
    rig->terrain.sy = s.terrain[2];
    rig->terrain.jumpX = s.terrain[3];
    rig->terrain.jumpFlags = s.jumpFlags;
    for (int i = 0; i < 5; ++i) {
        rig->terrain.material[i] = s.material[i];
        rig->terrain.heightmap[i] = s.heightmap[i] != 0;
        rig->terrain.normal[i] = {s.normal[i][0], s.normal[i][1], s.normal[i][2]};
    }
    rig->factory.source = carSource({{{s.box[0], s.box[1], s.box[2]}, {s.box[3], s.box[4], s.box[5]}}},
                                    {s.front[0], s.front[1], s.front[2]}, {s.rear[0], s.rear[1], s.rear[2]});
    Host &host = rig->host;
    host.nodes = t.nodes | (1u << nodeId(Node::scene)) | (1u << nodeId(Node::interior)) | (1u << nodeId(Node::skin));
    host.glassTimeline = t.glassTimeline;
    host.lightTimeline = t.lightTimeline;
    host.explosionTimeline = t.explosionTimeline;
    host.playing = t.playing;
    rig->targets.lockOwner.log = &rig->log;
    rig->vehicle = std::make_shared<RetailVehicle>(rig->level, rig->physics.world, host);
    RetailVehicle &v = *rig->vehicle;
    auto playerObject = std::make_shared<RetailLevelObject>(rig->level);
    host.playerIdentity = playerObject.get();
    if (t.playerDriver)
        v.setDriver(playerObject.get());
    if (t.chase)
        host.playerCar = &v;
    v.load(definitionOf(s), 3, rig->factory);
    std::unique_ptr<DamageMorph> morph;
    if (t.morph) {
        morph = std::make_unique<DamageMorph>();
        v.bindDamageMorph(morph->morph);
    }
    rig->log.clear(); // Load already ran CreateBody (unpooled path), as the harness CreateBody.
    rig->physics.goodbye.bodies = {v.body(), v.frontWheelBody(), v.rearWheelBody()};
    struct Vehicles final : RetailWorldVehicles {
        RetailVehicle &v;
        explicit Vehicles(RetailVehicle &x) : v(x) {}
        std::size_t size() const override { return 1; }
        void updateFrame(std::size_t, std::int32_t elapsed) override { v.update(elapsed); }
        void updatePhysics(std::size_t, float seconds) override { v.updatePhysic(seconds); }
        void synchronizePhysics(std::size_t) override { v.stepPhysic(); }
    } vehicles{v};
    RetailWorldStepState state;
    RetailWorldUpdate update(rig->physics.world, state);
    std::size_t next = 0;
    for (int frame = 0; frame < t.frames; ++frame) {
        rig->log.clear();
        host.time += 17;
        // Vehicle::step stand-in (step is not ported), the same explicit inputs
        // og109_vehicle.py writes: velocity history, basisY and the
        // flags344 &= ~15 / turn reset.
        const b2Vec2 body = v.body()->GetLinearVelocity();
        RetailVehicleMotion m = v.motionState();
        if (frame > 0) {
            m.previousVelocity = m.velocity;
            m.velocity[0] = body.x;
            m.velocity[1] = body.y;
            const auto st = v.state();
            RetailVehicleControls c;
            c.driveForce = st.driveForce;
            c.coasting = st.coasting;
            c.speed = st.speed;
            c.aiSpeed = v.aiSpeed();
            c.turnLeft = false;
            c.turnAmount = 0.0f;
            c.flags = v.driveFlags() & ~15u;
            c.stopDrag = (v.stopFlags() & 1u) != 0;
            c.direction = st.direction;
            v.applyControls(c);
        }
        // The morph consumer (CCarMorphingMesh::onPrepare 0x309339) closes the
        // gate each frame, so the gate word shows this frame's stores.
        if (morph) {
            morph->morph->prepare(0, 0);
            require(!morph->morph->carPreparationArmed(), "morph prepare consumes the gate");
        }
        const double angle = v.body()->GetAngle();
        m.basisY = {static_cast<float>(-angle * 0.25), static_cast<float>(1.0 - angle * angle * 0.03), 0.0f};
        v.setMotion(m);
        for (; next < std::size_t(t.eventCount) && t.events[next].frame == frame; ++next) {
            const OriginalEvent &e = t.events[next];
            switch (e.kind) {
            case 1: v.accelerate(number(e.a)); break;
            case 2: v.brake(number(e.a)); break;
            case 3: v.turn(e.a != 0, number(e.b)); break;
            case 4: v.setScriptedControls(number(e.a), number(e.b), number(e.c)); break;
            case 5: v.startDriving(); break;
            case 6: v.collision({number(e.a), number(e.b), number(e.c)}, static_cast<std::int32_t>(e.d)); break;
            case 7: v.applyDamage(static_cast<std::int32_t>(e.a)); break;
            case 8: v.postExplosion(); break;
            case 9: v.repair(); break;
            case 10: v.explode(); break;
            case 12: rig->targets.lockOwner.target = e.a ? &v : nullptr; break;
            case 13: rig->terrain.material.at(e.a) = static_cast<std::uint16_t>(e.b); break;
            default: throw std::logic_error("unknown OG-109 event");
            }
        }
        state.accumulatorSeconds = 0;
        update.advance(17, vehicles);
        require(state.completedSteps == 1, "one fixed physics step per scripted frame");
        Hash h;
        std::vector<std::uint32_t> dump;
        for (b2Body *b : {v.body(), v.frontWheelBody(), v.rearWheelBody()})
            addBody(h, &dump, *b);
        for (auto w : vehicleWords(v)) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : words109(v, host, morph.get())) {
            h.add(w);
            dump.push_back(w);
        }
        for (auto w : rig->log)
            h.add(w);
        out.frameHashes.push_back(h.value);
        out.words += h.words;
        if (trace) {
            std::printf("frame %d", frame);
            for (auto w : dump)
                std::printf(" %08x", w);
            std::printf(" | log");
            for (auto w : rig->log)
                std::printf(" %x", w);
            std::printf("\n");
        }
    }
    // Teardown: notifyHitNPCofDespawn over the GOM Characters (A hit by this
    // vehicle, C hit by another, D hit by this) and the Player, then ~Vehicle.
    RetailPhysicsOwnerState other{};
    host.characters = {&v.ownerIdentity(), &other, &v.ownerIdentity()};
    host.playerHit = t.playerHit ? &v.ownerIdentity() : nullptr;
    rig->log.clear();
    v.notifyHitNPCofDespawn();
    const RetailPhysicsOwnerState *self = &v.ownerIdentity();
    // Object B is a category-3 vehicle: its word is never examined, so it
    // still names this vehicle.
    rig->log.insert(rig->log.end(), {std::uint32_t(host.characters[0] == self), 1u, std::uint32_t(host.characters[1] == self),
                                     std::uint32_t(host.characters[2] == self), std::uint32_t(host.playerHit == self)});
    rig->physics.goodbye.log = &rig->log;
    rig->vehicle.reset();
    rig->physics.goodbye.log = nullptr;
    out.teardown = rig->log;
    if (trace) {
        std::printf("teardown");
        for (auto w : out.teardown)
            std::printf(" %x", w);
        std::printf("\n");
    }
    return out;
}

// ---- toEulerDegree / Load decode evidence over retail payloads (assets mode).
void dumpAssets(const std::string &directory) {
    ResourceFileSystem files(directory);
    const auto catalogue = loadCityMetatypeCatalog(files);
    for (std::size_t id = 0; id < catalogue.records.size(); ++id) {
        const auto &record = catalogue.records[id];
        if (record.type != 3)
            continue;
        const auto car = readCityVehicleDefinition(record);
        std::printf("car %zu %s %s", id, record.name.c_str(), car.model.c_str());
        std::printf(" payload ");
        for (unsigned char byte : record.encoded)
            std::printf("%02x", byte);
        std::printf(" fields %d %d %d %d", car.objectFields[0], car.objectFields[1], car.objectFields[2],
                    car.objectFields[3]);
        std::printf(" words");
        for (auto w : car.vehicleWords)
            std::printf(" %d", w);
        try {
            auto loaded = RetailActorLoadedResource::load(files, car.model);
            RetailActorScene scene(loaded);
            auto *skin = scene.root().findUid("car_body-mesh-morpher-skin");
            auto *front = scene.root().findUid("wheel_front_left-node");
            auto *rear = scene.root().findUid("wheel_back_left-node");
            if (skin && front && rear) {
                const auto box = skin->boundingBox();
                std::printf(" box %08x %08x %08x %08x %08x %08x", bits(box[0][0]), bits(box[0][1]), bits(box[0][2]),
                            bits(box[1][0]), bits(box[1][1]), bits(box[1][2]));
                std::printf(" front %08x %08x %08x rear %08x %08x %08x", bits(front->position()[0]),
                            bits(front->position()[1]), bits(front->position()[2]), bits(rear->position()[0]),
                            bits(rear->position()[1]), bits(rear->position()[2]));
            } else
                std::printf(" missing-nodes");
        } catch (const std::exception &e) {
            std::printf(" scene-error %s", e.what());
        }
        std::printf("\n");
    }
}

// Vehicle::Load over every actual retail tag-3 record (original pooled path).
std::size_t assetLoads(const std::string &directory) {
    ResourceFileSystem files(directory);
    const auto catalogue = loadCityMetatypeCatalog(files);
    std::size_t checked = 0;
    for (const auto &expected : originalLoads) {
        Rig rig;
        rig.metatypes = catalogue;
        rig.factory.source = carSource({{{-1, -1, -1}, {1, 1, 1}}}, {1, 1, 0}, {1, -1, 0});
        RetailVehicle v(rig.level, rig.physics.world, rig.host);
        const auto &record = catalogue.records.at(static_cast<std::size_t>(expected.metatype));
        require(record.type == 3, "retail Car metatype");
        v.load(record, rig.factory);
        require(v.cachedMetatype() == expected.metatype, "Load resolves the metatype by name");
        require(!v.body(), "pooled Load creates no body");
        require(tuneHash(v.tuning()).value == expected.hash, "Vehicle::Load fields differ from original: " + record.name);
        ++checked;
    }
    return checked;
}

std::size_t mathRows() {
    std::size_t words = 0;
    for (const auto &r : originalMath) {
        RetailSceneQuaternion q, q2;
        RetailVehiclePoint v;
        for (int i = 0; i < 4; ++i) {
            q[i] = number(r.q[i]);
            q2[i] = number(r.q2[i]);
        }
        for (int i = 0; i < 3; ++i)
            v[i] = number(r.v[i]);
        const auto euler = retailVehicleToEulerDegree(q);
        const auto prod = retailVehicleMultiply(q, q2);
        const auto rot = retailVehicleRotate(q, v);
        for (int i = 0; i < 3; ++i) {
            require(bits(euler[i]) == r.euler[i], "toEulerDegree differs from original");
            require(bits(rot[i]) == r.rot[i], "quaternion*vector differs from original");
        }
        for (int i = 0; i < 4; ++i)
            require(bits(prod[i]) == r.prod[i], "quaternion*quaternion differs from original");
        words += 10;
    }
    return words;
}

void contracts() {
    // Required owners reject absent producers rather than inventing physics.
    const OriginalScenario &s = originalScenarios[0];
    Rig rig;
    rig.metatypes.records.resize(static_cast<std::size_t>(s.metatype) + 1);
    rig.metatypes.records[s.metatype].type = 3;
    rig.metatypes.records[s.metatype].name = s.name;
    rig.metatypes.records[s.metatype].sourceNameLength = static_cast<std::uint32_t>(std::strlen(s.name));
    rig.factory.source = carSource({{{-1, -2, -1}, {1, 2, 1}}}, {80, 120, 0}, {80, -120, 0});
    RetailVehicle detached(rig.level, rig.physics.world, rig.host);
    rejects([&] { detached.createBody(); }, "CreateBody without a skin node rejects");
    rejects([&] { detached.stepPhysic(); }, "stepPhysic without a scene rejects");
    CityMetatypeRecord wrong;
    wrong.type = 5;
    wrong.encoded = {0, 0, 0, 5};
    rejects([&] { (void)readCityVehicleDefinition(wrong); }, "non-Car record rejects");
    // Clamp of the original keeps NaN at the high bound through suspension.
    RetailVehicleControls c;
    c.flags = 0xffffffffu;
    detached.applyControls(c);
    require(detached.vehicleFlags() == ((8388608u & ~RetailVehicleControls::flagMask) | RetailVehicleControls::flagMask),
            "controls replace only controller-owned flag bits");
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--dump-assets") {
            dumpAssets(argv[2]);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--trace") {
            const int index = std::stoi(argv[2]);
            run(originalScenarios[index], true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--trace109") {
            run109(originalScenarios109[std::stoi(argv[2])], true);
            return 0;
        }
        contracts();
        const std::size_t math = mathRows();
        std::size_t loads = 0;
        if (argc == 3 && std::string(argv[1]) == "--assets")
            loads = assetLoads(argv[2]);
        std::uint64_t words = 0, frames = 0;
        for (std::size_t i = 0; i < std::size(originalScenarios); ++i) {
            const auto &s = originalScenarios[i];
            const auto out = run(s, false);
            require(out.loadHash == s.loadHash, std::string("Load field mismatch: ") + s.name);
            require(out.createHash == s.createHash, std::string("CreateBody/CreateWheels mismatch: ") + s.name);
            for (int f = 0; f < s.frames; ++f)
                if (out.frameHashes[f] != originalFrameHashes[i][f]) {
                    char m[160];
                    std::snprintf(m, sizeof m, "UpdatePhysic/Step/stepPhysic mismatch: scenario %zu frame %d", i, f);
                    throw std::runtime_error(m);
                }
            words += out.words;
            frames += s.frames;
        }
        std::uint64_t words109 = 0, frames109 = 0, teardown109 = 0;
        for (std::size_t i = 0; i < std::size(originalScenarios109); ++i) {
            const auto &t = originalScenarios109[i];
            const auto out = run109(t, false);
            for (int f = 0; f < t.frames; ++f)
                if (out.frameHashes[f] != t.frameHashes[f]) {
                    char m[200];
                    std::snprintf(m, sizeof m, "Vehicle::Update/collision/explode/repair mismatch: %s frame %d", t.label, f);
                    throw std::runtime_error(m);
                }
            require(out.teardown.size() == std::size_t(t.teardownCount) &&
                        std::equal(out.teardown.begin(), out.teardown.end(), t.teardown),
                    std::string("notifyHitNPCofDespawn/~Vehicle order mismatch: ") + t.label);
            words109 += out.words;
            frames109 += t.frames;
            teardown109 += out.teardown.size();
        }
        std::cout << "Vehicle physics matched original execution: " << std::size(originalScenarios) << " scenarios, "
                  << frames << " frames, " << words << " compared words; " << loads
                  << " retail Load records; " << std::size(originalMath) << " quaternion/Euler rows (" << math
                  << " words).\n";
        std::cout << "Vehicle state machine matched original execution: " << std::size(originalScenarios109)
                  << " scenarios, " << frames109 << " frames, " << words109 << " compared words, " << teardown109
                  << " teardown words.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
