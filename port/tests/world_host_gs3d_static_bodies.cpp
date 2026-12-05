// OG-279: GS3DStuff::CreateStaticBodies 0x2ddf79's CollisionBodyDef definitions (RetailGs3dCollisionBodies,
// world_host_gs3d.h) and GS3DStuff::updateVisibility 0x2dd7e1's CreateBody / CreateShape / DestroyBody of
// them through the K23 visibility host.
//
//   plane     the Plane branch against original execution (tests/world_host_gs3d_static_bodies_original.inc,
//             port/build/reviews/OG-279/og279_oracle.py: the retail ARM code under unicorn)
//   owner     definitions in call order (Plane / Jump interleaved per CollisionBodyDef), the shared ID,
//             create / destroy over a b2World, and the explicit stops
//   host      RetailWorldVisibilityHost routes destroyCollisionBodies / createCollisionBodies to the owner,
//             and RetailVisibilityPass drives them in the original's order
//   --assets  the retail city: every marker's definition, every CollisionBodyDef created and destroyed
//             (OG-279b: the transform-history model determines every marker's matrices and box)

#include "world_host_gs3d.h"
#include "world_host_visibility.h"

#include "city_assets.h"
#include "filesystem.h"
#include "retail_character.h"
#include "retail_jump_surface.h"
#include "retail_visibility.h"
#include "retail_weapon_effects.h"
#include "retail_world_load.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
std::uint32_t bits(float value) {
    std::uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}
float floatOf(std::uint32_t value) {
    float out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}
std::string joined(const std::vector<std::string> &log) {
    std::string out;
    for (const auto &line : log)
        out += line + "; ";
    return out;
}
template <class F> std::string stopOf(F &&body) {
    try {
        body();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}

struct PlaneRow {
    const char *name;
    std::uint32_t vertices[12];
    std::uint16_t indices[6];
    std::uint32_t current[16];
    std::uint32_t box[6];
    std::uint32_t body[11];  // b2BodyDef
    std::uint32_t poly[25];  // b2PolygonDef
    std::uint32_t meta[6];   // metadata words 0..5
    std::uint8_t flags[2];   // metadata bytes 24 / 25
    int idBefore, idAfter;
};
const PlaneRow planeRows[] = {
#include "world_host_gs3d_static_bodies_original.inc"
};

RetailStaticPlaneSource planeSource(const PlaneRow &row) {
    RetailStaticPlaneSource source;
    source.identity = row.name;
    for (std::size_t k = 0; k < 4; ++k)
        for (std::size_t c = 0; c < 3; ++c)
            source.verticesCm[k][c] = floatOf(row.vertices[k * 3 + c]);
    source.indices345 = {row.indices[3], row.indices[4], row.indices[5]};
    for (std::size_t i = 0; i < 16; ++i)
        source.currentAbsolute[i] = floatOf(row.current[i]);
    for (std::size_t c = 0; c < 3; ++c) {
        source.placementBox[0][c] = floatOf(row.box[c]);
        source.placementBox[1][c] = floatOf(row.box[3 + c]);
    }
    return source;
}

// The b2BodyDef / b2PolygonDef / metadata words the original wrote, field by field.
void comparePlane(const PlaneRow &row, const RetailJumpSurfaceDefinition &d) {
    const std::string at = std::string("Plane oracle row ") + row.name + ": ";
    const auto &b = d.body;
    require(row.body[0] == 0 && row.body[1] == 0 && row.body[2] == 0 && row.body[3] == 0 && b.massData.mass == 0.f &&
                b.massData.I == 0.f && b.massData.center.x == 0.f && b.massData.center.y == 0.f,
            at + "massData");
    require(b.userData == &d.metadata, at + "userData is the definition's metadata");
    require(bits(b.position.x) == row.body[5] && bits(b.position.y) == row.body[6], at + "position");
    require(bits(b.angle) == row.body[7], at + "angle");
    require(bits(b.linearDamping) == row.body[8] && bits(b.angularDamping) == row.body[9], at + "damping");
    require(b.allowSleep == ((row.body[10] & 0xff) != 0) && b.isSleeping == (((row.body[10] >> 8) & 0xff) != 0) &&
                b.fixedRotation == (((row.body[10] >> 16) & 0xff) != 0) && b.isBullet == ((row.body[10] >> 24) != 0),
            at + "allowSleep / isSleeping / fixedRotation / isBullet");
    const auto &p = d.polygon;
    require(row.poly[1] == 1 && p.type == e_polygonShape, at + "polygon type");
    require(row.poly[2] == 0 && p.userData == nullptr, at + "shape userData");
    require(bits(p.friction) == row.poly[3] && bits(p.restitution) == row.poly[4] && bits(p.density) == row.poly[5],
            at + "friction / restitution / density");
    require(p.isSensor == ((row.poly[6] & 0xff) != 0), at + "isSensor");
    require(p.filter.categoryBits == (row.poly[6] >> 16) && p.filter.maskBits == (row.poly[7] & 0xffff) &&
                static_cast<std::uint16_t>(p.filter.groupIndex) == (row.poly[7] >> 16),
            at + "filter");
    require(static_cast<std::uint32_t>(p.vertexCount) == row.poly[24], at + "vertexCount");
    for (std::size_t k = 0; k < 4; ++k)
        require(bits(p.vertices[k].x) == row.poly[8 + 2 * k] && bits(p.vertices[k].y) == row.poly[9 + 2 * k],
                at + "vertex " + std::to_string(k));
    const auto &m = d.metadata;
    require(row.meta[0] == 0 && m.owner == nullptr && row.meta[1] == 0 && !m.nodeBounds && !m.liveOwner && !m.liveNode,
            at + "metadata owner / node NULL");
    for (std::size_t k = 0; k < 4; ++k)
        require(bits(m.heightsCm[k]) == row.meta[2 + k], at + "metadata height " + std::to_string(k));
    require(m.jumpSurface == (row.flags[0] != 0) && m.opaqueJumpFlag == row.flags[1], at + "metadata bytes 24 / 25");
}

void plane() {
    for (const auto &row : planeRows) {
        require(row.idBefore == row.idAfter, std::string("the Plane branch consumes no ID: ") + row.name);
        comparePlane(row, *retailStaticPlaneDefinition(planeSource(row)));
    }
    std::cout << "plane: " << std::size(planeRows) << " original Plane rows match\n";
}

// ------------------------------------------------------------------ synthetic CollisionBodyDefs
CityMesh quad(const std::string &name, std::vector<std::array<float, 3>> positions, std::vector<std::uint16_t> indices) {
    CityMesh mesh;
    mesh.name = name;
    mesh.positions = std::move(positions);
    mesh.buffers.push_back({"m", std::move(indices)});
    return mesh;
}
RetailSceneMatrix translated(float x, float y, float z) {
    auto m = retailSceneIdentity;
    m[12] = x;
    m[13] = y;
    m[14] = z;
    return m;
}

struct Synthetic {
    CityMesh plane = quad("Plane-mesh", {{-100, -50, 0}, {100, -50, 0}, {-100, 50, 0}, {100, 50, 0}}, {0, 1, 2, 1, 3, 2});
    CityMesh plane2 = quad("Plane02", {{0, 0, 0}, {300, 0, 0}, {300, 300, 0}, {0, 300, 0}}, {0, 1, 2, 2, 3, 0});
    CityMesh jump = quad("Jump-mesh", {{-20, 0, 0}, {530, 0, 0}, {530, 600, 300}, {-20, 600, 300}}, {0, 1, 2, 2, 3, 0});
    RetailVisibilityWorld world;
    Synthetic() {
        world.collisionOwners = 2;
        RetailVisibilityWorld::StaticBodyMarker a;
        a.collision = 1;
        a.uid = plane.name;
        a.mesh = &plane;
        a.current = translated(1000, -2000, 5);
        a.placementBox = {{{-100, -50, -7.5f}, {100, 50, 12.25f}}};
        RetailVisibilityWorld::StaticBodyMarker j;
        j.collision = 1;
        j.jump = true;
        j.uid = jump.name;
        j.mesh = &jump;
        j.current = translated(500, 600, 0);
        j.placement = translated(500, 600, 10);
        RetailVisibilityWorld::StaticBodyMarker c;
        c.collision = 0;
        c.uid = plane2.name;
        c.mesh = &plane2;
        c.current = translated(-3000, 4000, 0);
        c.placementBox = {{{0, 0, 1}, {300, 300, 2}}};
        world.staticBodies = {a, j, c};
    }
};

void owner() {
    Synthetic s;
    RetailPhysicAttributesWorld physics;
    auto &world = physics.world();
    RetailJumpSurfaceSequence id(255);
    RetailGs3dCollisionBodies bodies(s.world, id, world);
    require(bodies.size() == 2 && bodies.definitions(0) == 1 && bodies.definitions(1) == 2,
            "two CollisionBodyDefs: {Plane02} and {Plane, Jump}");
    require(id.nextID() == 0, "the one Jump marker consumed ID 255 (uint8 wrap to 0)");
    const auto &p = bodies.definition(1, 0);
    const auto &j = bodies.definition(1, 1);
    require(!p.metadata.jumpSurface && p.metadata.heightsCm[0] == -7.5f && p.metadata.heightsCm[1] == 12.25f,
            "bodyDefinitions[0] of CollisionBodyDef 1 is the Plane (call order)");
    require(p.body.position.x == 10.f && p.body.position.y == -20.f, "Plane body at getAbsolutePosition / 100");
    require(p.polygon.vertices[2].x == 1.f && p.polygon.vertices[2].y == 0.5f && p.polygon.vertices[3].x == -1.f,
            "indices {1, 3, 2} at [3..5] swap the last two vertices");
    require(j.metadata.jumpSurface && j.metadata.opaqueJumpFlag == 255 && j.body.position.x == 5.f,
            "bodyDefinitions[1] is the Jump with ID 255");
    // updateVisibility 0x2ddd0e..: CreateBody + CreateShape per definition, in definition order.
    const auto before = world.GetBodyCount();
    bodies.create(1);
    require(world.GetBodyCount() == before + 2 && bodies.bodies(1).size() == 2, "two bodies created");
    for (std::size_t i = 0; i < 2; ++i) {
        auto *body = bodies.bodies(1)[i];
        const auto &def = bodies.definition(1, i);
        require(body->GetUserData() == &def.metadata, "the body's userData is the definition's metadata");
        require(body->IsStatic() && body->GetMass() == 0.f, "no SetMassFromShapes: a static body");
        require(body->GetPosition().x == def.body.position.x && body->GetPosition().y == def.body.position.y &&
                    body->GetAngle() == def.body.angle,
                "body at its definition");
        auto *shape = body->GetShapeList();
        require(shape && !shape->GetNext() && shape->GetType() == e_polygonShape &&
                    static_cast<b2PolygonShape *>(shape)->GetVertexCount() == 4 &&
                    shape->GetFriction() == def.polygon.friction,
                "one polygon shape from polygonDefinitions[i]");
    }
    require(world.GetBodyList() == bodies.bodies(1)[1], "Box2D prepends: the Jump body (created last) heads the list");
    require(!stopOf([&] { bodies.create(1); }).empty(), "a create while the bodies are live is rejected");
    bodies.create(0);
    require(world.GetBodyCount() == before + 3, "CollisionBodyDef 0 created");
    // 0x2dda52..: DestroyBody of every body, bodies.used = 0.
    bodies.destroy(1);
    require(world.GetBodyCount() == before + 1 && bodies.bodies(1).empty(), "CollisionBodyDef 1 destroyed");
    bodies.destroy(1);
    require(world.GetBodyCount() == before + 1, "destroying an empty bodies array changes nothing");
    bodies.create(1);
    require(world.GetBodyCount() == before + 3 && id.nextID() == 0, "re-created from the same definitions, no new ID");
    require(stopOf([&] { bodies.create(2); }).find("CollisionBodyDef 2") != std::string::npos &&
                !stopOf([&] { bodies.destroy(-1); }).empty(),
            "a collision index outside the city is rejected");

    // Explicit stops.
    Synthetic far;
    far.world.staticBodies[2].current = translated(300000, 0, 0); // 3000 m: outside the [-2000, 2000] world
    RetailJumpSurfaceSequence id2;
    RetailGs3dCollisionBodies outside(far.world, id2, world);
    const auto count = world.GetBodyCount();
    require(stopOf([&] { outside.create(0); }).find("outside the world's proxy range") != std::string::npos &&
                world.GetBodyCount() == count,
            "an out-of-range polygon throws before any body is created");
    Synthetic stale;
    stale.world.staticBodies[1].freshPlacement = false; // the Jump of CollisionBodyDef 1
    RetailJumpSurfaceSequence id3(7);
    RetailGs3dCollisionBodies staleBodies(stale.world, id3, world);
    const auto staleCount = world.GetBodyCount();
    require(id3.nextID() == 8 && staleBodies.fresh(1, 0) && !staleBodies.fresh(1, 1),
            "a stale Jump marker still consumes its ID in order");
    require(stopOf([&] { staleBodies.create(1); }).find("construction-time") != std::string::npos &&
                world.GetBodyCount() == staleCount && staleBodies.bodies(1).empty(),
            "a CollisionBodyDef with a stale transform node is a strict stop before any body");
    require(!stopOf([&] { staleBodies.definition(1, 1); }).empty(), "its definition is not exposed");
    staleBodies.create(0);
    require(world.GetBodyCount() == staleCount + 1, "the other CollisionBodyDef is unaffected");
    staleBodies.destroy(0);
    // OG-330: b2BroadPhase::CreateProxy 0x3f1941 has no capacity check; past b2_maxProxies it would index the
    // pool with b2_nullProxy. CollisionBodyDef 1 needs two proxies.
    {
        RetailPhysicAttributesWorld full;
        auto &fullWorld = full.world();
        b2PolygonDef filler;
        filler.SetAsBox(0.5f, 0.5f);
        while (fullWorld.GetProxyCount() < b2_maxProxies - 1) {
            b2BodyDef at;
            at.position.Set(static_cast<float>(fullWorld.GetProxyCount() % 64) * 2.f,
                            static_cast<float>(fullWorld.GetProxyCount() / 64) * 2.f);
            const auto proxies = fullWorld.GetProxyCount();
            fullWorld.CreateBody(&at)->CreateShape(&filler);
            require(fullWorld.GetProxyCount() == proxies + 1, "each filler shape takes one proxy");
        }
        RetailJumpSurfaceSequence id5;
        RetailGs3dCollisionBodies capped(s.world, id5, fullWorld);
        const auto bodiesBefore = fullWorld.GetBodyCount();
        require(stopOf([&] { capped.create(1); }).find("b2_maxProxies (1024)") != std::string::npos &&
                    fullWorld.GetBodyCount() == bodiesBefore && capped.bodies(1).empty() &&
                    fullWorld.GetProxyCount() == b2_maxProxies - 1,
                "1,023 live proxies + 2 is a strict stop before any body");
        capped.create(0);
        require(fullWorld.GetProxyCount() == b2_maxProxies && capped.bodies(0).size() == 1,
                "1,023 + 1 fills the pool exactly (allowed)");
        capped.destroy(0);
        fullWorld.DestroyBody(fullWorld.GetBodyList());
        require(fullWorld.GetProxyCount() == b2_maxProxies - 2, "two proxies free");
        capped.create(1);
        require(fullWorld.GetProxyCount() == b2_maxProxies && capped.bodies(1).size() == 2,
                "1,022 + 2 fills the pool exactly (allowed)");
    }
    Synthetic shortIndices;
    shortIndices.plane2.buffers[0].indices = {0, 1, 2};
    require(stopOf([&] { RetailGs3dCollisionBodies x(shortIndices.world, id2, world); }).find("getIndices()[3..5]") !=
                std::string::npos,
            "a Plane index buffer shorter than six is a strict stop");
    // OG-279b: getMeshBuffer(0) of a multi-buffer marker: the vertex count and getPosition are the SMesh's
    // shared stream (CColladaMeshBuffer 0x2a1679 / 0x2a1785), getIndices buffer 0's own (0x2a1795).
    Synthetic twoBuffers;
    twoBuffers.plane2.buffers.push_back({"n", {3, 2, 1, 0, 1, 3}});
    RetailJumpSurfaceSequence id4;
    RetailGs3dCollisionBodies twoBodies(twoBuffers.world, id4, world);
    const auto &single = bodies.definition(0, 0).polygon;
    const auto &multi = twoBodies.definition(0, 0).polygon;
    bool samePolygon = single.vertexCount == multi.vertexCount;
    for (int k = 0; samePolygon && k < single.vertexCount; ++k)
        samePolygon = single.vertices[k].x == multi.vertices[k].x && single.vertices[k].y == multi.vertices[k].y;
    require(samePolygon, "a second mesh buffer does not change the Plane built from buffer 0");
    Synthetic noBuffer;
    noBuffer.plane2.buffers.clear();
    require(stopOf([&] { RetailGs3dCollisionBodies x(noBuffer.world, id2, world); }).find("mesh buffer 0") !=
                std::string::npos,
            "a marker without mesh buffer 0 is a strict stop");
    std::cout << "owner: CollisionBodyDefs in call order, create / destroy over b2World, strict stops\n";
}

// ------------------------------------------------------------------ the K23 host and the pass
struct NoParts final : RetailWorldVisibilityParts {
    RetailActorSceneNode &explosionNode(void *) override { throw std::logic_error("no Explosion"); }
    RetailActorSceneNode &bloodSplashNode(void *) override { throw std::logic_error("no blood splash"); }
};

// RetailVisibilityPass over a two-root tree: the routing host records the order.
struct PassHost final : RetailVisibilityHost {
    RetailWorldVisibilityHost &host;
    std::vector<std::string> log;
    explicit PassHost(RetailWorldVisibilityHost &h) : host(h) {}
    std::uint32_t type(std::uint32_t) const override { return retailVisibilityMeshType; }
    bool visible(std::uint32_t) const override { return true; }
    void setVisible(std::uint32_t, bool) override {}
    std::vector<std::uint32_t> children(std::uint32_t) const override { return {}; }
    void updateSpawnPoint(std::int32_t, std::uint32_t) override {}
    void destroyCollisionBodies(std::int32_t c) override {
        log.push_back("destroy " + std::to_string(c));
        host.destroyCollisionBodies(c);
    }
    void createCollisionBodies(std::int32_t c) override {
        log.push_back("create " + std::to_string(c));
        host.createCollisionBodies(c);
    }
    RetailVisibilityDynamic dynamicScene() override {
        log.push_back("dynamicScene");
        RetailVisibilityDynamic d;
        d.bulletManager = 1000;
        return d;
    }
};

void host() {
    Synthetic s;
    RetailPhysicAttributesWorld physics;
    auto &world = physics.world();
    RetailJumpSurfaceSequence id;
    RetailGs3dCollisionBodies bodies(s.world, id, world);
    RetailExplosionGlobals explosion;
    RetailCharacterCombatGlobals combat;
    NoParts parts;
    bool bound = false;
    RetailWorldVisibilityHost visibility(RetailWorldVisibilityOwners{
        []() -> const RetailVisibilityWorld * { return nullptr; },
        []() -> const RetailBatchCityStream * { return nullptr; },
        []() -> RetailSpawnPointSystem * { return nullptr; }, []() -> RetailGameObjectManagerLists * { return nullptr; },
        []() -> RetailPlayerObject * { return nullptr; }, []() -> RetailWorldSessionBoundary * { return nullptr; },
        []() -> RetailLockInstance & { throw std::logic_error("no Lock"); }, explosion, combat, parts,
        [&]() { return bound ? &bodies : nullptr; }});
    require(stopOf([&] { visibility.createCollisionBodies(0); }).find("CreateStaticBodies 0x2ddf79") != std::string::npos,
            "before step 4 the host has no CollisionBodyDefs (explicit stop)");
    bound = true;
    const auto base = world.GetBodyCount();
    visibility.createCollisionBodies(1);
    require(world.GetBodyCount() == base + 2, "createCollisionBodies is the owner's create");
    visibility.destroyCollisionBodies(1);
    require(world.GetBodyCount() == base, "destroyCollisionBodies is the owner's destroy");

    // updateVisibility over a one-leaf OctTreeAABB (2 roots < 20): a box meeting the leaf queries both
    // CollisionBodyDefs in root order, a box outside it none.
    std::vector<RetailVisibilityRoot> roots(2);
    roots[0].collision = 1;
    roots[0].bounds = {{-10, -10, -10}, {-5, -5, -5}};
    roots[1].collision = 0;
    roots[1].bounds = {{5, 5, 5}, {10, 10, 10}};
    RetailVisibilityOctTree tree(roots, 20);
    RetailVisibilityPass pass(tree);
    PassHost logging(visibility);
    const RetailVisibilityBox inside{{-11, -11, -11}, {-4, -4, -4}}, outside{{100, 100, 100}, {110, 110, 110}};
    using Log = std::vector<std::string>;
    pass.update(logging, inside, 16);
    require(logging.log == Log({"dynamicScene", "create 1", "create 0"}) && world.GetBodyCount() == base + 3,
            "first pass: the queried CollisionBodyDefs are created after the dynamic scene (0x2ddd0e): " +
                joined(logging.log));
    pass.update(logging, inside, 16);
    require(logging.log.size() == 4 && world.GetBodyCount() == base + 3,
            "an active CollisionBodyDef is not created again: " + joined(logging.log));
    pass.update(logging, outside, 16);
    require(logging.log == Log({"dynamicScene", "create 1", "create 0", "dynamicScene", "destroy 1", "destroy 0",
                                "dynamicScene"}) &&
                world.GetBodyCount() == base && bodies.bodies(1).empty() && bodies.bodies(0).empty(),
            "a CollisionBodyDef that left the query is destroyed before the dynamic scene (0x2dda52): " +
                joined(logging.log));
    pass.update(logging, inside, 16);
    require(logging.log.size() == 10 && logging.log[8] == "create 1" && world.GetBodyCount() == base + 3,
            "and re-created from the same definitions: " + joined(logging.log));
    std::cout << "host: RetailWorldVisibilityHost routes the pass's create / destroy to the CollisionBodyDefs\n";
}

// ------------------------------------------------------------------ retail city
void retail(const std::filesystem::path &root) {
    ResourceFileSystem files(root);
    const auto city = loadCityAssets(files);
    const auto world = retailVisibilityCityWorld(city);
    std::size_t jumps = 0, stale[2][2] = {};
    for (const auto &marker : world.staticBodies) {
        jumps += marker.jump;
        if (!marker.freshPlacement)
            ++stale[marker.jump][marker.lod];
    }
    std::cout << "retail: stale transform nodes: Plane " << stale[0][0] << " (+" << stale[0][1] << " LOD), Jump "
              << stale[1][0] << " (+" << stale[1][1] << " LOD)\n";
    std::cout << "retail: " << world.staticBodies.size() << " CreateStaticBodies body calls (" << jumps << " Jump), "
              << world.collisionOwners << " CollisionBodyDefs, stale transforms "
              << world.assumptions.staleStaticBodyTransforms << "\n";
    require(static_cast<int>(world.staticBodies.size()) == world.removedMarkers,
            "every removed marker reached the body branch once");
    require(world.collisionOwners == 444 && world.removedMarkers == 1450, "VISIBILITY.md: 1,450 marker quads, 444 owners");
    require(stale[0][0] + stale[0][1] + stale[1][0] + stale[1][1] ==
                static_cast<std::size_t>(world.assumptions.staleStaticBodyTransforms),
            "the stale count is the markers' freshPlacement");
    // OG-279b: FindAMesh 0x2dc175 updates the transform node's chain (preorder from the xref root / LOD
    // level 0) right before CreateStaticBodies, so the modelled flags determine every value.
    require(world.assumptions.staleStaticBodyTransforms == 0, "OG-279b: every retail marker's values are modelled");
    require(world.assumptions.staleBoundsRisk == 0,
            "OG-279b: every Plane box cached on a detached transform node equals its final box");
    RetailPhysicAttributesWorld physics;
    RetailJumpSurfaceSequence id;
    RetailGs3dCollisionBodies bodies(world, id, physics.world());
    require(id.nextID() == static_cast<std::uint8_t>(jumps), "one ID per Jump marker (stale ones included)");
    std::size_t definitions = 0, created = 0, stopped = 0, staleDefinitions = 0;
    const auto base = physics.world().GetBodyCount();
    for (std::int32_t c = 0; c < static_cast<std::int32_t>(bodies.size()); ++c) {
        bool fresh = true;
        for (std::size_t i = 0; i < bodies.definitions(c); ++i) {
            fresh = fresh && bodies.fresh(c, i);
            staleDefinitions += !bodies.fresh(c, i);
        }
        definitions += bodies.definitions(c);
        if (fresh) {
            // One CollisionBodyDef at a time: all 1,450 bodies at once would exceed b2_maxProxies (1024), and
            // the pass only creates the queried ones.
            bodies.create(c);
            created += bodies.bodies(c).size();
            require(physics.world().GetBodyCount() == base + static_cast<std::int32_t>(bodies.bodies(c).size()),
                    "a fresh CollisionBodyDef is created inside the world range");
            bodies.destroy(c);
        } else {
            const auto count = physics.world().GetBodyCount();
            require(stopOf([&] { bodies.create(c); }).find("CreateStaticBodies 0x2ddf79") != std::string::npos &&
                        physics.world().GetBodyCount() == count,
                    "a CollisionBodyDef with a stale definition is a strict stop before any body");
            ++stopped;
        }
    }
    require(definitions == world.staticBodies.size(), "one definition per marker");
    require(staleDefinitions == static_cast<std::size_t>(world.assumptions.staleStaticBodyTransforms),
            "every stale marker's definition is flagged");
    require(created == definitions - staleDefinitions, "one body per fresh definition");
    require(physics.world().GetBodyCount() == base, "and destroyed");
    std::cout << "retail: " << definitions << " definitions in " << bodies.size() << " CollisionBodyDefs; "
              << (bodies.size() - stopped) << " CollisionBodyDefs (" << created << " bodies) created and destroyed, "
              << stopped << " stop at a stale transform node\n";
}
} // namespace

int wmain(int argc, wchar_t **argv) {
    try {
        plane();
        owner();
        host();
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets")
                retail(argv[i + 1]);
        std::cout << "world_host_gs3d_static_bodies passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAILED: " << e.what() << "\n";
        return 1;
    }
}
