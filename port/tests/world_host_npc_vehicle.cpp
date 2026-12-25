// OG-208 (K20): RetailWorldNpcVehicles, the production NPC / Character / combat seat views of a Vehicle
// (world_host_npc_vehicle.h). world_host_npc_vehicle_original.inc is the original ARM code run under
// unicorn (port/build/reviews/OG-208/og208_oracle.py): Vehicle::getCollisionRect 0x30ae3d (its
// isEnabled gate, the shape walk, GetRight / GetFront and the margin) and Vehicle::getNearestDoorDummy
// 0x30b22d. The test runs the ported callees against those rows over genuine Box2D 2.0.1 bodies, every
// seat method against its native RetailVehicle / RetailLevelObject owner, the owner's identity rules,
// and every explicit-throw boundary.
#include "world_host_npc_vehicle.h"

#include "metatype_loader.h"
#include "retail_actor_graph.h"
#include "retail_vehicle.h"
#include "world_session_strict_hosts.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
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
#include "world_host_npc_vehicle_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> std::string rejection(F f) {
    try {
        f();
    } catch (const std::exception &error) {
        return error.what();
    }
    return {};
}
template <class F> void rejects(F f, const char *needle, const std::string &what) {
    const auto message = rejection(f);
    require(!message.empty() && message.find(needle) != std::string::npos, what + " (got: " + message + ")");
}
bool has(const char *section, const std::string &line) {
    for (const auto &l : oracle)
        if (std::strcmp(l.section, section) == 0 && line == l.line)
            return true;
    return false;
}
std::uint32_t bits(float value) {
    std::uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}
std::string hex(const std::array<RetailActorHeadingPoint, 4> &corners) {
    std::string out;
    char buffer[16];
    for (const auto &c : corners)
        for (float v : c) {
            std::snprintf(buffer, sizeof buffer, "%s%08x", out.empty() ? "" : " ", bits(v));
            out += buffer;
        }
    return out;
}

// ---- LevelObject world (genuine owners, test-owned lock / highlight / lifetime).
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K20 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K20 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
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
    b2World *world = new b2World(worldBounds(), b2Vec2(0.0f, 0.0f), true); // outlives the leaked objects
    StrictVehicleHost vehicleHost;

    Rig() { tables.setup(); }
    // Vehicles are never destroyed (their D2 reaches the strict K08 host): the shared owner's deleter
    // leaks the object, so releasing the owner expires the identity while the memory stays valid.
    std::shared_ptr<RetailVehicle> vehicle() {
        return std::shared_ptr<RetailVehicle>(new RetailVehicle(level, *world, vehicleHost), [](RetailVehicle *) {});
    }
    std::shared_ptr<RetailLevelObject> &plain() {
        return *new std::shared_ptr<RetailLevelObject>(std::make_shared<RetailLevelObject>(level));
    }
};

// ---------------------------------------------------------------- oracle: getCollisionRect 0x30ae3d
struct RectCase {
    const char *name;
    bool enabled;
    b2Vec2 position;
    std::vector<std::array<b2Vec2, 4>> shapes; // list order, head first
    RetailActorHeadingPoint column0, column1;   // the scene's absolute matrix columns 0 / 1
    float margin;
};

void collisionRectOracle(Rig &rig) {
    const std::array<b2Vec2, 4> box{b2Vec2(-1, -2), b2Vec2(1, -2), b2Vec2(1, 2), b2Vec2(-1, 2)};
    const std::array<b2Vec2, 4> skew{b2Vec2(-0.8f, -2.3f), b2Vec2(0.9f, -2.1f), b2Vec2(0.95f, 2.4f),
                                     b2Vec2(-0.85f, 2.2f)};
    const std::array<b2Vec2, 4> wide{b2Vec2(-1.1f, -2.6f), b2Vec2(1.1f, -2.6f), b2Vec2(1.1f, 2.6f),
                                     b2Vec2(-1.1f, 2.6f)};
    const std::vector<RectCase> cases{
        {"disabled", false, b2Vec2(1.5f, -2.25f), {box}, {0.25f, -0.75f, 0.1f}, {0.6f, 0.8f, -0.05f}, 50.0f},
        {"one", true, b2Vec2(1.5f, -2.25f), {box}, {0.25f, -0.75f, 0.1f}, {0.6f, 0.8f, -0.05f}, 50.0f},
        {"two", true, b2Vec2(-7.75f, 3.125f), {box, skew}, {-0.5f, 0.125f, 0.0f}, {0.333f, -0.9f, 0.2f}, 3.25f},
        {"negative", true, b2Vec2(100.125f, 37.5f), {wide}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, -12.5f},
    };
    for (const auto &c : cases) {
        std::array<RetailActorHeadingPoint, 4> corners{};
        if (c.enabled) {
            b2BodyDef definition;
            definition.position = c.position;
            definition.angle = 0.0f;
            b2Body *body = rig.world->CreateBody(&definition);
            // CreateShape prepends to m_shapeList: create the tail first.
            for (auto shape = c.shapes.rbegin(); shape != c.shapes.rend(); ++shape) {
                b2PolygonDef polygon;
                polygon.vertexCount = 4;
                for (int i = 0; i < 4; ++i)
                    polygon.vertices[i] = (*shape)[static_cast<std::size_t>(i)];
                body->CreateShape(&polygon);
            }
            const b2XForm &xf = body->GetXForm();
            require(bits(xf.R.col1.x) == bits(1.0f) && bits(xf.R.col1.y) == 0 && bits(xf.R.col2.x) == 0x80000000u &&
                        bits(xf.R.col2.y) == bits(1.0f),
                    "the angle-0 body transform the oracle was fed");
            corners = retailVehicleCollisionCorners(*body);
            const RetailActorHeadingPoint right{-c.column0[0], -c.column0[1], -c.column0[2]}; // GetRight sign flips
            const RetailActorHeadingPoint front{-c.column1[0], -c.column1[1], -c.column1[2]}; // GetFront
            retailVehicleCollisionMargin(corners, right, front, c.margin);
            rig.world->DestroyBody(body);
        } else {
            // The disabled gate through the view: a Vehicle whose LevelObject +4 bit 0 is clear.
            auto owned = rig.vehicle();
            RetailWorldNpcVehicles seats;
            require(!owned->enabled(), "a fresh Vehicle is disabled");
            corners = seats.seat(*owned)->collisionRect(c.margin);
        }
        const std::string line = std::string("case ") + c.name + " corners " + hex(corners);
        require(has("collisionRect", line), "getCollisionRect 0x30ae3d " + line);
    }
    // The shape walk boundaries: a body without shapes, a circle shape.
    b2BodyDef definition;
    b2Body *empty = rig.world->CreateBody(&definition);
    rejects([&] { retailVehicleCollisionCorners(*empty); }, "without shapes", "a body without shapes rejects");
    b2CircleDef circle;
    circle.radius = 1.0f;
    empty->CreateShape(&circle);
    rejects([&] { retailVehicleCollisionCorners(*empty); }, "not a polygon", "a circle shape rejects");
    rig.world->DestroyBody(empty);

    // OG-681: a car's own body. Vehicle::CreateBody 0x30fac9 creates the hull, the two b2CircleShape caps and
    // the sensor box; CreateShape prepends, so the list is sensor, cap, cap, hull and the hull's corners are the last ones
    // written. The caps' words at +0x58 are overwritten: a car with caps answers exactly what its hull alone does.
    const auto corners = [&](bool caps, bool hull, int hullVertices) {
        b2BodyDef at;
        at.position = b2Vec2(3.5f, -8.25f);
        at.angle = 0.7f;
        b2Body *body = rig.world->CreateBody(&at);
        b2PolygonDef shape;
        shape.vertexCount = hullVertices;
        const b2Vec2 outline[5] = {b2Vec2(-0.9f, -2.1f), b2Vec2(0.9f, -2.1f), b2Vec2(0.9f, 2.1f), b2Vec2(-0.9f, 2.1f),
                                   b2Vec2(-1.2f, 0.0f)};
        for (int i = 0; i < hullVertices; ++i)
            shape.vertices[i] = outline[i];
        if (hull)
            body->CreateShape(&shape);
        if (caps) {
            for (const float y : {2.1f, -2.1f}) {
                b2CircleDef cap;
                cap.radius = 0.9f;
                cap.localPosition = b2Vec2(0.0f, y);
                body->CreateShape(&cap);
            }
            b2PolygonDef sensor;
            sensor.SetAsBox(4.0f, 9.0f);
            sensor.isSensor = true;
            body->CreateShape(&sensor);
        }
        std::array<RetailActorHeadingPoint, 4> out{};
        try {
            out = retailVehicleCollisionCorners(*body);
        } catch (...) {
            rig.world->DestroyBody(body);
            throw;
        }
        rig.world->DestroyBody(body);
        return out;
    };
    const auto car = corners(true, true, 4);
    require(hex(car) == hex(corners(false, true, 4)), "a car's caps and sensor change nothing: the hull's corners survive");
    require(std::abs(car[0][0] - (3.5f + -0.9f * std::cos(0.7f) + 2.1f * std::sin(0.7f)) * 100.0f) < 0.01f &&
                std::abs(car[0][1] - (-8.25f + -0.9f * std::sin(0.7f) - 2.1f * std::cos(0.7f)) * 100.0f) < 0.01f,
            "the car's first corner is the hull's first vertex in the world");
    // The loop reads exactly four vertices: a fifth is ignored, a triangular hull has no fourth.
    require(hex(corners(true, true, 5)) == hex(car), "a hull's fifth vertex is not read");
    rejects([&] { corners(true, true, 3); }, "with fewer", "a triangular hull rejects");
    rejects([&] { corners(true, false, 4); }, "not a polygon", "a body whose last shape is a cap rejects");
}

// ---------------------------------------------------------------- oracle: getNearestDoorDummy 0x30b22d
void nearestDoorOracle() {
    struct Case {
        const char *name;
        RetailActorHeadingPoint left, right, point;
    };
    const Case cases[] = {
        {"left", {1.0f, 2.0f, 0.0f}, {5.0f, 6.0f, 0.0f}, {1.5f, 2.5f, 0.0f}},
        {"right", {1.0f, 2.0f, 0.0f}, {5.0f, 6.0f, 0.0f}, {4.5f, 5.0f, 3.0f}},
        {"tie", {-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 7.0f, 0.0f}},
        {"zignored", {0.0f, 0.0f, 100.0f}, {0.0f, 0.125f, -1.0f}, {0.0f, 0.0f, 99.0f}},
        {"zignored2", {3.0f, 0.0f, -50.0f}, {0.0f, 2.5f, 0.0f}, {0.0f, 0.0f, -50.0f}},
    };
    for (const auto &c : cases) {
        const bool left = retailVehicleNearestDoorIsLeft(c.left, c.right, c.point);
        const std::string line = std::string("case ") + c.name + " -> " + (left ? "left" : "right") + " point.z 00000000";
        require(has("nearestDoor", line), "getNearestDoorDummy 0x30b22d " + line);
    }
}

// ---------------------------------------------------------------- the seat view over its native owners
void seatView(Rig &rig) {
    RetailWorldNpcVehicles seats;
    auto owned = rig.vehicle();
    RetailVehicle &v = *owned;
    auto seat = seats.seat(v);
    RetailNpcVehicle &npc = *seat;
    RetailCharacterVehicle &character = *seat;
    RetailCombatSeatVehicle &combat = *seat;

    // RetailNpcVehicle scalar reads.
    require(!npc.isEnabled() && npc.isEnabled() == v.enabled(), "isEnabled is LevelObject +4 & 1");
    require(!npc.explosionFlag() && !npc.explosionFinished(), "explosion bytes +421 / +901 (Vehicle(int) 0)");
    require(npc.getSpeed() == v.getSpeedKmh() && npc.getSpeed() == 0.0f, "vt+0x58 Vehicle::GetSpeed 0x307ba5");
    require(npc.leftDoor() == nullptr && npc.rightDoor() == nullptr, "door dummies +316 / +320 before grab");
    for (std::size_t i = 0; i < 4; ++i)
        require(npc.wheelPosition(i) == v.wheelPositions()[i], "wheel position +512 + 12 * wheel");
    rejects([&] { npc.wheelPosition(4); }, "four wheels", "wheel 4 rejects");
    require(&npc.levelObject() == &v, "levelObject is the Vehicle itself");

    // Door / scene / position reads of a Vehicle without a grabbed scene: the original NULL calls.
    rejects([&] { npc.doorAbsolutePosition(nullptr); }, "NULL door", "NULL door rejects");
    int foreign = 0;
    rejects([&] { npc.doorAbsolutePosition(&foreign); }, "+316 / +320", "a non-door identity rejects");
    rejects([&] { npc.nearestDoorDummy({0, 0, 0}); }, "0x30b22d", "nearestDoorDummy without doors rejects");
    rejects([&] { character.leftDoorAbsolutePosition(); }, "NULL door", "leftDoorAbsolutePosition without a door");
    rejects([&] { character.absoluteTransformation(); }, "without a scene", "absoluteTransformation without a scene");
    rejects([&] { character.getPosition(); }, "scene", "GetPosition 0x31684d without a scene");
    rejects([&] { character.getRight(); }, "scene", "GetRight 0x317855 without a scene");
    rejects([&] { character.getFront(); }, "scene", "GetFront 0x31782d without a scene");

    // Vehicle::setDriver 0x308e49 through retailVehicleSetDriver (OG-209): NULL driver.
    character.setDriver(nullptr);
    require(v.driverObject() == nullptr && combat.driver() == nullptr, "setDriver(NULL): +696 = NULL");

    // RetailCombatSeatVehicle.
    require(!combat.immobilized() && combat.immobilized() == v.state().immobilized, "immobilized +1006");
    require(!combat.named(), "LevelObject +28 NULL");
    v.setName("seat_car");
    require(combat.named() && v.name() != nullptr, "LevelObject +28 != NULL after SetName");
    auto &other = rig.plain();
    combat.setAiTarget(other.get());
    require(combat.aiTarget() == other.get() && v.aiTarget() == other.get(), "aiTarget +140");
    combat.setAiTarget(nullptr);
    require(combat.aiTarget() == nullptr && v.aiTarget() == nullptr, "aiTarget +140 cleared");
    combat.flags344() |= 0x400800u;
    require(v.aiFlags() == combat.flags344() && (v.driveFlags() & 0x400800u) == 0x400800u, "flags344 +344 is the field");
    v.setAiSpeed(7.5f);
    combat.copy188To776();
    require(v.aiSpeed() == v.unknown188(), "+776 = +188");
    require(combat.object() == &v, "the Vehicle as LevelObject");

    // OG-252: the former explicit throws over their RetailVehicle / RetailLevelObject owners.
    // isLowVehicle 0x308ef1 strcmp reads enterAnim (+284), which Vehicle(int) leaves unwritten until
    // Vehicle::Load 0x310078 (the loaded cases are retail_vehicle_test's OG-252 rows).
    rejects([&] { character.isLowVehicle(); }, "0x308ef1", "isLowVehicle before Load reads an unwritten +284");
    rejects([&] { character.seatedAnimation(); }, "0x308ef1", "getSeatedAnimation 0x308f1d calls isLowVehicle");
    rejects([&] { combat.seatedAnimation(); }, "0x308ef1", "combat getSeatedAnimation calls isLowVehicle");
    // mobilize 0x30a3e5 (StrictVehicleHost answers areBlockingCommandsSkipped only through K10):
    // the strict host rejects at the first callee, before any field changes.
    rejects([&] { combat.mobilize(); }, "blockingCommandsSkipped", "mobilize reaches ScriptManager first");
    require(!v.state().immobilized, "+1006 unchanged");
    // Character::switchMoveAnimation 0x2f69c2..0x2f69c8: ldr +4; orrs 0x80; str +4.
    const auto before = v.flags();
    combat.setFlags4Bit80();
    require(v.flags() == (before | 0x80u), "LevelObject +4 |= 0x80 (storeFlags4)");
    v.storeFlags4(before);
    // NPC::UpdateCarPosIfUnderWheel 0x2fe824: Vehicle +656 + 4 * wheel = z.
    for (std::size_t i = 0; i < 4; ++i) {
        npc.setWheelGroundHeight(i, 10.5f + static_cast<float>(i));
        require(v.groundHeights()[i] == 10.5f + static_cast<float>(i), "the +656 + 4 * wheel store");
    }
    rejects([&] { npc.setWheelGroundHeight(4, 1.0f); }, "four wheels", "wheel 4 ground height rejects");
}

// ---------------------------------------------------------------- the owner's identity rules
void owner(Rig &rig) {
    RetailWorldNpcVehicles seats;
    auto owned = rig.vehicle();
    auto first = seats.seat(*owned);
    require(seats.seat(*owned) == first && seats.npcVehicle(*owned) == first, "one view per Vehicle");
    require(&seats.vehicle(*first) == owned.get(), "RetailSpawnSeatVehicles::vehicle maps the seat back");
    require(&seats.combatSeat(*first) == static_cast<RetailCombatSeatVehicle *>(first.get()), "combatSeat");
    require(seats.vehicleOf(nullptr) == nullptr, "a NULL identity stays NULL");
    require(seats.vehicleOf(owned.get()) == first, "a Vehicle identity designates its seat");
    rejects([&] { seats.vehicleOf(rig.plain().get()); }, "not a Vehicle", "a non-Vehicle identity rejects");

    // A seat view another owner built is not this owner's.
    RetailWorldNpcVehicles others;
    auto foreign = others.seat(*owned);
    rejects([&] { seats.vehicle(*foreign); }, "does not hold", "a foreign seat view rejects");

    // A Vehicle no shared owner holds has no identity.
    RetailVehicle &loose = *new RetailVehicle(rig.level, *rig.world, rig.vehicleHost);
    rejects([&] { seats.seat(loose); }, "no shared owner", "an unowned Vehicle rejects");

    // The Vehicle dies: its view rejects every operation; the address answers a new view.
    const std::weak_ptr<RetailWorldNpcVehicle> held = first;
    RetailVehicle *address = owned.get();
    owned.reset();
    first.reset();
    require(!held.expired(), "the retired view stays alive for its holders");
    rejects([&] { held.lock()->isEnabled(); }, "destroyed", "a dead Vehicle's view rejects");
    rejects([&] { seats.vehicle(*held.lock()); }, "destroyed", "a dead Vehicle's seat maps to nothing");
    auto reborn = std::shared_ptr<RetailVehicle>(address, [](RetailVehicle *) {});
    auto next = seats.seat(*reborn);
    require(next != held.lock() && seats.liveCount() == 1, "a new owner at the address gets a new view");
}
} // namespace

int main() {
    try {
        Rig rig;
        collisionRectOracle(rig);
        nearestDoorOracle();
        seatView(rig);
        owner(rig);
    } catch (const std::exception &error) {
        std::cerr << "world_host_npc_vehicle_test: " << error.what() << '\n';
        return 1;
    }
    std::cout << "world_host_npc_vehicle_test: ok\n";
    return 0;
}
