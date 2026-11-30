// OG-201 (K22): RetailWorldSpawnHost / RetailWorldSpawnPlayerActor / RetailWorldSpawnVehicleActor.
// world_host_spawn_original.inc is the original ARM code run under unicorn
// (port/build/og201/og201_spawn_host.py): SpawnPoint::CreateAllSpawnInstances 0x3065e5 over a
// synthetic pool (the inline LevelObject +28 release and its order against GetMetatype and the
// vt+0x80 clean), LevelObject::clean 0x3168b1, LevelObject::GetSpeed 0x2f1431, Vehicle::GetSpeed
// 0x307ba5, PlayerTest::getVehicle 0x301231 and CameraManager::getCamera 0x331dd5. The test checks
// the native host against those facts and every K22 method's binding to its native owner or to
// its other-cluster dependency (recorded, with the exact arguments).
#include "world_host_spawn.h"

#include "retail_actor_graph.h"
#include "retail_ai.h"
#include "retail_camera.h"
#include "retail_events.h"
#include "retail_player_object.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"
#include "world_session_strict_hosts.h"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_spawn_original.inc"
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
std::uint32_t bits(float value) {
    std::uint32_t w;
    std::memcpy(&w, &value, 4);
    return w;
}

// ---- LevelObject world (genuine owners, test-owned player/lock/highlight).
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K22 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K22 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
// A LevelObject subclass whose vt+0x80 the host does not resolve.
struct OtherObject final : RetailLevelObject {
    using RetailLevelObject::RetailLevelObject;
};

// ---- the other-cluster dependencies, recording.
struct Calls {
    std::vector<std::string> lines;
    void add(std::string line) { lines.push_back(std::move(line)); }
};
struct Vehicles final : RetailSpawnVehicleCallees {
    Calls &calls;
    explicit Vehicles(Calls &c) : calls(c) {}
    RetailVehicle *last = nullptr;
    void clean(RetailVehicle &v) override { last = &v, calls.add("Vehicle::clean"); }
    void setSpeed(RetailVehicle &v) override { last = &v, calls.add("Vehicle::setSpeed"); }
};
struct Physics final : RetailSpawnPhysicCallees {
    Calls &calls;
    explicit Physics(Calls &c) : calls(c) {}
    void init(RetailLevelObject &, std::uint16_t m, std::uint16_t t, const RetailSpawnVector &p) override {
        calls.add("Init " + std::to_string(m) + " " + std::to_string(t) + " " + std::to_string(p[0]) + " " +
                  std::to_string(p[1]) + " " + std::to_string(p[2]));
    }
    float height(RetailLevelObject &, const RetailSpawnVector &p) override {
        calls.add("GetHeight " + std::to_string(p[2]));
        return 42.5f;
    }
};
[[noreturn]] void unused(const char *what) { throw std::logic_error(std::string("unused AI view method ") + what); }
struct AiWorld final : RetailAiWorld {
    std::vector<std::int32_t> invalid;
    RetailAiObject player() override { unused("player"); }
    std::uint32_t playerFlags240() override { unused("playerFlags240"); }
    RetailAiObject playerVehicle() override { unused("playerVehicle"); }
    RetailAiPoint objectPosition(RetailAiObject) override { unused("objectPosition"); }
    RetailAiObject playerUnknown312() override { unused("playerUnknown312"); }
    RetailAiObject playerUnknown368() override { unused("playerUnknown368"); }
    bool playerUnknown372() override { unused("playerUnknown372"); }
    std::int32_t &wantedLevel() override { unused("wantedLevel"); }
    void processWantedLevel() override { unused("processWantedLevel"); }
    std::int32_t lrand48() override { unused("lrand48"); }
    RetailAiNpc *spawnNpcInVehicle(RetailAiVehicle &, std::int32_t, std::int32_t) override { unused("spawn"); }
    void gomRemove(RetailAiNpc &) override { unused("gomRemove"); }
    void gomAdd(RetailAiNpc &, std::int32_t) override { unused("gomAdd"); }
    void invalidAiType(std::int32_t type) override { invalid.push_back(type); }
    RetailAiNpc *npc(RetailAiObject) override { unused("npc"); }
    RetailAiVehicle *vehicle(RetailAiObject) override { unused("vehicle"); }
};
// NPC +428 = 99 and Vehicle +240 = 99: AIManager::addAI's invalid-type paths (no controller).
struct AiNpc final : RetailAiNpc {
    std::int32_t reads = 0;
    RetailAiObject object() override { unused("object"); }
    std::uint32_t &flags356() override { unused("flags356"); }
    std::int32_t category428() override { return ++reads, 99; }
    std::uint32_t flags4() override { unused("flags4"); }
    std::uint32_t &movementFlags() override { unused("movementFlags"); }
    RetailAiObject target() override { unused("target"); }
    RetailAiPoint searchOrigin() override { unused("searchOrigin"); }
    std::array<float, 4> rotation372() override { unused("rotation372"); }
    void goToNextPoint(bool) override { unused("goToNextPoint"); }
    void wait(std::int32_t) override { unused("wait"); }
    void goToLocation(const RetailAiPoint &) override { unused("goToLocation"); }
    void runToLocation(const RetailAiPoint &) override { unused("runToLocation"); }
    void setTarget(RetailAiObject) override { unused("setTarget"); }
    void attackTarget(RetailAiObject) override { unused("attackTarget"); }
    void goToVehicle(RetailAiObject, bool, bool, bool, bool) override { unused("goToVehicle"); }
    void clearOnAlert() override { unused("clearOnAlert"); }
    void freeze() override { unused("freeze"); }
    void flee(const RetailAiPoint &) override { unused("flee"); }
    void goToIdle() override { unused("goToIdle"); }
    bool canSeeLevelObject(RetailAiObject, RetailAiPoint &) override { unused("canSee"); }
    void setRotation(const std::array<float, 4> &) override { unused("setRotation"); }
    std::int32_t weaponType() override { unused("weaponType"); }
    RetailAiPoint position() override { unused("position"); }
    RetailAiPoint nextRandomPos(std::int32_t, std::int32_t, const RetailAiPoint &) override { unused("next"); }
    bool isEnabled() override { unused("isEnabled"); }
    void enable() override { unused("enable"); }
    void disable() override { unused("disable"); }
    bool sceneVisible() override { unused("sceneVisible"); }
    void show() override { unused("show"); }
    void getOutOfVehicle(bool, bool) override { unused("getOutOfVehicle"); }
};
struct AiVehicle final : RetailAiVehicle {
    std::int32_t reads = 0;
    RetailAiObject object() override { unused("object"); }
    std::int32_t kind240() override { return ++reads, 99; }
    std::uint32_t &flags344() override { unused("flags344"); }
    RetailAiObject aiTarget() override { unused("aiTarget"); }
    void setAiTarget(RetailAiObject) override { unused("setAiTarget"); }
    float unknown188() override { unused("unknown188"); }
    float unknown780Value() override { unused("unknown780"); }
    void setAiSpeed(float) override { unused("setAiSpeed"); }
    RetailAiNpc *driver() override { unused("driver"); }
    void setDriver(RetailAiNpc *) override { unused("setDriver"); }
    RetailAiPoint position() override { unused("position"); }
    RetailAiPoint nextRandomPos(std::int32_t, std::int32_t, const RetailAiPoint &) override { unused("next"); }
    const RetailNpcPath *pathToFollow() override { unused("pathToFollow"); }
    void setCurrentWaypoint(std::int32_t) override { unused("setCurrentWaypoint"); }
    bool isLoopingOnPathToFollow() override { unused("isLooping"); }
    void wait(std::int32_t) override { unused("wait"); }
    void freeze() override { unused("freeze"); }
    void driveToLocation(const RetailAiPoint &, bool) override { unused("driveToLocation"); }
    void flee(const RetailAiPoint &) override { unused("flee"); }
    void clearOnAlert() override { unused("clearOnAlert"); }
    void stopSiren() override { unused("stopSiren"); }
};
struct Ai final : RetailSpawnAiBindings {
    Calls &calls;
    RetailAiManager &aiManager;
    AiNpc npcView;
    AiVehicle vehicleView;
    RetailLevelObject *lastObject = nullptr;
    Ai(Calls &c, RetailAiManager &m) : calls(c), aiManager(m) {}
    RetailAiManager &manager() override { return calls.add("AIManager::getInstance"), aiManager; }
    RetailAiNpc &npc(RetailLevelObject &o) override { return lastObject = &o, calls.add("npc view"), npcView; }
    RetailAiVehicle &vehicle(RetailLevelObject &o) override {
        return lastObject = &o, calls.add("vehicle view"), vehicleView;
    }
};
struct Seats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override { throw std::logic_error("no Player seat"); }
};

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
    Vehicles vehicles{calls};
    Physics physics{calls};
    RetailEventManager events;
    RetailAiEventManagerBinding aiEvents{events};
    AiWorld aiWorld;
    RetailAiManager aiManager{aiEvents, aiWorld};
    Ai ai{calls, aiManager};
    Seats seats;
    RetailCameraManager camera;
    std::shared_ptr<RetailPlayerObject> player;
    std::int32_t context = 1;
    RetailWantedLevelManager wanted;
    std::int32_t wantedCalls = 0;
    RetailWorldSpawnHost host{RetailWorldSpawnOwners{camera, player, context,
                                                     [this]() -> RetailWantedLevelManager & {
                                                         ++wantedCalls;
                                                         return wanted;
                                                     },
                                                     {vehicles, physics, ai, seats}}};
    Rig() { tables.setup(); }
};

// The vehicles below are never destroyed: ~Vehicle 0x311499 reaches the K08 / K09 / K10 owners
// (the strict vehicle host), which the K22 fixtures do not answer.
RetailVehicle &leakedVehicle(Rig &rig, b2World &world, RetailVehicleHost &host) {
    return *new RetailVehicle(rig.level, world, host);
}

void oracleFacts() {
    // CreateAllSpawnInstances: per pool object create, GetMetatype, `delete[] name` only when it is
    // set, the NULL store, then vt+0x80 (the clean sees name == 0).
    const auto lines = section("createAll");
    require(!lines.empty() && has("createAll", "create 7 -> 0 name=1") && has("createAll", "clean 0 name=0") &&
                has("createAll", "create 9 -> 1 name=0") && has("createAll", "clean 1 name=0"),
            "oracle: CreateAllSpawnInstances release / clean trace");
    std::size_t deletes = 0, named = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].rfind("delete[]", 0) == 0) {
            ++deletes;
            require(lines[i] == "delete[] name" && lines[i - 1].rfind("getMetatype", 0) == 0 &&
                        lines[i + 1].rfind("clean", 0) == 0,
                    "oracle: delete[] name sits between GetMetatype and vt+0x80");
        }
        if (lines[i].rfind("create", 0) == 0 && lines[i].find("name=1") != std::string::npos)
            ++named;
        if (lines[i].rfind("after", 0) == 0)
            require(lines[i].find("name=0 ") != std::string::npos, "oracle: every pool name is NULL afterwards");
    }
    require(deletes == named && named == 4, "oracle: delete[] runs exactly for the named objects");
    require(has("levelObjectClean", "heap writes 0"), "oracle: LevelObject::clean writes nothing");
    require(has("speeds", "LevelObject::GetSpeed 00000000"), "oracle: LevelObject::GetSpeed is 0.0f");
    // Vehicle::GetSpeed 0x307ba5: (+976 / 1000.0f) * 3600.0f, one rounding per operation, as
    // RetailVehicle::getSpeedKmh is written.
    for (const float v : {0.0f, 1.0f, 27.75f, 100.0f, 1234.5f, -50.25f, 2777.7778f}) {
        const float divided = v / 1000.0f;
        const float kmh = divided * 3600.0f;
        char line[64];
        std::snprintf(line, sizeof line, "Vehicle::GetSpeed %08x %08x", bits(v), bits(kmh));
        require(has("speeds", line), std::string("oracle: ") + line);
    }
    // PlayerTest::getVehicle 0x301231: NULL only in a cinematic with +376 clear and the blocking
    // commands not skipped (RetailPlayerObject::getVehicle, which the host calls).
    for (int c = 0; c < 2; ++c)
        for (int b = 0; b < 2; ++b)
            for (int s = 0; s < 2; ++s) {
                const bool null = c && !b && !s;
                const std::string line = "getVehicle cinematic=" + std::to_string(c) + " byte376=" + std::to_string(b) +
                                         " skipped=" + std::to_string(s) + " -> " + (null ? "null" : "vehicle");
                require(has("getVehicle", line), "oracle: " + line);
            }
    require(has("getCamera", "getCamera cafe0008"), "oracle: CameraManager::getCamera returns CameraManager +8");
}

void hostChecks() {
    Rig rig;
    auto &host = rig.host;
    // ---- camera: the CameraManager camera node (+8) position / target.
    rig.camera.node.position = {10.0f, -20.5f, 30.25f};
    rig.camera.node.target = {11.0f, -19.5f, 31.25f};
    require(host.cameraPosition() == rig.camera.node.position && host.cameraTarget() == rig.camera.node.target,
            "cameraPosition / cameraTarget read the camera node");
    // ---- wanted: WantedLevelManager::getInstance()+8, one getInstance per read.
    rig.wanted.level = 3;
    require(host.wantedCopLimit() == 3 && rig.wantedCalls == 1, "wantedCopLimit reads WantedLevelManager +8");
    rig.wanted.level = 0;
    require(host.wantedCopLimit() == 0 && rig.wantedCalls == 2, "wantedCopLimit is a fresh read");
    // ---- the Player: GetPlayer() NULL before step 9 is dereferenced by the original.
    require(rejected([&] { host.player(); }) && rejected([&] { host.playerVehicle(); }) &&
                rejected([&] { host.playerWord428(); }),
            "player / playerVehicle / playerWord428 reject a NULL PlayerTest");
    // ---- player actor over a LevelObject (PlayerTest +4): GetSpeed is 0.0f.
    RetailLevelObject plain(rig.level);
    RetailWorldSpawnPlayerActor playerActor(plain);
    require(bits(playerActor.getSpeed()) == 0u, "PlayerTest +4 vt+0x58 LevelObject::GetSpeed is 0.0f");
    // ---- releaseName: LevelObject +28.
    plain.setName("spawn_car_01");
    require(plain.name() && std::string(plain.name()) == "spawn_car_01", "fixture name set");
    const auto metatype = plain.cachedMetatype();
    host.releaseName(plain);
    require(plain.name() == nullptr && plain.cachedMetatype() == metatype && rig.calls.lines.empty(),
            "releaseName deletes the name and stores NULL, nothing else");
    host.releaseName(plain); // NULL name: no delete[], the NULL store again
    require(plain.name() == nullptr, "releaseName of a NULL name");
    // ---- clean: LevelObject::clean 0x3168b1 is empty; an unresolved subclass rejects.
    const auto flags = plain.flags();
    host.clean(plain);
    require(plain.flags() == flags && rig.calls.lines.empty(), "LevelObject::clean has no effect");
    OtherObject other(rig.level);
    require(rejected([&] { host.clean(other); }), "clean of an unresolved vt+0x80 rejects");
    // ---- vehicles: clean / setSpeed are K09; the +672 node is the pooled shadow.
    StrictVehicleHost vehicleHost;
    b2AABB bounds;
    bounds.lowerBound.Set(-100.0f, -100.0f);
    bounds.upperBound.Set(100.0f, 100.0f);
    auto *world = new b2World(bounds, b2Vec2(0.0f, 0.0f), true); // outlives the leaked vehicle
    auto &vehicle = leakedVehicle(rig, *world, vehicleHost);
    host.clean(vehicle);
    require(rig.vehicles.last == &vehicle && rig.calls.lines.back() == "Vehicle::clean",
            "clean of a Vehicle is Vehicle::clean (K09)");
    rig.vehicles.last = nullptr;
    host.vehicleSetSpeed(vehicle);
    require(rig.vehicles.last == &vehicle && rig.calls.lines.back() == "Vehicle::setSpeed",
            "vehicleSetSpeed is Vehicle::setSpeed (K09)");
    require(rejected([&] { host.vehicleSetSpeed(plain); }), "vehicleSetSpeed of a non-Vehicle rejects");
    require(vehicle.pooledScene().shadow == nullptr &&
                rejected([&] { host.vehicleNodeRotation(vehicle, {0.0f, 0.0f, 0.0f, 1.0f}); }) &&
                rejected([&] { host.vehicleNodePosition(vehicle, {1.0f, 2.0f, 3.0f}); }),
            "the +672 node calls reject a NULL node (the original dereferences it)");
    require(rejected([&] { host.vehicleNodePosition(plain, {1.0f, 2.0f, 3.0f}); }),
            "the +672 node calls reject a non-Vehicle");
    RetailWorldSpawnVehicleActor vehicleActor(vehicle);
    require(bits(vehicleActor.getSpeed()) == bits(vehicle.getSpeedKmh()), "Vehicle vt+0x58 is Vehicle::GetSpeed");
    // ---- PhysicAttributes (K09): exact arguments, the returned height.
    rig.calls.lines.clear();
    host.physicInit(plain, 12, 345, {1.5f, 2.5f, 3.5f});
    require(host.physicHeight(plain, {1.5f, 2.5f, 3.5f}) == 42.5f, "physicHeight returns GetHeight");
    require(rig.calls.lines == std::vector<std::string>{"Init 12 345 1.500000 2.500000 3.500000", "GetHeight 3.500000"},
            "physicInit / physicHeight forward PhysicAttributes::Init / GetHeight");
    // ---- AIManager::addAI(…, 0) on the native manager.
    rig.calls.lines.clear();
    host.addNpcAI(plain);
    require(rig.ai.lastObject == &plain && rig.ai.npcView.reads == 1 && rig.aiWorld.invalid == std::vector<std::int32_t>{99} &&
                rig.aiManager.npcControllers().empty(),
            "addNpcAI runs AIManager::addAI(NPC*) 0x340455 on the K21 view");
    host.addVehicleAI(vehicle);
    require(rig.ai.lastObject == &vehicle && rig.ai.vehicleView.reads == 1 && rig.aiManager.vehicleControllers().empty(),
            "addVehicleAI runs AIManager::addAI(Vehicle*) 0x340305 on the K21 view");
    require(rig.calls.lines == std::vector<std::string>{"AIManager::getInstance", "npc view", "AIManager::getInstance",
                                                        "vehicle view"},
            "AIManager::getInstance before the object view");
}
} // namespace

int main() {
    try {
        oracleFacts();
        hostChecks();
    } catch (const std::exception &e) {
        std::cerr << "world_host_spawn: " << e.what() << '\n';
        return 1;
    }
    std::cout << "world_host_spawn: K22 host checks and " << std::size(oracle) << " original lines passed\n";
    return 0;
}
