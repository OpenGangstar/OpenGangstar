// OG-271: PhysicAttributes::IntersectSegmentWithHeightMap 0x31da29 (-> 0x31b9a9) replayed bit for bit
// against original execution (retail_raycast_original.inc, port/build/reviews/OG-271/og271_oracle.py),
// and LevelObject::canSeeLevelObject 0x317381 / CastRay 0x3179d5 over native Box2D bodies.
//
//   retail_raycast_test                              synthetic original rows + LevelObject rays
//   retail_raycast_test --assets <dir> [--oracle-dump] the retail height map (the dump feeds
//                                                    og271_oracle.py compare)
#include "retail_raycast.h"
#include "filesystem.h"
#include "retail_scene.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Point = RetailHeightPoint;
using Ref = CityNavigation::TriangleRef;
using Bits3 = std::array<std::uint32_t, 3>;

struct OriginalRow {
    std::uint16_t buffer, offset;
    int node;
    std::array<std::uint32_t, 9> vertices;
    Bits3 start, end, pointBefore, normalBefore;
    std::uint32_t result;
    Bits3 point, normal;
    std::uint16_t generation;
    std::vector<std::array<std::uint32_t, 3>> changed; // buffer, triangle, lane-7 word
};
struct OriginalFixture {
    Bits3 translation;
    std::vector<Bits3> vertices;
    std::vector<std::vector<std::uint16_t>> indices;
    std::vector<std::array<std::vector<std::uint16_t>, 8>> lanes;
    std::vector<std::vector<std::vector<std::array<std::uint16_t, 2>>>> overlaps;
    std::vector<OriginalRow> rows;
};
#include "retail_raycast_original.inc"

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
float value(std::uint32_t bits) {
    float result;
    std::memcpy(&result, &bits, 4);
    return result;
}
std::uint32_t bits(float v) {
    std::uint32_t result;
    std::memcpy(&result, &v, 4);
    return result;
}
Point point(const Bits3 &b) { return {value(b[0]), value(b[1]), value(b[2])}; }
Bits3 bits(const Point &p) { return {bits(p[0]), bits(p[1]), bits(p[2])}; }
b2AABB worldBounds() {
    b2AABB b;
    b.lowerBound.Set(-2000, -2000);
    b.upperBound.Set(2000, 2000);
    return b;
}
template <class F> bool throwsNaming(F &&f, const char *text) {
    try {
        f();
    } catch (const std::exception &e) {
        return std::string(e.what()).find(text) != std::string::npos;
    }
    return false;
}

// The native RetailHeightState the oracle writes to PhysicInfo[0] (+0 buffer, +4 node, +8 offset,
// +0x0c..+0x2c vertices). The slot is off the ground so setPhysicInfo does not build cliff strips.
void select(RetailHeightController &controller, const RetailHeightSceneNode *node, Ref triangle,
            const std::array<Point, 3> &vertices) {
    RetailHeightState info;
    info.triangle = triangle;
    info.selectedNode = node;
    info.hasHeightmap = node != nullptr;
    info.vertices = vertices;
    controller.setGroundState(0, false);
    controller.setPhysicInfo(info, 0);
}

std::vector<std::array<std::uint32_t, 3>> changedWords(const std::vector<std::vector<std::uint16_t>> &before,
                                                       const std::vector<std::vector<std::uint16_t>> &after) {
    std::vector<std::array<std::uint32_t, 3>> result;
    for (std::size_t b = 0; b < before.size(); ++b)
        for (std::size_t i = 0; i < before[b].size(); ++i)
            if (before[b][i] != after[b][i])
                result.push_back({std::uint32_t(b), std::uint32_t(i), after[b][i]});
    return result;
}

// ---------------------------------------------------------------- original rows
void original() {
    std::size_t rows = 0, hits = 0, walks = 0;
    for (const auto &fixture : originalFixtures) {
        CityMesh mesh;
        for (const auto &v : fixture.vertices)
            mesh.positions.push_back(point(v));
        CityNavigation nav;
        for (const auto &indices : fixture.indices)
            mesh.buffers.push_back({"", indices});
        nav.buffers.resize(fixture.indices.size());
        for (std::size_t b = 0; b < nav.buffers.size(); ++b) {
            auto &buffer = nav.buffers[b];
            buffer.neighbors = fixture.lanes[b];
            buffer.roadFlags.assign(fixture.indices[b].size() / 3, 0);
            for (const auto &list : fixture.overlaps[b]) {
                buffer.overlaps.emplace_back();
                for (const auto &ref : list)
                    buffer.overlaps.back().push_back({ref[0], ref[1]});
            }
        }
        nav.materialBuffers = {0, 1, 2, 0, 0, 0, 0, 0};
        nav.cliffVertexKeys.assign(mesh.positions.size() * 2, 0);
        RetailHeightTerrain terrain(mesh, nav, point(fixture.translation));
        b2World world(worldBounds(), b2Vec2(0, 0), true);
        RetailHeightController controller(terrain, world);
        for (const auto &row : fixture.rows) {
            std::array<Point, 3> vertices;
            for (std::size_t k = 0; k < 9; ++k)
                vertices[k / 3][k % 3] = value(row.vertices[k]);
            select(controller, row.node ? &terrain.heightmapNode() : nullptr, {row.buffer, row.offset}, vertices);
            Point p = point(row.pointBefore), n = point(row.normalBefore);
            const auto before = terrain.visitWords();
            const float result = retailIntersectSegmentWithHeightMap(controller, point(row.start), point(row.end), p, n);
            const auto changed = changedWords(before, terrain.visitWords());
            const auto where = "original row " + std::to_string(rows);
            require(bits(result) == row.result, where + ": fraction");
            require(bits(p) == row.point, where + ": point");
            require(bits(n) == row.normal, where + ": normal");
            require(terrain.generation() == row.generation, where + ": s_currentUsed");
            require(changed == row.changed, where + ": lane-7 visitation words");
            const auto &state = controller.state(0);
            require(state.triangle.buffer == row.buffer && state.triangle.indexOffset == row.offset &&
                        state.vertices == vertices,
                    where + ": PhysicInfo[0] is only copied");
            ++rows;
            hits += row.result != 0x3f800000u;
            walks += row.changed.size() > 1;
        }
    }
    require(rows >= 1000 && hits >= 100 && walks >= 300, "Original row coverage");
    std::cout << "Original IntersectSegmentWithHeightMap rows " << rows << " (hits " << hits
              << ", multi-triangle walks " << walks << ") matched.\n";
}

// ---------------------------------------------------------------- s_currentUsed u16 wrap
// 0x31da29 `ldrh; adds #4; strh`: after 16384 queries s_currentUsed is 0 again, and the entry mark
// (word & 3) | s_currentUsed then keeps only the class bits.
void generationWrap() {
    const auto &fixture = originalFixtures.front();
    CityMesh mesh;
    for (const auto &v : fixture.vertices)
        mesh.positions.push_back(point(v));
    CityNavigation nav;
    for (const auto &indices : fixture.indices)
        mesh.buffers.push_back({"", indices});
    nav.buffers.resize(fixture.indices.size());
    for (std::size_t b = 0; b < nav.buffers.size(); ++b) {
        nav.buffers[b].neighbors = fixture.lanes[b];
        nav.buffers[b].roadFlags.assign(fixture.indices[b].size() / 3, 0);
        for (const auto &list : fixture.overlaps[b]) {
            nav.buffers[b].overlaps.emplace_back();
            for (const auto &ref : list)
                nav.buffers[b].overlaps.back().push_back({ref[0], ref[1]});
        }
    }
    nav.materialBuffers = {0, 1, 2, 0, 0, 0, 0, 0};
    nav.cliffVertexKeys.assign(mesh.positions.size() * 2, 0);
    RetailHeightTerrain terrain(mesh, nav, point(fixture.translation));
    b2World world(worldBounds(), b2Vec2(0, 0), true);
    RetailHeightController controller(terrain, world);
    const auto &row = fixture.rows.front();
    std::array<Point, 3> vertices;
    for (std::size_t k = 0; k < 9; ++k)
        vertices[k / 3][k % 3] = value(row.vertices[k]);
    select(controller, &terrain.heightmapNode(), {row.buffer, row.offset}, vertices);
    // A vertical segment tests no triangle: it only marks the slot's triangle and returns 1.
    const Point top{vertices[0][0], vertices[0][1], 1000.f}, bottom{vertices[0][0], vertices[0][1], -1000.f};
    const auto word = [&] { return terrain.visitWords()[row.buffer][row.offset / 3]; };
    const std::uint16_t start = terrain.generation();
    for (std::uint32_t i = 1; i <= 0x4000; ++i) {
        Point p{}, n{};
        require(retailIntersectSegmentWithHeightMap(controller, top, bottom, p, n) == 1.f, "wrap: vertical miss");
        require(terrain.generation() == std::uint16_t(start + 4 * i), "wrap: s_currentUsed += 4 as u16");
        require((word() & 0xfffc) == terrain.generation(), "wrap: lane-7 entry mark");
    }
    require(terrain.generation() == start && (word() & 0xfffc) == start,
            "wrap: 16384 queries return s_currentUsed to its start");
    std::cout << "s_currentUsed u16 wrap: ok\n";
}

// ---------------------------------------------------------------- leaves
void leaves() {
    // A parallel line keeps `out`; an off-plane point outside the triangle still writes it.
    const std::array<Point, 3> t{Point{0, 0, 0}, Point{100, 0, 0}, Point{0, 100, 0}};
    Point out{7, 7, 7};
    require(!retailTriangleIntersectionWithLimitedLine(t, {10, 10, 5}, {50, 10, 5}, out) && out == Point{7, 7, 7},
            "A parallel segment leaves out");
    require(!retailTriangleIntersectionWithLimitedLine(t, {90, 90, 5}, {90, 90, -5}, out) &&
                out == Point{90, 90, 0},
            "The plane point outside the triangle is still written");
    require(!retailTriangleIntersectionWithLimitedLine(t, {10, 10, 50}, {10, 10, 5}, out) && out[0] == 10.f &&
                out[1] == 10.f && std::fabs(out[2]) < 1e-4f,
            "The plane point beyond the segment is still written");
    require(retailTriangleIntersectionWithLimitedLine(t, {10, 10, 50}, {10, 10, -5}, out) && out == Point{10, 10, 0},
            "A crossing segment hits");
}

// ---------------------------------------------------------------- LevelObject rays
struct Object {
    Point position;
    std::int32_t category;
    RetailHeightController *attributes;
    RetailPhysicsOwnerState identity{};
    const Object *driver = nullptr;
};
struct Host final : RetailRaycastHost {
    b2World &physics;
    std::vector<Object *> objects;
    const Object *playerObject = nullptr, *vehicleOfPlayer = nullptr, *target = nullptr;
    std::size_t positionReads = 0;
    explicit Host(b2World &w) : physics(w) {}
    static const Object &of(RetailRayObject o) {
        if (!o)
            throw std::logic_error("NULL LevelObject");
        return *static_cast<const Object *>(o);
    }
    b2World &world() override { return physics; }
    Point position(RetailRayObject o) override {
        ++positionReads;
        return of(o).position;
    }
    std::int32_t category(RetailRayObject o) override { return of(o).category; }
    RetailHeightController &physicAttributes(RetailRayObject o) override { return *of(o).attributes; }
    const RetailPhysicsOwnerState *ownerIdentity(RetailRayObject o) override { return &of(o).identity; }
    RetailRayObject ownerObject(const RetailPhysicsOwnerState &state) override {
        for (auto *object : objects)
            if (&object->identity == &state)
                return object;
        throw std::logic_error("unknown owner");
    }
    RetailRayObject vehicleDriver(RetailRayObject o) override { return of(o).driver; }
    RetailRayObject player() override { return playerObject; }
    RetailRayObject playerVehicle() override {
        if (!playerObject)
            throw std::logic_error("PlayerTest::getVehicle 0x301231 through the NULL Player");
        return vehicleOfPlayer;
    }
    RetailRayObject lockTarget() override { return target; }
};

struct Body {
    RetailPhysicsBodyData data{};
    b2Body *body = nullptr;
};
// A static box (metres) with PhysicsBodyData; heights [lower, upper] cm, optional node box.
b2Shape *box(b2World &world, Body &b, float x, float y, float hx, float hy, const RetailPhysicsOwnerState *owner,
             float lower, float upper, std::optional<RetailPhysicsZBounds> node = std::nullopt, bool sensor = false,
             std::uint16_t category = 1, std::uint16_t mask = 0xffff, std::int16_t group = 0, bool noData = false) {
    b.data.owner = const_cast<RetailPhysicsOwnerState *>(owner);
    b.data.nodeBounds = node;
    b.data.heightsCm = {lower, upper, 0, 0};
    b2BodyDef def;
    def.position.Set(x, y);
    def.userData = noData ? nullptr : &b.data;
    b.body = world.CreateBody(&def);
    b2PolygonDef shape;
    shape.SetAsBox(hx, hy);
    shape.isSensor = sensor;
    shape.filter.categoryBits = category;
    shape.filter.maskBits = mask;
    shape.filter.groupIndex = group;
    return b.body->CreateShape(&shape);
}

struct Terrain {
    CityMesh mesh;
    CityNavigation nav;
    // Two triangles spanning +-1000 m at z = 0 (cm).
    Terrain() {
        mesh.positions = {{-100000, -100000, 0}, {100000, -100000, 0}, {-100000, 100000, 0}, {100000, 100000, 0}};
        mesh.buffers.push_back({"", {0, 1, 2, 1, 3, 2}});
        nav.buffers.resize(1);
        auto &b = nav.buffers[0];
        b.roadFlags.assign(2, 0);
        b.overlaps.resize(2);
        for (std::size_t e = 0; e < 8; ++e)
            b.neighbors[e].assign(2, e < 6 ? UINT16_MAX : 0);
        b.neighbors[1][0] = 3; // triangle 0 edge 1 (1 -> 2) borders triangle 1
        b.neighbors[4][0] = 0;
        b.neighbors[2][1] = 0; // triangle 1 edge 2 (2 -> 1)
        b.neighbors[5][1] = 0;
        nav.cliffVertexKeys.assign(8, 0);
    }
};

void levelObjects() {
    Terrain t;
    RetailHeightTerrain terrain(t.mesh, t.nav);
    b2World world(worldBounds(), b2Vec2(0, 0), true);
    RetailHeightController selfPhysics(terrain, world), otherPhysics(terrain, world);
    const auto seat = [&](RetailHeightController &c, const Point &p) {
        const bool upper = p[0] + p[1] > 0;
        const auto &m = t.mesh.positions;
        select(c, &terrain.heightmapNode(), {0, std::uint16_t(upper ? 3 : 0)},
               upper ? std::array<Point, 3>{m[1], m[3], m[2]} : std::array<Point, 3>{m[0], m[1], m[2]});
    };
    Object self{{0, 0, 0}, 5, &selfPhysics}, other{{400, 0, 0}, 5, &otherPhysics}, wallOwner{{0, 0, 0}, 4, nullptr},
        driver{{0, 0, 0}, 5, nullptr};
    Host host(world);
    host.objects = {&self, &other, &wallOwner, &driver};
    seat(selfPhysics, self.position);
    seat(otherPhysics, other.position);
    Point p{1, 2, 3};

    // Clear line of sight over the ground.
    require(retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "Clear sight");
    // A heightless body with equal heights (a wall) at x = 2 m blocks; point on the segment.
    Body wall;
    box(world, wall, 2, 0, 0.1f, 1, &wallOwner.identity, 0, 0);
    p = {1, 2, 3};
    require(!retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "A wall blocks sight");
    require(std::fabs(p[0] - 190.f) < 0.01f && p[1] == 0.f && p[2] == 75.f, "The blocked point is on the segment");
    world.DestroyBody(wall.body);

    // A low heightless body (0..50 cm): a pedestrian's eye (+75) passes, a Vehicle's sight does not.
    Body low;
    box(world, low, 2, 0, 0.1f, 1, &wallOwner.identity, 0, 50);
    require(retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "A pedestrian sees over a low body");
    self.category = 3;
    require(!retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "A Vehicle's sight is blocked by it");
    self.category = 5;
    world.DestroyBody(low.body);
    // The eye is exactly +75: a 0..74.9 body is seen over, a 0..75 body blocks (75 lies in [lower, upper]).
    Body below, at;
    box(world, below, 2, 0, 0.1f, 1, &wallOwner.identity, 0, 74.9f);
    require(retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "The +75 eye passes over 74.9 cm");
    world.DestroyBody(below.body);
    box(world, at, 2, 0, 0.1f, 1, &wallOwner.identity, 0, 75);
    require(!retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "A body reaching 75 cm blocks the eye");
    world.DestroyBody(at.body);

    // Sensors, both objects' own bodies, the other Vehicle's driver, and foreign collision groups with
    // no category bits are skipped.
    Body sensor, own, theirs, driven, grouped;
    box(world, sensor, 1.5f, 0, 0.1f, 1, &wallOwner.identity, 0, 0, std::nullopt, true);
    box(world, own, 0.5f, 0, 0.1f, 1, &self.identity, 0, 0);
    box(world, theirs, 3.5f, 0, 0.1f, 1, &other.identity, 0, 0);
    box(world, grouped, 2.5f, 0, 0.1f, 1, &wallOwner.identity, 0, 0, std::nullopt, false, 0, 0xffff, 7);
    require(retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "Skipped bodies do not block sight");
    box(world, driven, 3, 0, 0.1f, 1, &driver.identity, 0, 0);
    require(!retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "A driver's body blocks a pedestrian");
    other.category = 3;
    other.driver = &driver;
    require(retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "The other Vehicle's driver is skipped");
    other.category = 5;
    other.driver = nullptr;
    // Same group, no category bits, no mask: still filtered; same group with a mask: blocks.
    Body sameGroupNoMask, sameGroup;
    const auto group = std::int16_t(selfPhysics.groupIndex());
    box(world, sameGroupNoMask, 1, 0, 0.1f, 1, &wallOwner.identity, 0, 0, std::nullopt, false, 0, 0, group);
    world.DestroyBody(driven.body);
    require(retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "No mask filters");
    box(world, sameGroup, 1, 0, 0.1f, 1, &wallOwner.identity, 0, 0, std::nullopt, false, 0, 1, group);
    require(!retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "Own group with a mask blocks");
    for (auto *b : {&sensor, &own, &theirs, &grouped, &sameGroupNoMask, &sameGroup})
        world.DestroyBody(b->body);

    // The terrain: from above (+75) to below the ground, the height map hit is the point.
    other.position = {400, 0, -300};
    p = {1, 2, 3};
    require(!retailLevelObjectCanSeeLevelObject(host, &self, &other, p), "The ground blocks sight");
    require(std::fabs(p[0] - 100.f) < 0.01f && std::fabs(p[2]) < 0.01f, "The ground point (both ends +75)");
    other.position = {400, 0, 0};

    // CastRay. The Player casts along +x; a heightless body and a farther node body.
    host.playerObject = &self;
    Object hitA{{0, 0, 0}, 4, nullptr}, hitB{{0, 0, 0}, 3, nullptr};
    host.objects.push_back(&hitA);
    host.objects.push_back(&hitB);
    Body a, b, mine;
    box(world, mine, 0.2f, 0, 0.1f, 1, &self.identity, 0, 0);
    box(world, b, 3, 0, 0.1f, 1, &hitB.identity, 0, 0, RetailPhysicsZBounds{-50, 500});
    Point n{9, 9, 9};
    RetailRayObject object = &other;
    require(!retailLevelObjectCastRay(host, &self, {0, 0, 100}, {400, 0, 0}, p, n, object, false),
            "The node body hits");
    require(object == &hitB && std::fabs(p[0] - 290.f) < 0.01f && p[2] == 100.f && n == Point{-1, 0, 0},
            "The node body's point, normal and owner");
    box(world, a, 2, 0, 0.1f, 1, &hitA.identity, 0, 0);
    require(!retailLevelObjectCastRay(host, &self, {0, 0, 100}, {400, 0, 0}, p, n, object, false) &&
                object == &hitA && std::fabs(p[0] - 190.f) < 0.01f,
            "The nearest hit wins");
    // Above the node box (z 600): only the heightless body (equal heights) remains.
    world.DestroyBody(a.body);
    require(retailLevelObjectCastRay(host, &self, {0, 0, 600}, {400, 0, 0}, p, n, object, false) && object == nullptr,
            "Above the node box nothing hits");
    // OG-352: the detailed mesh path of a non-pedestrian node body. A snapshot node box has no scene
    // node to select a mesh from.
    require(throwsNaming([&] { retailLevelObjectCastRay(host, &self, {0, 0, 100}, {400, 0, 0}, p, n, object, true); },
                         "MeshCollision::isRayCollideMesh 0x319119"),
            "Detailed CastRay over a snapshot node throws naming the mesh collision");
    {
        // A live node: its mesh test replaces the node box test (z 600 lies above the box) and
        // receives line3d(start, start + direction).
        struct MeshNode final : RetailPhysicsNodeReads {
            const RetailPhysicsOwnerState &owner;
            bool accept = true;
            std::vector<std::pair<Point, Point>> lines;
            explicit MeshNode(const RetailPhysicsOwnerState &o) : owner(o) {}
            const RetailPhysicsOwnerState &ownerIdentity() const override { return owner; }
            RetailPhysicsZBounds transformedBoundingBoxCm() const override { return {-50, 500}; }
            bool castRayDetailedMesh(const Point &start, const Point &end) const override {
                const_cast<MeshNode *>(this)->lines.push_back({start, end});
                return accept;
            }
        };
        const auto live = std::make_shared<MeshNode>(hitB.identity);
        b.data.nodeBounds.reset();
        b.data.liveNode = live;
        require(!retailLevelObjectCastRay(host, &self, {0, 0, 600}, {400, 0, 0}, p, n, object, true) &&
                    object == &hitB && std::fabs(p[0] - 290.f) < 0.01f && live->lines.size() == 1 &&
                    live->lines[0].first == Point{0, 0, 600} && live->lines[0].second == Point{400, 0, 600},
                "A detailed mesh hit is accepted without the node box test");
        live->accept = false;
        require(retailLevelObjectCastRay(host, &self, {0, 0, 100}, {400, 0, 0}, p, n, object, true) &&
                    object == nullptr && live->lines.size() == 2,
                "A detailed mesh miss skips the body");
        // A node without a mesh binding (the default) throws naming the selection.
        struct BareNode final : RetailPhysicsNodeReads {
            const RetailPhysicsOwnerState &owner;
            explicit BareNode(const RetailPhysicsOwnerState &o) : owner(o) {}
            const RetailPhysicsOwnerState &ownerIdentity() const override { return owner; }
            RetailPhysicsZBounds transformedBoundingBoxCm() const override { return {-50, 500}; }
        };
        b.data.liveNode = std::make_shared<BareNode>(hitB.identity);
        require(throwsNaming([&] { retailLevelObjectCastRay(host, &self, {0, 0, 100}, {400, 0, 0}, p, n, object, true); },
                             "getType vt+0xd4"),
                "A node without a mesh binding throws in detailed CastRay");
        // The non-detailed path still uses the node box.
        require(!retailLevelObjectCastRay(host, &self, {0, 0, 100}, {400, 0, 0}, p, n, object, false) && object == &hitB,
                "The non-detailed path keeps the node box");
        b.data.liveNode.reset();
        b.data.nodeBounds = RetailPhysicsZBounds{-50, 500};
    }
    // The Lock target is exempt from the Player's group filter (and from the node box test).
    world.DestroyBody(b.body);
    Body lockBody;
    box(world, lockBody, 3, 0, 0.1f, 1, &hitB.identity, 0, 0, RetailPhysicsZBounds{-50, 50}, false, 0, 0xffff, 9);
    require(retailLevelObjectCastRay(host, &self, {0, 0, 100}, {400, 0, 0}, p, n, object, false),
            "The Player's group filter skips a foreign group");
    host.target = &hitB;
    require(!retailLevelObjectCastRay(host, &self, {0, 0, 100}, {400, 0, 0}, p, n, object, false) && object == &hitB,
            "The Lock target is hit regardless of its group and box");
    // An NPC caster has no group filter, but the node box applies (the Player's own body is not the
    // NPC's: it would hit first).
    host.target = nullptr;
    world.DestroyBody(mine.body);
    require(retailLevelObjectCastRay(host, &other, {0, 0, 100}, {400, 0, 0}, p, n, object, false),
            "An NPC above the node box misses");
    require(!retailLevelObjectCastRay(host, &other, {0, 0, 20}, {400, 0, 0}, p, n, object, false) && object == &hitB,
            "An NPC in the node box hits without a group filter");
    world.DestroyBody(lockBody.body);
    // Downward: the ground is the hit; object NULL, the height map normal. A vertical ray has no
    // plane through it (zero normal): the original walk never tests a triangle and misses.
    object = &other;
    require(!retailLevelObjectCastRay(host, &self, {0, 0, 100}, {200, 0, -200}, p, n, object, false) &&
                object == nullptr && p == Point{100, 0, 0} && n == Point{0, 0, 1},
            "A downward ray hits the ground");
    require(retailLevelObjectCastRay(host, &self, {0, 0, 100}, {0, 0, -200}, p, n, object, false) && object == nullptr,
            "A vertical ray misses the height map");
    // A hit on a body without PhysicsBodyData is the original's NULL read.
    Body bare;
    box(world, bare, 2, 0, 0.1f, 1, nullptr, 0, 0, std::nullopt, false, 1, 0xffff, 0, true);
    require(throwsNaming([&] { retailLevelObjectCastRay(host, &self, {0, 0, 100}, {400, 0, 0}, p, n, object, false); },
                         "without PhysicsBodyData"),
            "A data-less body hit throws");
    require(throwsNaming([&] { retailLevelObjectCanSeeLevelObject(host, &self, &other, p); }, "without PhysicsBodyData"),
            "A data-less body hit throws in sight");
    world.DestroyBody(bare.body);
    // Without a Player, a non-Player caster's getVehicle reads through NULL.
    host.playerObject = nullptr;
    require(throwsNaming([&] { retailLevelObjectCastRay(host, &other, {0, 0, 100}, {400, 0, 0}, p, n, object, false); },
                         "NULL Player"),
            "CastRay without a Player throws");
    std::cout << "LevelObject canSeeLevelObject / CastRay rays passed.\n";
}

// ---------------------------------------------------------------- the retail height map
template <class T> void array(std::ostream &o, const T &values) {
    o << '[';
    bool first = true;
    for (const auto &v : values) {
        if (!first)
            o << ',';
        first = false;
        o << +v;
    }
    o << ']';
}
void retail(const std::filesystem::path &path, bool dump) {
    ResourceFileSystem files(path);
    const auto city = loadCityAssets(files);
    CityAnimationLibraries libraries(files);
    auto opening = loadCityOpening(files, city, RetailLanguage::english, libraries);
    RetailHeightSceneBinding scene(std::move(opening.heightMap));
    const auto &node = scene.globalHeightmap();
    RetailHeightTerrain terrain(node, opening.navigation);
    b2World world(worldBounds(), b2Vec2(0, 0), true);
    RetailHeightController controller(terrain, world);
    const auto &mesh = *node.mesh;
    const auto &T = node.absoluteTranslationCm;
    if (dump) {
        std::cout << "retail-data {\"translation\":";
        array(std::cout, bits(T));
        std::cout << ",\"vertices\":[";
        for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
            if (i)
                std::cout << ',';
            array(std::cout, bits(mesh.positions[i]));
        }
        std::cout << "],\"indices\":[";
        for (std::size_t b = 0; b < mesh.buffers.size(); ++b) {
            if (b)
                std::cout << ',';
            array(std::cout, mesh.buffers[b].indices);
        }
        std::cout << "],\"lanes\":[";
        for (std::size_t b = 0; b < opening.navigation.buffers.size(); ++b) {
            std::cout << (b ? ",[" : "[");
            for (std::size_t e = 0; e < 8; ++e) {
                if (e)
                    std::cout << ',';
                array(std::cout, opening.navigation.buffers[b].neighbors[e]);
            }
            std::cout << ']';
        }
        std::cout << "],\"overlaps\":[";
        for (std::size_t b = 0; b < opening.navigation.buffers.size(); ++b) {
            std::cout << (b ? ",[" : "[");
            const auto &lists = opening.navigation.buffers[b].overlaps;
            for (std::size_t t = 0; t < lists.size(); ++t) {
                std::cout << (t ? ",[" : "[");
                for (std::size_t k = 0; k < lists[t].size(); ++k)
                    std::cout << (k ? "," : "") << '[' << lists[t][k].buffer << ',' << lists[t][k].indexOffset << ']';
                std::cout << ']';
            }
            std::cout << ']';
        }
        std::cout << "]}\n";
    }
    // Deterministic segments from above each sampled triangle's centroid.
    std::uint32_t seed = 271;
    const auto next = [&] {
        seed = seed * 1103515245u + 12345u;
        return float((seed >> 8) & 0xffff) / 65535.f;
    };
    std::size_t rows = 0, hits = 0;
    for (std::size_t b = 0; b < mesh.buffers.size(); ++b) {
        const auto &indices = mesh.buffers[b].indices;
        if (b >= opening.navigation.buffers.size())
            continue;
        for (std::size_t off = 0; off + 2 < indices.size(); off += 3 * 31) {
            std::array<Point, 3> v;
            for (std::size_t k = 0; k < 3; ++k)
                for (std::size_t c = 0; c < 3; ++c)
                    v[k][c] = mesh.positions[indices[off + k]][c] + T[c];
            Point start;
            for (std::size_t c = 0; c < 3; ++c)
                start[c] = (v[2][c] + (v[0][c] + v[1][c])) * (1.f / 3.f);
            start[2] += 50.f + 400.f * next();
            const Point end{start[0] + (next() - 0.5f) * 6000.f, start[1] + (next() - 0.5f) * 6000.f,
                            start[2] - 800.f * next()};
            select(controller, &node, {std::uint16_t(b), std::uint16_t(off)}, v);
            Point p{0, 0, 0}, n{0, 0, 0};
            const Point p0 = p, n0 = n;
            const auto before = terrain.visitWords();
            const float result = retailIntersectSegmentWithHeightMap(controller, start, end, p, n);
            const auto changed = changedWords(before, terrain.visitWords());
            ++rows;
            hits += result != 1.f;
            if (result != 1.f)
                require(result >= 0.f && result <= 1.f && std::fabs(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] - 1.f) < 1e-4f,
                        "Retail hit fraction and unit normal");
            if (dump) {
                std::cout << "retail {\"slot\":[" << b << ',' << off << ",1,";
                std::array<std::uint32_t, 9> vb;
                for (std::size_t k = 0; k < 9; ++k)
                    vb[k] = bits(v[k / 3][k % 3]);
                array(std::cout, vb);
                std::cout << "],\"start\":";
                array(std::cout, bits(start));
                std::cout << ",\"end\":";
                array(std::cout, bits(end));
                std::cout << ",\"point\":";
                array(std::cout, bits(p0));
                std::cout << ",\"normal\":";
                array(std::cout, bits(n0));
                std::cout << ",\"result\":" << bits(result) << ",\"pointAfter\":";
                array(std::cout, bits(p));
                std::cout << ",\"normalAfter\":";
                array(std::cout, bits(n));
                std::cout << ",\"generation\":" << terrain.generation() << ",\"changed\":[";
                for (std::size_t k = 0; k < changed.size(); ++k) {
                    std::cout << (k ? "," : "");
                    array(std::cout, changed[k]);
                }
                std::cout << "]}\n";
            }
        }
    }
    std::cout << "Retail height-map segments " << rows << ", hits " << hits << ".\n";
    require(rows > 100 && hits > 0, "Retail height-map segment coverage");
}
} // namespace

int wmain(int argc, wchar_t **argv) {
    try {
        std::vector<std::wstring> args(argv + 1, argv + argc);
        const bool dump = !args.empty() && args.back() == L"--oracle-dump";
        if (!dump) {
            leaves();
            original();
            generationWrap();
            levelObjects();
        }
        if (args.size() >= 2 && args[0] == L"--assets")
            retail(args[1], dump);
        if (!dump)
            std::cout << "OG-271 raycast tests passed.\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
