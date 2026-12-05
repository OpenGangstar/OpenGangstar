// OG-250: GS3DStuff::update 0x2e078d, the per-frame world update (RetailGS3DStuff::update,
// retail_state_machine.h, STATE_MACHINE.md "GS3DStuff::update").
//
//   retail_gs3dstuff_update_test    runs RetailGS3DStuff::update over a recording RetailGS3DStuffHost (real
//                                   RetailGameObjectManagerLists for the GameObjectManager walks, the real
//                                   RetailWorldUpdate physics leaf on a real b2World) and compares every
//                                   frame with the original execution of
//                                   port/build/reviews/OG-250/og250_update.py
//                                   (retail_gs3dstuff_update_original.inc): the statement order, the list-1 /
//                                   list-0 walks with checkForDespawn hand-over and NULL, the vehicles /
//                                   pickables vectors, the physics leaf's calls and Application words, both
//                                   in-vehicle tests, the unsigned conversions, the lastTime commit before
//                                   updateVisibility and the drawable / attach tail. Also __aeabi_d2iz.
#include "retail_state_machine.h"

#include "Box2D.h"
#include "retail_camera.h"
#include "retail_world.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Row {
    const char *section;
    const char *line;
};
const Row originalRows[] = {
#include "retail_gs3dstuff_update_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}

std::string join(const std::vector<std::string> &lines) {
    std::string text;
    for (const auto &line : lines)
        text += "\n    " + line;
    return text;
}

std::uint32_t bits(float value) {
    std::uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}

std::string hex8(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08x", value);
    return text;
}

// Python's repr of a float (the oracle's %r): integral values below 1e16 as "%.1f", else the shortest
// round-trip %g.
std::string repr(double value) {
    char text[64];
    if (value == std::floor(value) && std::fabs(value) < 1e16) {
        std::snprintf(text, sizeof text, "%.1f", value);
        return text;
    }
    for (int precision = 1; precision <= 17; ++precision) {
        std::snprintf(text, sizeof text, "%.*g", precision, value);
        if (std::strtod(text, nullptr) == value)
            break;
    }
    return text;
}

struct Trace {
    std::vector<std::string> lines;
    void operator()(const std::string &line) { lines.push_back(line); }
};

// A LevelObject of the GameObjectManager lists: vt+0x6c Update logs; +0x10 scene node (none / its
// isVisible answer), byte +0x24 metatype, s_type, +4 flags.
struct Object final : RetailGameObjectListEntity {
    Trace &t;
    std::string label;
    std::int32_t type;
    std::uint32_t flags;
    std::optional<bool> node;
    Object(Trace &trace, std::string name, std::int32_t kind = 0, std::uint32_t objectFlags = 0,
           std::optional<bool> visible = std::nullopt)
        : t(trace), label(std::move(name)), type(kind), flags(objectFlags), node(visible) {}
    void update(std::int32_t elapsed) override { t(label + " Update(" + std::to_string(elapsed) + ")"); }
    const char *name() const override { return label.c_str(); }
    std::int32_t levelCategory() override { throw std::logic_error("GS3DStuff::update reads s_type, not getSpawnType"); }
    bool isDead() override { throw std::logic_error("not a GS3DStuff::update call"); }
    std::int32_t metatype() override { throw std::logic_error("not a GS3DStuff::update call"); }
    void setName(std::string_view) override { throw std::logic_error("not a GS3DStuff::update call"); }
};

std::string name(const RetailGameObjectListEntity *object) { return object ? object->name() : "NULL"; }

struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("not a GS3DStuff::update call");
    }
};

b2AABB bounds() {
    b2AABB result;
    result.lowerBound.Set(-100, -100);
    result.upperBound.Set(100, 100);
    return result;
}

struct Host final : RetailGS3DStuffHost, RetailWorldVehicles {
    Trace &t;
    RetailEventManager manager;
    Lifetime lifetime;
    RetailGameObjectManagerLists lists{lifetime};
    b2World world{bounds(), b2Vec2(0, 0), true};
    RetailWorldStepState step; // Application +0x60 / +0x64
    std::uint32_t now = 0, last = 0;
    Object *doorVehicle = nullptr; // GS3DStuff::s_vehicle
    std::map<const RetailGameObjectListEntity *, std::deque<Object *>> despawn;
    std::vector<Object *> vehicles, pickables;
    float bodyX = 1.5f, bodyY = -2.5f;
    std::uint32_t flags = 0;
    std::int32_t car = 0;
    Object *vehicle = nullptr; // getVehicle
    const RetailEventReceiver *game = nullptr;
    explicit Host(Trace &trace) : t(trace) {}

    static Object &object(RetailGameObjectListEntity &entity) { return dynamic_cast<Object &>(entity); }
    std::string list(const std::vector<Object *> &objects) const {
        std::string text = "[";
        for (std::size_t i = 0; i < objects.size(); ++i)
            text += (i ? "," : "") + objects[i]->label;
        return text + "]";
    }

    // ---- the GS3DStuff state methods are retail_state_machine_test's
    RetailEventManager &events() override { return manager; }
    std::int32_t playerAmbientSound() override { throw std::logic_error("not a GS3DStuff::update call"); }
    void playAmbientSound(std::int32_t) override { throw std::logic_error("not a GS3DStuff::update call"); }
    void showHud() override { throw std::logic_error("not a GS3DStuff::update call"); }
    void clearTouchScreen() override { throw std::logic_error("not a GS3DStuff::update call"); }
    void renderLock() override { throw std::logic_error("not a GS3DStuff::update call"); }

    // ---- GS3DStuff::update
    bool doorVehicleSet() override { return doorVehicle != nullptr; }
    void initializeDoorVehicleDriver() override { t("Vehicle::initializeDriver(" + doorVehicle->label + ")"); }
    void clearDoorVehicle() override { doorVehicle = nullptr; }
    void updateScenePools(std::int32_t timestamp) override {
        t("SceneNodeManager::update(" + std::to_string(timestamp) + ")");
    }
    std::uint32_t realTime() override {
        t("device getTimer()->getRealTime() = " + std::to_string(now));
        return now;
    }
    std::uint32_t lastTime() override { return last; }
    void setLastTime(std::uint32_t value) override { last = value; }
    RetailCameraNode cameraNode; // CameraManager +8 (getCamera 0x331dd5)
    const RetailCameraNode &getCamera() override {
        t("CameraManager::getCamera()");
        return cameraNode;
    }
    void updateSpawnCenters() override { t("SpawnPoint::UpdateSpawnCenters()"); }
    RetailGameObjectListEntity *firstObject(std::int32_t selector) override {
        auto *first = lists.first(selector);
        t("GameObjectManager::GetFirst(" + std::to_string(selector) + ") = " + name(first));
        return first;
    }
    RetailGameObjectListEntity *checkForDespawn(RetailGameObjectListEntity &entity) override {
        RetailGameObjectListEntity *result = &entity;
        auto found = despawn.find(&entity);
        if (found != despawn.end() && !found->second.empty()) {
            result = found->second.front();
            found->second.pop_front();
        }
        t("GS3DStuff::checkForDespawn(" + name(&entity) + ") = " + name(result));
        return result;
    }
    bool sceneNodeVisible(RetailGameObjectListEntity &entity) override {
        auto &o = object(entity);
        if (!o.node)
            return false; // +0x10 NULL: no isVisible call
        t(o.label + " isVisible() = " + (*o.node ? "1" : "0"));
        return *o.node;
    }
    std::int32_t objectType(RetailGameObjectListEntity &entity) override { return object(entity).type; }
    std::uint32_t objectFlags(RetailGameObjectListEntity &entity) override { return object(entity).flags; }
    void clearVehicles() override { vehicles.clear(); }
    void clearPickables() override { pickables.clear(); }
    void appendVehicle(RetailGameObjectListEntity &entity) override { vehicles.push_back(&object(entity)); }
    void appendPickable(RetailGameObjectListEntity &entity) override { pickables.push_back(&object(entity)); }
    void updatePlayer() override { t("PlayerTest::Update()"); }
    void stepWorld(std::uint32_t elapsed) override { RetailWorldUpdate(world, step).advance(elapsed, *this); }
    void stopPlayerBody() override { bodyX = bodyY = 0.f; }
    std::uint32_t playerMovementFlags() override { return flags; }
    bool playerHasVehicle() override {
        t("PlayerTest getVehicle() = " + std::string(vehicle ? vehicle->label : "NULL"));
        return vehicle != nullptr;
    }
    void updatePlayerSceneNode() override {
        t("PlayerTest::UpdateSceneNode() body velocity " + hex8(bits(bodyX)) + " " + hex8(bits(bodyY)));
    }
    std::size_t vehicleCount() override { return vehicles.size(); }
    void stepVehicle(std::size_t index) override { t("Vehicle::step(" + vehicles.at(index)->label + ")"); }
    std::int32_t playerCarState() override { return car; }
    void checkVehicleProximity() override { t("GS3DStuff::checkVehicleProximity(" + list(vehicles) + ")"); }
    void checkPickableProximity() override { t("GS3DStuff::checkPickableProximity(" + list(pickables) + ")"); }
    void updateScripts(std::int32_t elapsed) override { t("ScriptManager::update(" + std::to_string(elapsed) + ")"); }
    void updateCamera(float elapsed) override { t("CameraManager::update(" + hex8(bits(elapsed)) + ")"); }
    void updateWantedLevel(double elapsed) override { t("WantedLevelManager::update(" + repr(elapsed) + ")"); }
    void updateTrails() override { t("TrailMgr::Update()"); }
    void updateVisibility(std::uint32_t elapsed) override {
        t("GS3DStuff::updateVisibility(" + std::to_string(elapsed) + ") lastTime " + std::to_string(last));
    }
    void attachEvent(std::int32_t id, RetailEventReceiver &receiver) override {
        t("EventManager::attach(" + std::to_string(id) + ", " + (&receiver == game ? "GS3DStuff+4" : "?") + ")");
        manager.attach(id, &receiver);
    }

    // ---- RetailWorldVehicles over the vehicles vector (the leaf's Update / UpdatePhysic / stepPhysic)
    std::size_t size() const override { return vehicles.size(); }
    void updateFrame(std::size_t index, std::int32_t elapsed) override { vehicles.at(index)->update(elapsed); }
    void updatePhysics(std::size_t index, float seconds) override {
        t("Vehicle::UpdatePhysic(" + vehicles.at(index)->label + ", " + hex8(bits(seconds)) + ") acc " +
          hex8(bits(step.accumulatorSeconds)) + " n " + std::to_string(step.completedSteps));
    }
    void synchronizePhysics(std::size_t index) override { t("Vehicle::stepPhysic(" + vehicles.at(index)->label + ")"); }
};

struct Run {
    Trace t;
    Host host{t};
    StateMachine sm;
    RetailGS3DStuff game{host};
    std::size_t rows = 0;
    Run() { host.game = &game; }

    void frame(const std::string &section, std::uint32_t now, std::uint32_t last, double timestamp,
               Object *doorVehicle = nullptr, std::uint32_t flags = 0, std::int32_t car = 0) {
        host.now = now;
        host.last = last;
        host.doorVehicle = doorVehicle;
        host.flags = flags;
        host.car = car;
        host.bodyX = 1.5f;
        host.bodyY = -2.5f;
        sm.update(timestamp); // StateMachine::update 0x2d6369 on an empty stack: only the timestamp (+0x18)
        std::vector<std::string> lines;
        lines.push_back("> now " + std::to_string(now) + " lastTime " + std::to_string(last) + " timestamp " +
                        repr(timestamp) + " s_vehicle " + (doorVehicle ? doorVehicle->label : "NULL") + " flags 0x" +
                        [&] {
                            char text[16];
                            std::snprintf(text, sizeof text, "%x", flags);
                            return std::string(text);
                        }() +
                        " +0x174 " + std::to_string(car) + " +0x15 " + (game.isDrawableFlag() ? "1" : "0") +
                        " +0x18 " + std::to_string(game.unknown24()) + " acc " +
                        hex8(bits(host.step.accumulatorSeconds)) + " n " + std::to_string(host.step.completedSteps));
        game.update(&sm);
        for (auto &line : t.lines)
            lines.push_back(line);
        t.lines.clear();
        lines.push_back("= lastTime " + std::to_string(host.last) + " s_vehicle " +
                        (host.doorVehicle ? host.doorVehicle->label : "NULL") + " +0x15 " +
                        (game.isDrawableFlag() ? "1" : "0") + " +0x18 " + std::to_string(game.unknown24()) +
                        " acc " + hex8(bits(host.step.accumulatorSeconds)) + " n " +
                        std::to_string(host.step.completedSteps) + " body " + hex8(bits(host.bodyX)) + " " +
                        hex8(bits(host.bodyY)) + " vehicles " + host.list(host.vehicles) + " pickables " +
                        host.list(host.pickables));
        // The original rows, without b2World::Step (the native leaf steps the real b2World; the steps are
        // the frame's counter, checked against the original's count).
        std::vector<std::string> expected;
        std::int32_t steps = 0;
        for (const auto &row : originalRows) {
            if (section != row.section)
                continue;
            ++rows;
            if (std::string(row.line) == "b2World::Step(0x3c888889, 10)")
                ++steps;
            else
                expected.push_back(row.line);
        }
        require(!expected.empty(), "No original rows for section \"" + section + "\".");
        require(lines == expected, "Section \"" + section + "\" differs from the original.\n  original:" +
                                       join(expected) + "\n  native:" + join(lines));
        require(steps == host.step.completedSteps, "Section \"" + section + "\": b2World::Step count " +
                                                       std::to_string(steps) + " (original) vs counter " +
                                                       std::to_string(host.step.completedSteps));
    }
};

void frames() {
    Run r;
    Trace &t = r.t;
    Object s(t, "S");
    Object l1a(t, "L1a"), l1b(t, "L1b");
    Object v1(t, "V1", 3, 0, true), n1(t, "N1", 5, 0, true), d1(t, "D1", 5, 0, true), i1(t, "I1", 15, 8, true),
        h1(t, "H1", 5, 8, false), z1(t, "Z1", 5), v2(t, "V2", 3, 0x18, true);
    auto &lists = r.host.lists;
    for (auto *o : {&l1a, &l1b})
        lists.add(*o, 1);
    for (auto *o : {&v1, &n1, &d1, &i1, &h1, &z1, &v2})
        lists.add(*o, 0);
    r.host.despawn[&d1] = {&i1};
    r.frame("frame 1: s_vehicle, 50 ms, on foot", 1050, 1000, 33.0, &s);
    require(!r.host.doorVehicle, "s_vehicle = 0 after initializeDriver");
    r.host.vehicle = &v1;
    r.host.despawn[&d1] = {&i1};
    r.frame("frame 2: in vehicle, 10 ms, attach", 1060, 1050, 16.75, nullptr, 0x400);
    r.host.vehicle = nullptr;
    r.host.despawn[&d1] = {&i1};
    r.frame("frame 3: 0x400 without vehicle, +0x174 4, 17 ms", 1077, 1060, -3.5, nullptr, 0x400, 4);
    r.host.despawn[&v1] = {nullptr};
    r.frame("frame 4: elapsed 0xfffffff0, head despawns to NULL", 1000, 1016, 1e9, nullptr, 0x4000);
    for (auto *o : {&l1a, &l1b, &v1, &n1, &d1, &i1, &h1, &z1, &v2})
        lists.remove(*o);
    r.frame("frame 5: 300 ms, empty lists", 1300, 1000, 300.0);
    require(r.rows == sizeof originalRows / sizeof originalRows[0], "Every original row is compared.");
    std::cout << "GS3DStuff::update: " << r.rows << " original rows match\n";
}

void d2iz() {
    // __aeabi_d2iz (libgcc fixdfsi): truncation, saturation, NaN 0.
    require(retailD2iz(33.9) == 33 && retailD2iz(-3.5) == -3 && retailD2iz(-0.0) == 0, "d2iz truncates toward zero");
    require(retailD2iz(2147483647.9) == 2147483647 && retailD2iz(4294967296.0) == 2147483647 &&
                retailD2iz(std::numeric_limits<double>::infinity()) == 2147483647,
            "d2iz saturates above INT32_MAX");
    require(retailD2iz(-2147483648.9) == std::numeric_limits<std::int32_t>::min() &&
                retailD2iz(-1e300) == std::numeric_limits<std::int32_t>::min(),
            "d2iz saturates below INT32_MIN");
    require(retailD2iz(std::numeric_limits<double>::quiet_NaN()) == 0, "d2iz of NaN is 0");
}

void nullMachine() {
    Trace t;
    Host host(t);
    RetailGS3DStuff game(host);
    bool refused = false;
    try {
        game.update(nullptr);
    } catch (const std::logic_error &) {
        refused = true;
    }
    require(refused && t.lines.empty(), "GS3DStuff::update without a StateMachine refuses before any callee");
}
} // namespace

int main() {
    try {
        frames();
        d2iz();
        nullMachine();
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "retail_gs3dstuff_update: ok\n";
    return 0;
}
