// OG-117 original SpawnPoint. Synthetic checks always run. With `--assets <dir>`
// the canonical GameObjectManager runs LoadSpawnPoints over every retail
// district (all 3,133 SpawnPoint records go through RetailSpawnPointSystem),
// then CreateAllSpawnInstances, then scripted camera/player frames in which the
// OG-118 visibility pass drives SpawnPoint::Update (duplicates included), with
// despawns through releaseSpawnObject. The trace digests are compared with the
// original ARM execution captured by port/build/reviews/OG-117/og117_spawn.py
// (numeric fixtures below). `--dump <json>` writes the frame inputs the oracle
// replays; `--trace <file>` writes the native trace lines.
#include "game_assets.h"
#include "retail_ground_fixture.h"
#include "retail_spawn_point.h"

#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_vehicle.h"
#include "retail_visibility.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Lines = std::vector<std::string>;
using Vec = RetailSpawnVector;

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
std::uint32_t word(float value) {
    std::uint32_t w;
    std::memcpy(&w, &value, 4);
    return w;
}
std::string bits(float value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", word(value));
    return text;
}
std::string bitsList(const float *values, std::size_t count) {
    std::string out;
    for (std::size_t i = 0; i < count; ++i)
        out += " " + bits(values[i]);
    return out;
}
constexpr std::uint64_t fnvBasis = 0xcbf29ce484222325ull;
std::uint64_t digest(const Lines &lines) {
    std::uint64_t h = fnvBasis;
    for (const auto &line : lines) {
        for (unsigned char c : line) {
            h ^= c;
            h *= 0x100000001b3ull;
        }
        h ^= '\n';
        h *= 0x100000001b3ull;
    }
    return h;
}

// ---------------------------------------------------------------- scene/factory (OG-116 pattern)
std::shared_ptr<const RetailActorSceneSource> sourceFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "spawn-object.bdae";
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
struct Timer final : RetailScenePoolTimer {
    std::uint32_t now = 1000;
    std::uint32_t getRealTime() override { return now += 10; }
};
struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source = sourceFixture();
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        return std::make_shared<RetailActorScene>(source);
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        return std::make_shared<RetailActorScene>(source);
    }
};
struct Hosts final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the spawn test."); }
    RetailLevelObjectLock &lock() override { throw std::logic_error("No Lock in the spawn test."); }
    void removeChild(RetailActorScene &, RetailActorScene &) override {
        throw std::logic_error("No highlight edge in the spawn test.");
    }
};

// Trace shared by objects and host. `on` gates the frame-phase events.
struct Trace {
    Lines lines;
    bool on = false;
    void add(const std::string &line) {
        if (on)
            lines.push_back(line);
    }
};

// A pooled spawn object: the genuine base LevelObject (ctor, base Load,
// OnSpawn/OnDespawn, flags, metatype, selector) whose position/rotation slots
// record and keep the value (the oracle's object proxy does the same), so the
// SpawnPoint calls are observable without a Vehicle/NPC scene graph.
class SpawnObject final : public RetailLevelObject {
  public:
    SpawnObject(RetailLevelObjectWorld &w, Trace &t) : RetailLevelObject(w), trace(t) {}
    int slot = -1;
    bool nameReleased = false;
    Vec stored{};
    const char *name() const override { return nameReleased ? nullptr : RetailLevelObject::name(); }
    void setSpawnType(std::int32_t value) override {
        trace.add("setSpawnType " + std::to_string(slot) + " " + std::to_string(value));
        spawnType = value;
    }
    // Vehicle (its spawnType field) and Character (getSpawnType 0x2f1449 /
    // setSpawnType 0x2f1451) return the value setSpawnType stored; the test
    // object mirrors that pair (the oracle proxy slots 0x20/0x24 do the same).
    std::int32_t getSpawnType() override { return spawnType ? *spawnType : RetailLevelObject::getSpawnType(); }
    std::optional<std::int32_t> spawnType;
    void onSpawn() override {
        trace.add("onSpawn " + std::to_string(slot));
        RetailLevelObject::onSpawn();
    }
    void onDespawn() override {
        trace.add("onDespawn " + std::to_string(slot));
        RetailLevelObject::onDespawn();
    }
    RetailActorHeadingPoint getPosition() override { return stored; }
    void setPosition(const std::array<float, 3> &p) override {
        trace.add("setPosition " + std::to_string(slot) + bitsList(p.data(), 3));
        stored = p;
    }
    void setRotation(const RetailSceneQuaternion &q) override {
        trace.add("setRotation " + std::to_string(slot) + bitsList(q.data(), 4));
    }

  private:
    Trace &trace;
};

struct Creators final : RetailGameObjectFactory {
    Trace &trace;
    Factory &factory;
    RetailSpawnPointSystem *system = nullptr;
    std::size_t spawnRecords = 0;
    explicit Creators(Trace &t, Factory &f) : trace(t), factory(f) {}
    std::shared_ptr<RetailLevelObject> make(RetailLevelObjectWorld &w, CityGameObjectBasic basic) {
        auto object = std::make_shared<SpawnObject>(w, trace);
        object->load(std::move(basic), factory); // Base LevelObject::Load0x316fed.
        return object;
    }
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld &w, RetailVehicleRecord r) override {
        return make(w, std::move(r.basic));
    }
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld &w, RetailWeaponRecord r) override {
        return make(w, std::move(r.basic));
    }
    std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld &w, RetailNpcRecord r) override {
        return make(w, std::move(r.basic));
    }
    std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld &w, RetailCheckpointRecord r) override {
        return make(w, std::move(r.marker.basic));
    }
    std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld &w, RetailCheckpointRecord r) override {
        return make(w, std::move(r.marker.basic));
    }
    std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld &, RetailSceneCameraRecord) override {
        throw std::logic_error("No SceneCamera spawn metatype.");
    }
    std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld &w, RetailMarkerRecord r) override {
        return make(w, std::move(r.basic));
    }
    std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld &w, RetailRocketRecord r) override {
        return make(w, std::move(r.basic));
    }
    std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld &w, RetailPathRecord r) override {
        return make(w, std::move(r.basic));
    }
    std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld &w, RetailItemRecord r) override {
        return make(w, std::move(r.marker.basic));
    }
    // The integration contract: createSpawnPoint forwards to the system.
    void createSpawnPoint(RetailLevelObjectWorld &, RetailSpawnPointRecord r) override {
        require(system != nullptr, "SpawnPoint system bound before LoadSpawnPoints");
        system->create(r);
        ++spawnRecords;
    }
};

struct Actor final : RetailSpawnPointActor {
    Vec position{}, front{1, 0, 0};
    float speed = 0;
    Vec getPosition() override { return position; }
    Vec getFront() override { return front; }
    float getSpeed() override { return speed; }
};

SpawnObject &spawnObject(RetailLevelObject &object) {
    auto *value = dynamic_cast<SpawnObject *>(&object);
    require(value != nullptr, "Spawn pool object is a SpawnObject");
    return *value;
}

struct Host final : RetailSpawnPointHost {
    Trace &trace;
    Vec camera{}, target{0, 0, 100};
    Actor playerActor, vehicleActor;
    bool inVehicle = false;
    std::int32_t word428 = 0, copLimit = 3;
    explicit Host(Trace &t) : trace(t) {}
    static std::string id(RetailLevelObject &o) { return std::to_string(spawnObject(o).slot); }
    Vec cameraPosition() override { return camera; }
    Vec cameraTarget() override { return target; }
    RetailSpawnPointActor *playerVehicle() override { return inVehicle ? &vehicleActor : nullptr; }
    RetailSpawnPointActor &player() override { return playerActor; }
    std::int32_t playerWord428() override { return word428; }
    std::int32_t wantedCopLimit() override { return copLimit; }
    void physicInit(RetailLevelObject &o, std::uint16_t m, std::uint16_t t, const Vec &p) override {
        trace.add("physicInit " + id(o) + " " + std::to_string(m) + " " + std::to_string(t) + bitsList(p.data(), 3));
    }
    float physicHeight(RetailLevelObject &o, const Vec &p) override {
        trace.add("physicHeight " + id(o) + bitsList(p.data(), 3));
        return p[2] - 12.5f; // Deterministic stand-in shared with the oracle endpoint.
    }
    void vehicleNodeRotation(RetailLevelObject &o, const RetailSceneQuaternion &q) override {
        trace.add("nodeRotation " + id(o) + bitsList(q.data(), 4));
    }
    void vehicleNodePosition(RetailLevelObject &o, const Vec &p) override {
        trace.add("nodePosition " + id(o) + bitsList(p.data(), 3));
    }
    void vehicleSetSpeed(RetailLevelObject &o) override { trace.add("setSpeed " + id(o)); }
    void addVehicleAI(RetailLevelObject &o) override { trace.add("aiVehicle " + id(o)); }
    void addNpcAI(RetailLevelObject &o) override { trace.add("aiNpc " + id(o)); }
    void clean(RetailLevelObject &o) override { trace.add("clean " + std::to_string(o.cachedMetatype())); }
    void releaseName(RetailLevelObject &o) override { spawnObject(o).nameReleased = true; }
};

struct World {
    Trace trace;
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    const CityMetatypeCatalog &metatypes;
    Factory factory;
    Hosts hosts;
    Creators creators{trace, factory};
    RetailGameObjectManager manager{{tables, metatypes, pools, graph, hosts, hosts, factory, creators}};
    Host host{trace};
    RetailIrrlichtRandomizer random;
    RetailSpawnPointSystem system;
    World(const CityMetatypeCatalog &m, const CityNavigation &navigation)
        : metatypes(m), system(manager, host, random, navigation) {
        tables.setup();
        creators.system = &system;
    }
    void loadLines(Lines &out) {
        for (std::size_t i = 0; i < system.pointCount(); ++i) {
            auto &p = system.point(i);
            out.push_back("point " + std::to_string(i) + bitsList(p.position().data(), 3) +
                          bitsList(p.rotation().data(), 4) + " " + std::to_string(p.materialId()) + " " +
                          std::to_string(p.triangleId()) + " " + std::to_string(p.spawnTime()) + " " +
                          std::to_string(p.spawnGroup()));
        }
        for (int g = 0; g < 256; ++g) {
            const auto group = static_cast<std::uint8_t>(g);
            if (!system.metatypesCount(group))
                continue;
            std::string line = "group " + std::to_string(g) + " " + std::to_string(system.metatypesCount(group)) +
                               " " + std::to_string(system.spawnConstants(group)->type);
            for (auto m : system.spawnMetatypes(group))
                line += " " + std::to_string(m);
            out.push_back(line);
        }
        out.push_back("random " + std::to_string(system.spawnPointList().size()) + " " +
                      std::to_string(random.state()));
    }
    void poolLines(Lines &out) {
        for (std::size_t s = 0; s < RetailSpawnPointSystem::poolSize; ++s) {
            auto *o = system.spawnPool()[s];
            if (!o)
                continue;
            out.push_back("pool " + std::to_string(s) + " " + std::to_string(o->cachedMetatype()) + " " +
                          std::to_string(o->listSelector()) + " " + std::to_string(o->flags()) + " " +
                          std::to_string(tables.category[o->cachedMetatype()]) + " " +
                          (o->name() ? "named" : "null"));
        }
        out.push_back("random " + std::to_string(system.spawnPointList().size()) + " " +
                      std::to_string(random.state()));
    }
    std::string stateLine() {
        std::string line = "state";
        for (int i = 0; i < 17; ++i)
            line += " " + std::to_string(manager.lists().typeCount(i));
        line += " " + std::to_string(system.spawnedCops()) + " " + std::to_string(random.state()) + " pool";
        for (auto *o : system.spawnPool())
            line += " " + std::to_string(o ? spawnObject(*o).slot : -1);
        for (int sel = 0; sel < 3; ++sel) {
            line += " list" + std::to_string(sel);
            for (auto *e = manager.lists().first(sel); e; e = e->next())
                line += " " + std::to_string(spawnObject(dynamic_cast<RetailLevelObject &>(*e)).slot);
        }
        return line;
    }
};

// ---------------------------------------------------------------- synthetic
struct Writer {
    std::vector<unsigned char> out;
    Writer &i(std::int32_t v) {
        for (int s = 24; s >= 0; s -= 8)
            out.push_back(static_cast<unsigned char>(static_cast<std::uint32_t>(v) >> s));
        return *this;
    }
    Writer &s(const std::string &v) {
        i(static_cast<std::int32_t>(v.size()));
        out.insert(out.end(), v.begin(), v.end());
        return *this;
    }
    Writer &basic(std::int32_t tag, const std::string &name, std::uint32_t flags, std::int32_t list) {
        i(tag).s(name).i(static_cast<std::int32_t>(flags)).i(list).i(0).i(-1).s("").s("").i(0);
        for (int k = 0; k < 9; ++k)
            i(k < 6 ? 10 * k : 100);
        return *this;
    }
};

RetailSpawnPointRecord record(const std::string &name, std::array<float, 3> position, std::int32_t material,
                              std::vector<std::int32_t> values, std::int32_t type, std::int32_t triangle) {
    RetailSpawnPointRecord r;
    r.basic.objectType = 9;
    r.basic.name = name;
    r.basic.objectFields = {0, 0, 0, -1};
    r.basic.poolSize = 0;
    r.basic.position = position;
    r.basic.rotation = {0, 0, 90};
    r.basic.scale = {1, 1, 1};
    r.unknown72 = material;
    r.values = std::move(values);
    r.unknown84 = type;
    r.unknown88 = triangle;
    return r;
}

// SpawnPoint::canSpawn 0x307450 at its limits (the comparisons and literals are read from the ARM code).
void canSpawnLimits(const CityMetatypeCatalog &catalogue) {
    CityNavigation navigation;
    navigation.buffers.resize(1);
    navigation.buffers[0].roadFlags = {0x00, 0x40, 0x80, 0xc0}; // bits 6 and 7: s_neighborsWrongWay
    World world(catalogue, navigation);
    auto &s = world.system;
    auto &lists = world.manager.lists();
    world.host.camera = {0, 0, 0};
    world.host.target = {100, 0, 0};
    s.updateSpawnCenters();
    const auto &centers = s.centers();
    require(centers.innerCivilian == Vec{1000, 0, 0} && centers.outerCivilian == Vec{1700, 0, 0} &&
                centers.innerCar == Vec{3039, 0, 0} && centers.outerCar == Vec{3900, 0, 0},
            "canSpawn: the centres of the test");
    const auto person = [&](Vec at) { return s.create(record("npc7", at, 0, {7}, 5, 0)).canSpawn(); };
    // At least 2000 cm from the inner centre (0x307558, >=) and at most 3000 cm from the outer one (0x3075a2, <=).
    require(person({1000, 2000, 0}) && !person({1000, 1999, 0}), "canSpawn: the inner radius");
    require(person({1700, 3000, 0}) && !person({1700, 3001, 0}), "canSpawn: the outer radius");
    // Less than 300 cm above or below the centre (0x3074c2, literal 0x43960000).
    require(person({1000, 2500, 299}) && person({1000, 2500, -299}) && !person({1000, 2500, 300}) &&
                !person({1000, 2500, -300}),
            "canSpawn: the height");
    // Fewer than the class's own limit (0x307488, 3 people) and at most five of the types 3, 11, 5 and 16 together
    // (0x30748e..0x30749e).
    const auto population = [&](std::initializer_list<std::pair<int, int>> types) {
        for (const auto &[type, count] : types)
            for (int i = 0; i < count; ++i)
                lists.addGameObjectOfType(type);
        const bool can = person({1000, 2500, 0});
        for (const auto &[type, count] : types)
            for (int i = 0; i < count; ++i)
                lists.removeGameObjectOfType(type);
        return can;
    };
    require(population({{5, 2}}) && !population({{5, 3}}), "canSpawn: three people at most");
    for (const int type : {3, 11, 16})
        require(population({{type, 5}}) && !population({{type, 6}}), "canSpawn: five of type " + std::to_string(type));
    require(population({{3, 1}, {11, 1}, {5, 2}, {16, 1}}) && !population({{3, 2}, {11, 1}, {5, 2}, {16, 1}}),
            "canSpawn: five of the four types together");
    require(population({{0, 9}, {4, 9}, {6, 9}, {10, 9}, {12, 9}}), "canSpawn: the other types do not count");
    // A car also needs the moving Player (or his car) to come nearer: (facing * 20 per lane - front * speed) . (point -
    // actor) <= 0 (0x307732); no lane bits count as 20 (0x30760e).
    for (const bool driving : {false, true})
        for (const auto &[triangle, lanes] : {std::pair{0, 1.0f}, {3, 1.0f}, {6, 2.0f}, {9, 3.0f}}) {
            auto &point = s.create(record("npc9", {3039, 2500, 0}, 0, {9}, 3, triangle));
            const auto facing = retailVehicleRotate(point.rotation(), {0, -1, 0});
            auto &actor = driving ? world.host.vehicleActor : world.host.playerActor;
            auto &still = driving ? world.host.playerActor : world.host.vehicleActor;
            world.host.inVehicle = driving;
            still = Actor{}, actor = Actor{};
            for (int k = 0; k < 3; ++k) {
                actor.position[k] = still.position[k] = point.position()[k] - 1000 * facing[k];
                actor.front[k] = still.front[k] = facing[k];
            }
            const auto at = [&](float speed) {
                actor.speed = speed;
                return point.canSpawn();
            };
            const std::string where = "canSpawn: a car at triangle " + std::to_string(triangle);
            require(at(20 * lanes + 0.5f) && !at(20 * lanes - 0.5f) && !at(0), where + ", the actor behind it");
            for (int k = 0; k < 3; ++k)
                actor.position[k] = point.position()[k] + 1000 * facing[k];
            require(!at(20 * lanes + 0.5f) && at(20 * lanes - 0.5f) && at(0), where + ", the actor before it");
        }
    world.host.inVehicle = false;
    s.clearAllSpawnInstances();
}

void synthetic() {
    // irr::os::Randomizer::rand 0x1e07ed from seed 0x0f0f0f0f (original execution, og117_spawn.py).
    {
        RetailIrrlichtRandomizer r;
        const std::array<std::int32_t, 5> expected{632802407, 1669591634, 1237959964, 1548764745, 139693087};
        for (auto value : expected)
            require(r.rand() == value, "Randomizer stream from 0x0f0f0f0f");
        r.reset();
        require(r.state() == 0x0f0f0f0f, "Randomizer::reset");
    }
    // 162 NPC metatypes so that CreateAllSpawnInstances' forced metatype 161 exists.
    CityMetatypeCatalog catalogue;
    for (int k = 0; k < 162; ++k) {
        const std::string name = "npc" + std::to_string(k);
        Writer w;
        w.basic(5, name, 0, 0);
        for (int f = 0; f < 11; ++f)
            w.i(f);
        CityMetatypeRecord r;
        r.type = 5;
        r.name = name;
        r.sourceNameLength = static_cast<std::uint32_t>(name.size());
        r.encoded = w.out;
        catalogue.records.push_back(std::move(r));
    }
    CityNavigation navigation;
    navigation.buffers.resize(1);
    navigation.buffers[0].roadFlags = {0x80, 0x40};
    World world(catalogue, navigation);
    auto &s = world.system;
    require(!s.tablesAllocated() && s.pointCount() == 0, "Static initializer: NULL tables, empty list");
    auto &a = s.create(record("npc7", {100, 200, 300}, 60000, {7, 7 + 256, 48}, 5, 9));
    require(a.materialId() == 0 && a.triangleId() == 0, "Material above 59999 clears both indices");
    require(s.tablesAllocated() && a.spawnGroup() == 7 && s.metatypesCount(7) == 3 &&
                s.spawnMetatypes(7) == std::vector<std::uint8_t>({7, 7, 48}) &&
                s.spawnConstants(7) == &retailSpawnCivilianConstants,
            "First Load of a group stores its byte values and constants");
    require(a.spawnTime() >= 1000 && a.spawnTime() < 2000, "Load timer from the civilian retry range");
    auto &b = s.create(record("npc7", {0, 0, 0}, 12, {1}, 3, 30));
    require(b.materialId() == 12 && b.triangleId() == 30 && s.metatypesCount(7) == 3 &&
                s.spawnConstants(7) == &retailSpawnCivilianConstants && b.spawnTime() >= 1000,
            "A later Load keeps the group's first values and constants");
    auto values = std::vector<std::int32_t>(300, 5);
    auto &c = s.create(record("npc9", {0, 0, 0}, 0, values, 11, 0));
    require(s.metatypesCount(9) == 44 && s.spawnConstants(9) == &retailSpawnParkedCarConstants &&
                c.spawnTime() >= 500 && c.spawnTime() < 1000,
            "Count is stored as a byte (300 -> 44)");
    require(s.spawnPointList().size() == 3 && s.pointCount() == 3, "add(this) registry order");
    // Update: a positive timer only counts down (16-bit store).
    const auto before = a.spawnTime();
    a.update(1);
    require(a.spawnTime() == before - 1, "Positive timer decrements");
    s.createAllSpawnInstances();
    require(s.spawnPointList().empty() && s.pointCount() == 3, "CreateAllSpawnInstances empties the list only");
    int slots = 0;
    for (auto *o : s.spawnPool())
        slots += o != nullptr;
    // Group 7 {7,7,48}: 1 + 3 cops; group 9 {5}: 1; forced 161 x3.
    require(slots == 8 && s.spawnPool()[0]->cachedMetatype() == 5 && s.spawnPool()[1]->cachedMetatype() == 7 &&
                s.spawnPool()[2]->cachedMetatype() == 48 && s.spawnPool()[5]->cachedMetatype() == 161,
            "Pool instances in metatype order, three per cop metatype, three of 161");
    for (std::size_t k = 0; k < s.spawnPool().size(); ++k)
        if (s.spawnPool()[k])
            spawnObject(*s.spawnPool()[k]).slot = static_cast<int>(k);
    require(!s.spawnPool()[0]->name() && !s.spawnPool()[0]->linked(), "Pool instances are anonymous and unlinked");
    auto *cop = s.getSpawnObject(48);
    require(cop && s.spawnedCops() == 1 && cop->linked() && !s.spawnPool()[2], "getSpawnObject counts a cop");
    // OG-748: SpawnPoint::hasCloseNeighbors 0x306d2d: a shown object of list 0 less than 1000 cm away in the plane.
    {
        auto &other = spawnObject(*cop);
        const auto flags = other.flags();
        const auto close = [&](Vec at) {
            other.stored = at;
            return a.hasCloseNeighbors();
        };
        other.storeFlags4(flags | 1u);
        require(close({100, 1199, 300}) && close({100, 1199, 9000}), "OG-748: a neighbour 999 cm away in the plane, at any height");
        require(!close({100, 1200, 300}), "OG-748: 1000 cm away is not close");
        other.storeFlags4(flags & ~1u);
        require(!close({100, 200, 300}), "OG-748: an object that is not shown is no neighbour");
        other.storeFlags4(flags | 1u);
        auto &category = world.tables.category[other.cachedMetatype()];
        const auto kept = category;
        category = 6;
        require(!close({100, 200, 300}), "OG-748: a checkpoint is no neighbour");
        category = kept;
        other.storeFlags4(flags);
    }
    require(!s.getSpawnObject(200), "No pooled instance of that metatype");
    world.manager.lists().addGameObjectOfType(5); // spawn()'s AddGameObjectOfType
    s.releaseSpawnObject(*cop);
    require(world.manager.lists().typeCount(5) == 0, "releaseSpawnObject decrements getSpawnType's count");
    world.manager.lists().remove(*cop);
    require(s.spawnPool()[2] == cop && s.spawnedCops() == 0, "releaseSpawnObject refills the first free slot");
    s.clearAllSpawnInstances();
    require(!s.tablesAllocated() && s.spawnPool()[0] == nullptr && world.manager.ownedCount() == 0,
            "ClearAllSpawnInstances destroys the pool and frees the tables");
    canSpawnLimits(catalogue);
    std::cout << "Synthetic SpawnPoint checks passed\n";
}

// ---------------------------------------------------------------- retail
// Original-execution fixtures (port/build/reviews/OG-117/og117_spawn.py):
// FNV-1a 64 of the trace sections and their line counts.
struct Fixture {
    std::uint64_t load, pool, frames;
    std::size_t loadLines, poolLines, frameLines;
};
// 3,133 SpawnPoint loads + 19 groups + Randomizer; 51 pool instances (creation
// events, slot lines, Randomizer); 42 frames: 2,403 Update calls, 35 spawns (17
// moving vehicles, 2 parked, 16 NPCs) and 35 despawns.
constexpr Fixture original{0xf70f360252beecdcull, 0x0c342c6a9f18dd71ull, 0x9e6fb997ae0e020bull, 3153, 205, 613};

struct Scenario {
    const char *name;
    std::size_t anchor; // spawn point index
    bool vehicle;
    float speed;
    std::int32_t word428, copLimit;
    float dx, dy;       // view direction (xy)
    float step;         // per-frame motion along the view
    std::int32_t elapsed;
};

struct FrameInput {
    int scenario, frame;
    Vec camera, target;
    Actor player, vehicle;
    bool inVehicle;
    std::int32_t word428, copLimit, elapsed;
    std::vector<int> despawn;
    std::vector<std::int32_t> updates;
};

class VisibilityHost final : public RetailVisibilityHost {
  public:
    struct Node {
        std::uint32_t type = 0;
        std::vector<std::uint32_t> children;
        bool visible = true;
    };
    std::vector<Node> nodes;
    RetailVisibilityDynamic dynamic;
    RetailSpawnPointSystem *system = nullptr;
    std::vector<std::int32_t> *updates = nullptr;
    std::uint32_t type(std::uint32_t node) const override { return nodes.at(node).type; }
    bool visible(std::uint32_t node) const override { return nodes.at(node).visible; }
    void setVisible(std::uint32_t node, bool value) override { nodes.at(node).visible = value; }
    std::vector<std::uint32_t> children(std::uint32_t node) const override { return nodes.at(node).children; }
    // The integration contract: the pass's spawn id is the SpawnPoint index.
    void updateSpawnPoint(std::int32_t spawn, std::uint32_t elapsed) override {
        updates->push_back(spawn);
        system->point(static_cast<std::size_t>(spawn)).update(static_cast<std::int32_t>(elapsed));
    }
    void destroyCollisionBodies(std::int32_t) override {}
    void createCollisionBodies(std::int32_t) override {}
    RetailVisibilityDynamic dynamicScene() override { return dynamic; }
};

std::string hexBytes(const std::vector<std::uint8_t> &bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (auto b : bytes) {
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}
std::string jsonBits(const float *v, std::size_t n) {
    std::string out = "[";
    for (std::size_t i = 0; i < n; ++i)
        out += (i ? "," : "") + std::to_string(word(v[i]));
    return out + "]";
}

void retail(const std::filesystem::path &root, const std::filesystem::path &dumpPath,
            const std::filesystem::path &tracePath) {
    ResourceFileSystem files(root);
    const auto city = loadCityAssets(files);
    const auto ground = loadRetailGround(files);
    World world(city.metatypes, ground.navigation);
    auto &system = world.system;
    std::size_t prisonStart = 0;
    for (const auto &district : city.districts) {
        if (district.objectsPath.find("prison") != std::string::npos)
            prisonStart = system.pointCount();
        world.manager.loadSpawnPoints(district.objectsPath, district.objects);
    }
    require(system.pointCount() == 3133 && world.creators.spawnRecords == 3133 && world.manager.ownedCount() == 0,
            "LoadSpawnPoints creates all 3,133 SpawnPoints and the manager owns none");
    const auto visibility = retailVisibilityCityWorld(city);
    require(visibility.spawnPositions.size() == system.pointCount(), "Visibility spawn roots match the registry");
    for (std::size_t i = 0; i < system.pointCount(); ++i)
        for (int k = 0; k < 3; ++k)
            require(word(visibility.spawnPositions[i][k]) == word(system.point(i).position()[k]),
                    "Visibility spawn root " + std::to_string(i) + " is SpawnPoint " + std::to_string(i));
    Lines load, pool, frames;
    world.loadLines(load);

    world.trace.on = true;
    system.createAllSpawnInstances();
    world.trace.on = false;
    pool = world.trace.lines;
    world.trace.lines.clear();
    for (std::size_t s = 0; s < RetailSpawnPointSystem::poolSize; ++s)
        if (auto *o = system.spawnPool()[s])
            spawnObject(*o).slot = static_cast<int>(s);
    world.poolLines(pool);

    // Scenario anchors: the first SpawnPoint of each constants type.
    std::map<std::int32_t, std::size_t> firstOfType;
    for (std::size_t i = 0; i < system.pointCount(); ++i) {
        const auto *c = system.spawnConstants(system.point(i).spawnGroup());
        firstOfType.emplace(c->type, i);
    }
    for (const auto &[type, index] : firstOfType)
        std::cout << "First SpawnPoint of constants type " << type << ": " << index << "\n";
    // No retail record selects the prisoner constants (unknown84 16); the prison
    // district's first SpawnPoint anchors that scenario instead.
    require(!firstOfType.count(16), "Retail spawn constants types are 3, 5 and 11");
    const std::size_t civ = firstOfType.at(5), car = firstOfType.at(3), parked = firstOfType.at(11),
                      prisoner = prisonStart;
    const std::vector<Scenario> scenarios{
        {"foot", civ, false, 0, 0, 3, 1, 0, 150, 1500},
        {"fast", car, true, 150, 0, 3, 0, -1, 400, 1200},
        {"slow", car + 40, true, 50, 1, 3, -1, 0, 200, 900},
        {"nocops", civ + 200, false, 0, 1, 0, 0, 1, 100, 2100},
        {"parked", parked, false, 0, 1, 2, 1, 1, 120, 1700},
        {"prison", prisoner, false, 0, 0, 3, 1, 0, 80, 1300},
    };
    constexpr int framesPerScenario = 7;

    VisibilityHost host;
    host.nodes.resize(visibility.graph.size() + 1);
    for (std::size_t i = 0; i < visibility.graph.size(); ++i) {
        host.nodes[i].type = visibility.graph[i].type;
        host.nodes[i].children = visibility.graph[i].children;
    }
    for (const auto node : visibility.roots.billboardNodes)
        host.nodes[node].visible = false;
    host.nodes.back().type = retailVisibilityUnknownType;
    host.dynamic.bulletManager = static_cast<std::uint32_t>(visibility.graph.size());
    host.system = &system;
    RetailVisibilityOctTree tree(visibility.roots.roots, 20);
    RetailVisibilityPass pass(tree);

    std::vector<FrameInput> inputs;
    std::map<int, int> spawnedAt; // slot -> global frame
    int global = 0;
    std::size_t updateCalls = 0, despawns = 0;
    world.trace.on = true;
    for (std::size_t si = 0; si < scenarios.size(); ++si) {
        const auto &sc = scenarios[si];
        const auto anchor = system.point(sc.anchor % system.pointCount()).position();
        for (int f = 0; f < framesPerScenario; ++f, ++global) {
            FrameInput in{};
            in.scenario = static_cast<int>(si);
            in.frame = f;
            const float along = sc.step * static_cast<float>(f);
            const Vec at{anchor[0] + sc.dx * along, anchor[1] + sc.dy * along, anchor[2]};
            in.player.position = at;
            in.player.front = {sc.dx, sc.dy, 0};
            in.player.speed = sc.vehicle ? 0.f : sc.speed;
            in.vehicle.position = {at[0], at[1], at[2] + 40.f};
            in.vehicle.front = {sc.dx, sc.dy, 0};
            in.vehicle.speed = sc.speed;
            in.inVehicle = sc.vehicle;
            in.camera = {at[0] - 600.f * sc.dx, at[1] - 600.f * sc.dy, at[2] + 300.f};
            in.target = {at[0] + 400.f * sc.dx, at[1] + 400.f * sc.dy, at[2] + 100.f};
            in.word428 = sc.word428;
            in.copLimit = sc.copLimit;
            in.elapsed = sc.elapsed;
            // Despawn (GameObjectManager::despawn's pool branch) of everything
            // spawned two frames ago, in slot order.
            for (const auto &[slot, when] : spawnedAt)
                if (when == global - 2)
                    in.despawn.push_back(slot);
            world.trace.add("frame " + std::to_string(si) + " " + std::to_string(f));
            for (const int slot : in.despawn) {
                world.trace.add("despawn " + std::to_string(slot));
                // The live object is the one whose `slot` id matches.
                RetailLevelObject *object = nullptr;
                for (auto *e = world.manager.lists().first(0); e && !object; e = e->next())
                    if (spawnObject(dynamic_cast<RetailLevelObject &>(*e)).slot == slot)
                        object = &dynamic_cast<RetailLevelObject &>(*e);
                for (int sel = 1; sel < 3 && !object; ++sel)
                    for (auto *e = world.manager.lists().first(sel); e && !object; e = e->next())
                        if (spawnObject(dynamic_cast<RetailLevelObject &>(*e)).slot == slot)
                            object = &dynamic_cast<RetailLevelObject &>(*e);
                require(object != nullptr, "Despawned object is linked");
                object->onDespawn();
                system.releaseSpawnObject(*object);
                world.manager.lists().remove(*object);
                spawnedAt.erase(slot);
                ++despawns;
            }
            world.host.camera = in.camera;
            world.host.target = in.target;
            world.host.playerActor = in.player;
            world.host.vehicleActor = in.vehicle;
            world.host.inVehicle = in.inVehicle;
            world.host.word428 = in.word428;
            world.host.copLimit = in.copLimit;
            system.updateSpawnCenters();
            const auto &cs = system.centers();
            std::string centers = "centers";
            for (const auto *v : {&cs.innerCivilian, &cs.outerCivilian, &cs.innerCar, &cs.outerCar,
                                  &cs.innerParkedCar, &cs.outerParkedCar})
                centers += bitsList(v->data(), 3);
            world.trace.add(centers);
            // Pool occupancy before the pass, to attribute new spawns to this frame.
            std::vector<RetailLevelObject *> before(system.spawnPool().begin(), system.spawnPool().end());
            RetailVisibilityCamera camera;
            camera.position = in.camera;
            camera.target = in.target;
            const auto frustum = retailVisibilityFrustum(camera);
            host.updates = &in.updates;
            std::vector<std::int16_t> timers(system.pointCount());
            pass.update(host, frustum.boundingBox, static_cast<std::uint32_t>(in.elapsed));
            updateCalls += in.updates.size();
            world.trace.add("updates " + std::to_string(in.updates.size()));
            for (std::size_t k = 0; k < before.size(); ++k)
                if (before[k] && !system.spawnPool()[k])
                    spawnedAt[spawnObject(*before[k]).slot] = global;
            for (std::size_t i = 0; i < system.pointCount(); ++i)
                timers[i] = system.point(i).spawnTime();
            std::string line = "timers";
            for (const auto i : std::vector<std::int32_t>(in.updates))
                line += " " + std::to_string(i) + ":" + std::to_string(timers[static_cast<std::size_t>(i)]);
            world.trace.add(line);
            world.trace.add(world.stateLine());
            inputs.push_back(std::move(in));
        }
    }
    world.trace.on = false;
    frames = world.trace.lines;
    std::size_t spawns = 0;
    for (const auto &l : frames)
        spawns += l.rfind("onSpawn ", 0) == 0;

    if (!dumpPath.empty()) {
        std::ofstream out(dumpPath);
        out << "{\"districts\":[";
        for (std::size_t d = 0; d < city.districts.size(); ++d)
            out << (d ? "," : "") << "\"" << city.districts[d].objectsPath << "\"";
        out << "],\"roads\":[";
        for (std::size_t b = 0; b < ground.navigation.buffers.size(); ++b)
            out << (b ? "," : "") << "\"" << hexBytes(ground.navigation.buffers[b].roadFlags) << "\"";
        out << "],\"frames\":[";
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            const auto &in = inputs[i];
            out << (i ? "," : "") << "{\"s\":" << in.scenario << ",\"f\":" << in.frame
                << ",\"camera\":" << jsonBits(in.camera.data(), 3) << ",\"target\":" << jsonBits(in.target.data(), 3)
                << ",\"player\":" << jsonBits(in.player.position.data(), 3)
                << ",\"playerFront\":" << jsonBits(in.player.front.data(), 3)
                << ",\"playerSpeed\":" << word(in.player.speed)
                << ",\"vehicle\":" << (in.inVehicle ? 1 : 0)
                << ",\"vehiclePos\":" << jsonBits(in.vehicle.position.data(), 3)
                << ",\"vehicleFront\":" << jsonBits(in.vehicle.front.data(), 3)
                << ",\"vehicleSpeed\":" << word(in.vehicle.speed) << ",\"word\":" << in.word428
                << ",\"limit\":" << in.copLimit << ",\"elapsed\":" << in.elapsed << ",\"despawn\":[";
            for (std::size_t k = 0; k < in.despawn.size(); ++k)
                out << (k ? "," : "") << in.despawn[k];
            out << "],\"updates\":[";
            for (std::size_t k = 0; k < in.updates.size(); ++k)
                out << (k ? "," : "") << in.updates[k];
            out << "]}";
        }
        out << "]}\n";
    }
    if (!tracePath.empty()) {
        std::ofstream out(tracePath);
        for (const auto *section : {&load, &pool, &frames})
            for (const auto &l : *section)
                out << l << '\n';
    }
    const Fixture native{digest(load), digest(pool), digest(frames), load.size(), pool.size(), frames.size()};
    std::cout << "SpawnPoints " << system.pointCount() << ", pool lines " << pool.size() << ", frames "
              << inputs.size() << ", Update calls " << updateCalls << ", spawns " << spawns << ", despawns "
              << despawns << "\n"
              << std::hex << "digests load " << native.load << " pool " << native.pool << " frames " << native.frames
              << std::dec << " lines " << native.loadLines << "/" << native.poolLines << "/" << native.frameLines
              << "\n";
    require(native.loadLines == original.loadLines && native.load == original.load,
            "Load over all SpawnPoint records differs from the original execution");
    require(native.poolLines == original.poolLines && native.pool == original.pool,
            "CreateAllSpawnInstances differs from the original execution");
    require(native.frameLines == original.frameLines && native.frames == original.frames,
            "UpdateSpawnCenters/Update/spawn/despawn frames differ from the original execution");
    std::cout << "Original-execution SpawnPoint fixtures match\n";
}
} // namespace

int wmain(int argc, wchar_t **argv) {
    try {
        synthetic();
        std::filesystem::path assets, dump, trace;
        for (int i = 1; i + 1 < argc; ++i) {
            const std::wstring arg = argv[i];
            if (arg == L"--assets")
                assets = argv[i + 1];
            if (arg == L"--dump")
                dump = argv[i + 1];
            if (arg == L"--trace")
                trace = argv[i + 1];
        }
        if (!assets.empty())
            retail(assets, dump, trace);
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
