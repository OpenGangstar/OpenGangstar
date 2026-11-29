// OG-108 Vehicle physics core: replays original-execution evidence produced
// by port/build/reviews/OG-108/og108_vehicle.py (unicorn, retail ARM Vehicle
// functions plus the retail Box2D 2.0.1 compiled into libsanangeles.so).
#include "retail_vehicle.h"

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

struct Host final : RetailVehicleHost {
    const Terrain &terrain;
    Log &log;
    const RetailLevelObject *playerIdentity = nullptr;
    RetailVehicle *playerCar = nullptr;
    std::int32_t index = 6;
    Host(const Terrain &t, Log &l) : terrain(t), log(l) {}
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(int count, b2Body &) override {
        require(count == 5, "Vehicle PhysicAttributes has five slots");
        return std::make_unique<Attributes>(terrain, log, index);
    }
    const RetailLevelObject *player() override { return playerIdentity; }
    RetailVehicle *playerVehicle() override { return playerCar; }
    void driftFinished() override { log.push_back(5); }
    void jumpFinished() override { log.push_back(6); }
    void addDistanceDriven(float d) override { log.insert(log.end(), {7u, bits(d)}); }
    void addCurrentDriftDistance(float d) override { log.insert(log.end(), {8u, bits(d)}); }
    void addCurrentJumpDistance(float d) override { log.insert(log.end(), {9u, bits(d)}); }
    void recordOnJump(std::int32_t f) override { log.insert(log.end(), {10u, std::uint32_t(f)}); }
    void adjustEnginePitch(RetailVehicle &, unsigned speed) override { log.insert(log.end(), {11u, speed}); }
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
    void stopTrails(RetailVehicle &) override { log.push_back(12); }
    void siren(RetailVehicle &, bool) override { throw std::logic_error("no siren fixture"); }
    void loadScene(RetailVehicle &, RetailActorScene &, const CityVehicleDefinition &) override { log.push_back(13); }
    void finishLoadScene(RetailVehicle &, RetailActorScene &) override { log.push_back(14); }
    void loadExplosion(RetailVehicle &) override { log.push_back(15); }
    void initSounds(RetailVehicle &, std::int32_t type, std::int32_t speed) override {
        log.insert(log.end(), {16u, std::uint32_t(type), std::uint32_t(speed)});
    }
};

// ---- LevelObject world (genuine owners, test-owned player/lock/highlight).
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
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

// Physics world exactly as PhysicAttributes::InitWorld builds it.
struct PhysicsWorld {
    b2AABB bounds() {
        b2AABB b;
        b.lowerBound.Set(-2000.0f, -2000.0f);
        b.upperBound.Set(2000.0f, 2000.0f);
        return b;
    }
    b2World world{bounds(), b2Vec2(0.0f, 0.0f), true};
    PhysicsWorld() {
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
        std::cout << "Vehicle physics matched original execution: " << std::size(originalScenarios) << " scenarios, "
                  << frames << " frames, " << words << " compared words; " << loads
                  << " retail Load records; " << std::size(originalMath) << " quaternion/Euler rows (" << math
                  << " words).\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
