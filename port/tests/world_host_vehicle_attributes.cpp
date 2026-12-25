// OG-196 (HOST_INVENTORY.md K45): the Vehicle PhysicAttributes (RetailWorldVehiclePhysicAttributes /
// RetailWorldVehicleAttributes) and GS3DStuff::update's vehicle vector (RetailWorldEligibleVehicles)
// against original execution (tests/world_host_vehicle_attributes_original.inc,
// port/build/reviews/OG-196/og196_oracle.py: unicorn over the retail PhysicAttributes::IsPositionOnJump
// 0x31a67d, SetIsOnGround 0x319889 and PhysicAttributes(int, b2Body*) 0x31b29d), and every K45
// method over its native owners (RetailHeightController, RetailJumpController, a real Box2D world).
// The vehicle step through the production vector is also exercised by retail_vehicle_test's OG-142
// scenario frames (tests/retail_vehicle.cpp), which match the original Vehicle execution.
#include "world_host_vehicle_attributes.h"

#include "metatype_loader.h"
#include "navigation_loader.h"
#include "retail_actor_graph.h"
#include "retail_game_object_list.h"
#include "retail_scene_pool.h"
#include "world_session_strict_hosts.h"

#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
float number(std::uint32_t value) {
    float f;
    std::memcpy(&f, &value, sizeof f);
    return f;
}
std::uint32_t bits(float value) {
    std::uint32_t u;
    std::memcpy(&u, &value, sizeof u);
    return u;
}
#include "world_host_vehicle_attributes_original.inc"

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action, const std::string &message) {
    try {
        action();
    } catch (const std::logic_error &) {
        return;
    }
    throw std::runtime_error("expected a rejection: " + message);
}

using Point = RetailHeightPoint;

b2AABB bounds() {
    b2AABB b;
    b.lowerBound.Set(-2000.0f, -2000.0f);
    b.upperBound.Set(2000.0f, 2000.0f);
    return b;
}

// ---------------------------------------------------------------- terrain (PhysicAttributes arrays)
struct Terrain {
    CityMesh mesh;
    CityNavigation nav;
    std::unique_ptr<RetailHeightTerrain> context;
    explicit Terrain(Point translation = {0, 0, 0}) {
        // Two flat triangles over [-1000, 1000]^2 at z = 10 (buffer 0) and one sloped triangle (buffer 1).
        const std::vector<std::pair<std::vector<Point>, std::vector<std::uint16_t>>> buffers = {
            {{{-1000, -1000, 10}, {1000, -1000, 10}, {-1000, 1000, 10}, {1000, 1000, 10}}, {0, 1, 2, 2, 1, 3}},
            {{{2000, 2000, 0}, {3000, 2000, 100}, {2000, 3000, 50}}, {0, 1, 2}}};
        nav.buffers.resize(buffers.size());
        for (std::size_t b = 0; b < buffers.size(); ++b) {
            const auto base = static_cast<std::uint16_t>(mesh.positions.size());
            mesh.positions.insert(mesh.positions.end(), buffers[b].first.begin(), buffers[b].first.end());
            std::vector<std::uint16_t> indices;
            for (auto i : buffers[b].second)
                indices.push_back(static_cast<std::uint16_t>(i + base));
            mesh.buffers.push_back({"", indices});
            const auto count = indices.size() / 3;
            nav.buffers[b].roadFlags.assign(count, 0);
            for (std::size_t i = 0; i < 8; ++i)
                nav.buffers[b].neighbors[i].assign(count, i < 6 ? UINT16_MAX : 0);
            nav.buffers[b].overlaps.resize(count);
        }
        nav.materialBuffers.fill(0);
        nav.cliffVertexKeys.resize(mesh.positions.size() * 2);
        context = std::make_unique<RetailHeightTerrain>(mesh, nav, translation);
    }
};

struct Physics {
    Terrain terrain;
    b2World world{bounds(), b2Vec2(0.0f, 0.0f), true};
    b2Body *body() {
        b2BodyDef definition;
        return world.CreateBody(&definition);
    }
};

// ---------------------------------------------------------------- IsPositionOnJump 0x31a67d
std::size_t onJumpCases() {
    for (const auto &o : originalOnJump) {
        RetailJumpState state;
        state.enabled = o.enabled != 0; // ldrb +0x70; cmp #0
        state.centreCm = {o.centre[0], o.centre[1], o.centre[2]};
        const Point point{o.point[0], o.point[1], o.point[2]};
        require(RetailJumpController::isPositionOnJump(state, point) == o.result,
                std::string("PhysicAttributes::IsPositionOnJump ") + o.label);
    }
    return std::size(originalOnJump);
}

// ---------------------------------------------------------------- PhysicAttributes(count, body) 0x31b29d
std::size_t ctorCases() {
    std::size_t words = 0;
    for (const auto &o : originalCtor) {
        const std::string label = std::string("PhysicAttributes(") + std::to_string(o.count) + ", body) " + o.label;
        Physics p;
        // s_PoolID before: the taken entries are live controllers of the same terrain context.
        std::vector<std::unique_ptr<RetailHeightController>> taken;
        std::uint32_t highest = 0;
        for (std::uint32_t i = 0; i < o.takenCount; ++i)
            highest = std::max<std::uint32_t>(highest, o.taken[i] + 1u);
        for (std::uint32_t i = 0; i < highest; ++i)
            taken.push_back(std::make_unique<RetailHeightController>(*p.terrain.context, p.world, 1));
        for (std::uint32_t i = 0; i < highest; ++i) {
            bool kept = false;
            for (std::uint32_t k = 0; k < o.takenCount; ++k)
                kept = kept || o.taken[k] == i;
            if (!kept)
                taken[i].reset();
        }
        b2Body *body = p.body();
        RetailPhysicsOwnerState owner{3, 1, 2, 77};
        RetailWorldVehiclePhysicAttributes a(*p.terrain.context, p.world, o.count, *body, owner);
        require(a.index() == o.index, label + ": +0 index (first free s_PoolID entry)");
        require(o.bodyKept && &a.body() == body && o.infoCount == o.count, label + ": +4 body, +0xc count");
        require(!a.jumpController().state().enabled && o.jumpEnabled == 0, label + ": +0x70 disabled");
        require(owner.currentJumpState == static_cast<std::int32_t>(o.jumpCounter), label + ": +0x74 counter zeroed");
        for (std::size_t k = 0; k < 15; ++k) {
            const auto &s = a.jumpController().state();
            const float value = k < 12 ? s.quadCm[k / 3][k % 3] : s.centreCm[k - 12];
            require(bits(value) == o.zeroWords[k], label + ": +0x34..+0x6c quad / centre");
        }
        for (std::uint32_t slot = 0; slot < o.count; ++slot) {
            const auto &s = a.heightController().state(slot);
            const auto &w = o.slots[slot];
            const std::string at = label + " slot " + std::to_string(slot);
            require(s.onGround == (w.onGround != 0) && s.wasOnGround == (w.wasOnGround != 0),
                    at + ": +0x88 / +0x89 ground (PhysicInfo::Reset)");
            require(s.randomEdge.edge == w.edge && s.randomEdge.triangle.indexOffset == w.edgeOffset &&
                        s.randomEdge.triangle.buffer == w.edgeBuffer && s.randomEdge.laneOrdinal == w.lane &&
                        s.randomEdge.intersectionSeen == (w.intersection != 0),
                    at + ": +0x4c..+0x54 random-edge cursor");
            require(bits(s.cached[2]) == w.cachedZ, at + ": +0x48 cached Z");
            require(s.hasHeightmap == (w.node != 0) && !a.hasHeightmap(slot), at + ": +0x04 node NULL");
            require(a.infoFlag84(slot) == (w.intersection != 0), at + ": +0x54 through infoFlag84");
            words += 11;
        }
        rejects([&] { a.heightController().state(o.count); }, label + ": exactly count PhysicInfo slots");
    }
    return words;
}

// ---------------------------------------------------------------- SetIsOnGround 0x319889
std::size_t groundCases() {
    Physics p;
    RetailPhysicsOwnerState owner{3, 0, 0, 0};
    RetailWorldVehiclePhysicAttributes a(*p.terrain.context, p.world, 5, *p.body(), owner);
    std::size_t row = 0;
    for (const auto &call : originalGroundCalls) {
        a.setIsOnGround(call[0], call[1] != 0);
        for (std::size_t slot = 0; slot < 5; ++slot) {
            const auto &s = a.heightController().state(slot);
            require(s.onGround == (originalGround[row][2 * slot] != 0) &&
                        s.wasOnGround == (originalGround[row][2 * slot + 1] != 0),
                    "PhysicAttributes::SetIsOnGround call " + std::to_string(row) + " slot " + std::to_string(slot));
        }
        ++row;
    }
    return row * 10;
}

// ---------------------------------------------------------------- live reads over the native owners
void liveReads() {
    Physics p;
    RetailPhysicsOwnerState owner{3, 0, 0, 0};
    b2Body *body = p.body();
    RetailWorldVehiclePhysicAttributes a(*p.terrain.context, p.world, 5, *body, owner);
    RetailHeightController twin(*p.terrain.context, p.world, 5);
    auto &h = a.heightController();
    require(a.index() == h.groupIndex() - 1 && a.index() != twin.groupIndex() - 1, "getIndex is the s_PoolID entry");
    // PhysicAttributes::Init on buffer 1 (the sloped triangle), then the slot reads follow the state.
    h.init(1, 0, {2100, 2100, 0});
    twin.init(1, 0, {2100, 2100, 0});
    require(a.materialType(0) == 1 && a.hasHeightmap(0) && a.normal(0) == h.state(0).normal,
            "materialType / hasHeightmap / normal read PhysicInfo[0] +0x00 / +0x04 / +0x30");
    require(a.materialType(3) == UINT16_MAX && !a.hasHeightmap(3), "an unselected slot: +0x00 = 0xffff, +0x04 NULL");
    // GetHeight 0x31ff49 and GetHeightFrom 0x320041 are the controller's (bit-identical to a twin).
    for (const Point &q : {Point{2200, 2150, 40}, Point{2500, 2100, 0}, Point{2150, 2600, 5}}) {
        const float got = a.height(q, 0, false), want = twin.height(q, 0, false);
        require(bits(got) == bits(want) && h.state(0).cached == twin.state(0).cached, "GetHeight(p, 0, false)");
        const float from = a.heightFrom(0, q, 2), wantFrom = twin.heightFrom(0, q, 2);
        require(bits(from) == bits(wantFrom) && h.state(2).triangle.buffer == twin.state(2).triangle.buffer,
                "GetHeightFrom(0, p, 2)");
        require(a.materialType(2) == 1 && a.hasHeightmap(2), "GetHeightFrom copied the source's +0x00 / +0x04");
    }
    // _processAIFlags' PhysicInfo[0] +84 byte: the random-edge intersection marker.
    require(!a.infoFlag84(0), "+84 clear after construction");
    a.setInfoFlag84(0, true);
    require(a.infoFlag84(0) && h.state(0).randomEdge.intersectionSeen && !a.infoFlag84(1), "+84 store of slot 0");
    a.setInfoFlag84(0, false);
    require(!h.state(0).randomEdge.intersectionSeen, "+84 cleared (strb 0)");
    rejects([&] { a.materialType(5); }, "slot beyond the five PhysicInfo");
}

// ---------------------------------------------------------------- the K45 host over a Vehicle
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("player target"); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override { throw std::logic_error("create"); }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};
// The K08 facade's K45 row forwards to the host (as the session's facades do); the ~Vehicle
// boundaries of a body-less, driverless Vehicle answer; everything else is strict.
struct Facade final : StrictVehicleHost {
    RetailWorldVehicleAttributes *k45 = nullptr;
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(RetailVehicle &v, int count, b2Body &b) override {
        return k45->createPhysicAttributes(v, count, b);
    }
    const RetailLevelObject *player() override { return nullptr; }
    void saveAndStopRadio(RetailVehicle &) override {}
    void stopSound(std::int32_t) override {}
    void stopCarSounds(RetailVehicle &) override {}
    void updateCarSounds(RetailVehicle &, float, std::uint32_t) override {}
    void vehicleDestroyed(RetailVehicle &) override {}
    void destroyCarSounds(RetailVehicle &) override {}
    void dropExplosionAnimator(RetailVehicle &) override {}
    bool hasNode(RetailVehicle &, RetailVehicleNode) override { return false; }
};
struct Level {
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
};

// A jump surface: a real four-vertex polygon whose metadata is a jump surface (JUMP_PHYSICS.md).
b2Shape &jumpSurface(b2World &world, RetailPhysicsBodyData &data) {
    b2BodyDef definition;
    definition.position.Set(1.0f, 2.0f);
    b2Body *body = world.CreateBody(&definition);
    body->SetUserData(&data);
    b2PolygonDef polygon;
    polygon.SetAsBox(1.0f, 1.0f);
    return *body->CreateShape(&polygon);
}

void host() {
    Physics p;
    Level l;
    RetailHeightTerrain *terrain = nullptr;
    RetailWorldVehicleAttributes k45(RetailWorldVehicleAttributesOwners{[&]() { return terrain; }, p.world});
    Facade facade;
    facade.k45 = &k45;
    auto vehicle = std::make_shared<RetailVehicle>(l.level, p.world, facade);
    b2Body *body = p.body();
    // Before step 6's terrain: the native s_PoolID lives in the terrain context.
    rejects([&] { k45.createPhysicAttributes(*vehicle, 5, *body); }, "PhysicAttributes before the step-6 terrain");
    terrain = p.terrain.context.get();
    vehicle->ownerIdentity().currentJumpState = 41;
    auto created = facade.createPhysicAttributes(*vehicle, 5, *body);
    auto &a = dynamic_cast<RetailWorldVehiclePhysicAttributes &>(*created);
    require(&a.owner() == &vehicle->ownerIdentity() && vehicle->ownerIdentity().currentJumpState == 0,
            "the jump state is the Vehicle's Box2DUserInfo owner (+116 zeroed)");
    require(&k45.heightController(a) == &a.heightController(), "K09 / K21 height owner of a Vehicle +24");
    RetailWorldAiVehicleAttributes &ai = k45;
    require(&ai.heightController(a) == &a.heightController(), "the K21 GetNextRandomPos height owner");
    require(k45.liveAttributes() == 1, "one live Vehicle PhysicAttributes");
    // Attributes of another origin.
    struct Foreign final : RetailVehiclePhysicAttributes {
        std::uint16_t materialType(std::size_t) override { return 0; }
        bool hasHeightmap(std::size_t) override { return false; }
        RetailVehiclePoint normal(std::size_t) override { return {}; }
        float height(const RetailVehiclePoint &, std::size_t, bool) override { return 0; }
        float heightFrom(std::size_t, const RetailVehiclePoint &, std::size_t) override { return 0; }
        bool isPositionOnJump(const RetailVehiclePoint &) override { return false; }
        std::int32_t jumpFlags() override { return 0; }
        void setIsOnGround(std::size_t, bool) override {}
        std::int32_t index() override { return 0; }
        bool infoFlag84(std::size_t) override { return false; }
        void setInfoFlag84(std::size_t, bool) override {}
    } foreign;
    rejects([&] { k45.heightController(foreign); }, "PhysicAttributes the K45 host did not build");
    rejects([&] { k45.createPhysicAttributes(*vehicle, 0, *body); }, "PhysicAttributes with no PhysicInfo slot");

    // ContactFilter's SetCurrentJumpShape: a Vehicle owner's surface lands in its PhysicAttributes.
    RetailPhysicsBodyData surfaceData{nullptr, std::nullopt, {10.0f, 50.0f, 130.0f, 900.0f}, true, 0x2a};
    b2Shape &surface = jumpSurface(p.world, surfaceData);
    RetailPhysicsOwnerState stranger{5, 0, 0, 0};
    require(!k45.setCurrentJumpShape(stranger, surface), "an owner that is not a K45 Vehicle is not answered");
    require(!a.isPositionOnJump({100, 200, 272.5f}) && a.jumpFlags() == 0, "no jump surface yet");
    require(k45.setCurrentJumpShape(vehicle->ownerIdentity(), surface), "the Vehicle's jump surface");
    const auto &jump = a.jumpController().state();
    require(jump.enabled && a.jumpFlags() == 0x2a, "SetCurrentJumpShape: enabled, +113 = metadata +25");
    require(a.isPositionOnJump(jump.centreCm), "IsPositionOnJump at the snapshot centre");
    require(!a.isPositionOnJump({jump.centreCm[0] + 300.0f, jump.centreCm[1], jump.centreCm[2]}),
            "IsPositionOnJump at the 300cm radius");
    // GetHeight 0x31ff49 composes the jump: over the quad, above the flat z = 10 terrain.
    a.heightController().initializeSelected(0, {0, 3}, {50, 150, 10});
    const float over = a.height({100, 200, 100}, 0, false);
    RetailJumpController reference(stranger);
    reference.setCurrentShape(surface);
    require(bits(over) == bits(reference.height({100, 200, 100})) && over > 10.0f,
            "GetHeight selects the jump height over the terrain's");
    require(vehicle->ownerIdentity().currentJumpState == 1, "the counter is the Vehicle owner's (slot 0 reset, +1)");
    // Destruction unregisters the Vehicle owner.
    created.reset();
    require(k45.liveAttributes() == 0 && !k45.setCurrentJumpShape(vehicle->ownerIdentity(), surface),
            "a destroyed PhysicAttributes is no longer the Vehicle's jump owner");
    p.world.DestroyBody(surface.GetBody());

    // GS3DStuff::update's vector: shared GameObjectManager identities only, live at each use.
    RetailWorldEligibleVehicles eligible;
    require(eligible.size() == 0, "an empty vector is valid");
    eligible.append(*vehicle);
    auto other = std::make_shared<RetailVehicle>(l.level, p.world, facade);
    eligible.append(*other);
    require(eligible.size() == 2 && &eligible.at(0) == vehicle.get() && &eligible.at(1) == other.get(),
            "the vector keeps the GameObjectManager pass order");
    RetailVehicle unshared(l.level, p.world, facade);
    rejects([&] { eligible.append(unshared); }, "a Vehicle no shared owner holds");
    other.reset();
    rejects([&] { eligible.updatePhysics(1, 1.f / 60.f); }, "a destroyed Vehicle entry");
    rejects([&] { eligible.synchronizePhysics(2); }, "an index past the vector");
    // A body-less Vehicle: UpdatePhysic / stepPhysic are the Vehicle's (it requires its PhysicAttributes).
    rejects([&] { eligible.updatePhysics(0, 1.f / 60.f); }, "Vehicle::UpdatePhysic before CreateBody");
    eligible.clear();
    require(eligible.size() == 0, "clear (end = begin)");
}
} // namespace

int main() {
    try {
        const auto jumps = onJumpCases();
        const auto ctor = ctorCases();
        const auto ground = groundCases();
        liveReads();
        host();
        std::cout << "OG-196 K45 matched original execution: PhysicAttributes::IsPositionOnJump " << jumps
                  << " cases, PhysicAttributes(count, body) " << std::size(originalCtor) << " cases (" << ctor
                  << " slot words), SetIsOnGround " << std::size(originalGroundCalls) << " calls (" << ground
                  << " ground bytes); K45 host, live reads and the vehicle vector checked.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
