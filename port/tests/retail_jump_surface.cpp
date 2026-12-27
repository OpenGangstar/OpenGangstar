// The authored jump surfaces as the world session has them: GS3DStuff::CreateStaticBodies 0x2ddf79 finds the markers of the
// city's scenes (retailVisibilityCityWorld), RetailJumpSurfaceCatalog::append makes a definition of each, and
// updateVisibility 0x2dd7e1 creates and destroys their bodies (RetailGs3dCollisionBodies).
#include "retail_jump_surface.h"
#include "filesystem.h"
#include "retail_jump.h"
#include "retail_skin_bounds.h"
#include "retail_visibility.h"
#include "world_host_gs3d.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <process.h>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <crtdbg.h>

namespace {
using Point = std::array<float, 3>;
void dump(const RetailJumpSurfaceSource&, uint8_t, const RetailJumpSurfaceDefinition&, uint8_t);
void require(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}
void close(float actual, float expected, const char* message) {
    require(std::abs(actual - expected) < .002f, message);
}

// OG-406: the raw generated-child fixture folder %TEMP%/OpenGangstar-jump-child-<pid>-<tick>.
// Up to 8e67a76 the folder guard's `owned` flag was never set, so every run left one folder
// behind. Each folder this process creates is now listed in ownedTemporaries and removed on
// every exit path: scope exit and a caught failure (the OwnedTemporary destructor),
// std::terminate, abort (where a failed assert ends) and an unhandled SEH crash (the
// handlers installed by installTemporaryCleanup). A folder whose process was killed
// outright (a ctest timeout's TerminateProcess) is swept by the next run once that pid has
// ended (sweepAbandonedTemporaries). temporaryExitPaths proves each path in a child process.
const std::wstring temporaryPrefix = L"OpenGangstar-jump-child-";
std::vector<std::filesystem::path> ownedTemporaries;
std::wstring faultMode; // --og406-exit=<mode>: the child process of temporaryExitPaths.

void removeOwnedTemporaries() noexcept {
    try {
        while (!ownedTemporaries.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(ownedTemporaries.back(), ignored);
            ownedTemporaries.pop_back();
        }
    } catch (...) {
    }
}

void installTemporaryCleanup() {
    // No dialog or fault report may stop an unattended run on these paths.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
    std::signal(SIGABRT, [](int) { removeOwnedTemporaries(); }); // abort then exits with 3
    std::set_terminate([] {
        removeOwnedTemporaries();
        std::abort();
    });
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS*) -> LONG {
        removeOwnedTemporaries();
        return EXCEPTION_EXECUTE_HANDLER; // the process ends with the exception code
    });
}

std::wstring temporaryName() {
    return temporaryPrefix + std::to_wstring(_getpid()) + L"-" +
           std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count());
}

// The pid of an exact OpenGangstar-jump-child-<pid>-<tick> name.
std::optional<DWORD> temporaryOwner(const std::wstring& name) {
    if (name.compare(0, temporaryPrefix.size(), temporaryPrefix) != 0)
        return std::nullopt;
    const auto dash = name.find(L'-', temporaryPrefix.size());
    const auto digits = [&](size_t first, size_t last) {
        return first < last && std::all_of(name.begin() + first, name.begin() + last,
                                           [](wchar_t c) { return c >= L'0' && c <= L'9'; });
    };
    if (dash == std::wstring::npos || !digits(temporaryPrefix.size(), dash) || !digits(dash + 1, name.size()) ||
        dash - temporaryPrefix.size() > 10)
        return std::nullopt;
    const auto pid = std::stoull(name.substr(temporaryPrefix.size(), dash - temporaryPrefix.size()));
    if (pid > 0xffffffffull)
        return std::nullopt;
    return static_cast<DWORD>(pid);
}

bool processRunning(DWORD pid) {
    if (const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
        const bool running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
        CloseHandle(process);
        return running;
    }
    // Only ERROR_INVALID_PARAMETER means no such process. Any other failure (access denied, or
    // anything unexpected) counts as running, so a live run's folder is never removed.
    return GetLastError() != ERROR_INVALID_PARAMETER;
}

// Folders of this test whose process has ended. Returns how many were removed.
size_t sweepAbandonedTemporaries() {
    size_t removed = 0;
    std::error_code error;
    std::filesystem::directory_iterator entry(std::filesystem::temp_directory_path(), error), end;
    for (; !error && entry != end; entry.increment(error)) {
        const auto owner = temporaryOwner(entry->path().filename().wstring());
        if (!owner || *owner == static_cast<DWORD>(_getpid()) || processRunning(*owner))
            continue;
        // A plain folder only: never a symlink or junction, whose target may lie outside %TEMP%.
        std::error_code status;
        if (entry->symlink_status(status).type() != std::filesystem::file_type::directory || status)
            continue;
        std::error_code ignored;
        if (std::filesystem::remove_all(entry->path(), ignored) != static_cast<std::uintmax_t>(-1))
            ++removed;
    }
    return removed;
}

// Folders named for this process that still exist in `parent`.
size_t ownTemporariesIn(const std::filesystem::path& parent) {
    size_t count = 0;
    std::error_code error;
    std::filesystem::directory_iterator entry(parent, error), end;
    for (; !error && entry != end; entry.increment(error)) {
        const auto owner = temporaryOwner(entry->path().filename().wstring());
        count += owner && *owner == static_cast<DWORD>(_getpid());
    }
    require(!error, "List the temporary folder");
    return count;
}

struct OwnedTemporary {
    std::filesystem::path directory;
    explicit OwnedTemporary(const std::filesystem::path& parent) : directory(parent / temporaryName()) {
        ownedTemporaries.reserve(ownedTemporaries.size() + 1);
        require(std::filesystem::create_directory(directory), "Create raw generated-child fixture folder");
        ownedTemporaries.push_back(directory);
    }
    OwnedTemporary(const OwnedTemporary&) = delete;
    OwnedTemporary& operator=(const OwnedTemporary&) = delete;
    ~OwnedTemporary() {
        ownedTemporaries.erase(std::remove(ownedTemporaries.begin(), ownedTemporaries.end(), directory),
                               ownedTemporaries.end());
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
    }
};

// The child's failure after it has written the fixture folder.
void injectTemporaryFault() {
    if (faultMode.empty())
        return;
    if (faultMode == L"throw")
        require(false, "OG-406 failure probe");
    if (faultMode == L"assert") {
        assert(!"OG-406 assert probe");
        std::abort(); // NDEBUG compiles the assert out; a failed assert ends in abort
    }
    if (faultMode == L"abort")
        std::abort();
    if (faultMode == L"terminate")
        std::terminate();
    if (faultMode == L"crash")
        RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    throw std::invalid_argument("Unknown --og406-exit mode");
}
uint32_t bits(float value) {
    uint32_t b;
    std::memcpy(&b, &value, 4);
    return b;
}
RetailJumpMatrix identity() {
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
}
b2AABB bounds() {
    b2AABB b;
    b.lowerBound.Set(-2000, -2000);
    b.upperBound.Set(2000, 2000);
    return b;
}
RetailJumpSurfaceSource source() {
    return {"source",    "visible-owner",
            "Jump-node", {{100, 0, 10}, {100, 100, 110}, {-100, 100, 110}, {-100, 0, 10}},
            identity(),  identity()};
}
// The city of the session with these markers; `owner` is the CollisionBodyDef of a marker.
struct Markers {
    std::vector<std::unique_ptr<CityMesh>> meshes;
    RetailVisibilityWorld city;
    void add(const RetailJumpSurfaceSource& input, int owner = 0) {
        auto mesh = std::make_unique<CityMesh>();
        mesh->name = input.uid;
        mesh->positions = input.verticesCm;
        mesh->buffers.push_back({"", {0, 1, 2, 2, 3, 0}});
        RetailVisibilityWorld::StaticBodyMarker marker;
        marker.collision = owner;
        marker.jump = true;
        marker.uid = input.uid;
        marker.mesh = mesh.get();
        marker.current = input.currentAbsolute;
        marker.placement = input.placementAbsolute;
        city.staticBodies.push_back(marker);
        city.collisionOwners = std::max(city.collisionOwners, owner + 1);
        meshes.push_back(std::move(mesh));
    }
};
// What RetailGs3dCollisionBodies gives the catalogue for a marker, for the oracle dumps.
RetailJumpSurfaceSource sourceOf(const RetailVisibilityWorld::StaticBodyMarker& marker, const std::string& identity) {
    return {identity, "", marker.uid, marker.mesh->positions, marker.current, marker.placement};
}
// The world of one scene: the scene is the city's only part.
RetailVisibilityWorld worldOf(CityAssets& city, const CityScene& scene) {
    city.districts.assign(1, CityDistrict{});
    city.districts[0].scene = scene;
    return retailVisibilityCityWorld(city);
}
void descriptorAndNativeSnapshot() {
    RetailJumpSurfaceSequence sequence(255);
    RetailJumpSurfaceCatalog catalog(sequence);
    auto input = source();
    input.currentAbsolute[12] = 300;
    input.currentAbsolute[13] = 400;
    input.currentAbsolute[14] = 500;
    input.placementAbsolute[12] = 1000;
    input.placementAbsolute[13] = 2000;
    input.placementAbsolute[14] = 700;
    require(catalog.append(input) && catalog.size() == 1 && sequence.nextID() == 0,
            "Original wrapping byte ID consumed at definition creation");
    const auto& def = catalog.definition(0);
    require(def.metadata.owner == nullptr && !def.metadata.nodeBounds && def.metadata.jumpSurface &&
                def.metadata.opaqueJumpFlag == 255,
            "Original jump metadata owner/node/flag/ID");
    require(def.metadata.heightsCm == std::array<float, 4>{710, 710, 810, 810},
            "Original cyclic raw vertex order and placement Z heights");
    require(def.body.position.x == 3 && def.body.position.y == 4 && def.body.angle == 0 &&
                def.body.massData.mass == 0 && def.body.massData.I == 0 && def.body.allowSleep &&
                !def.body.isSleeping && !def.body.fixedRotation && !def.body.isBullet,
            "Original current-node body pose and default static definition");
    const std::array<b2Vec2, 4> expected{{{-1, 0}, {1, 0}, {1, 1}, {-1, 1}}};
    for (size_t i = 0; i < 4; ++i)
        require(def.polygon.vertices[i].x == expected[i].x && def.polygon.vertices[i].y == expected[i].y,
                "Polygon follows vertex table rather than triangle index order");
    require(def.polygon.friction == .2f && def.polygon.density == 1 && def.polygon.restitution == 0 &&
                !def.polygon.isSensor && def.polygon.filter.categoryBits == 1 &&
                def.polygon.filter.maskBits == 0xffff && def.polygon.filter.groupIndex == 0,
            "Original jump material/filter");
    b2World world(bounds(), b2Vec2(0, 0), true);
    Markers markers;
    markers.add(input);
    RetailJumpSurfaceSequence cityID(255);
    RetailGs3dCollisionBodies bodies(markers.city, cityID, world);
    require(bodies.size() == 1 && bodies.definitions(0) == 1 && cityID.nextID() == 0 &&
                bodies.definition(0, 0).metadata.opaqueJumpFlag == 255 &&
                bodies.definition(0, 0).metadata.heightsCm == def.metadata.heightsCm && world.GetBodyCount() == 1,
            "The marker's definition is the catalogue's, and it has no body yet");
    bodies.create(0);
    require(world.GetBodyCount() == 2 && world.GetProxyCount() == 1 && bodies.bodies(0).size() == 1,
            "Actual jump body and proxy activation");
    auto* body = bodies.bodies(0)[0];
    require(body->IsStatic() && body->GetMass() == 0,
            "Density1 polygon remains static without SetMassFromShapes");
    b2MassData mass;
    body->GetShapeList()->ComputeMass(&mass);
    close(mass.mass, 2, "Actual polygon density computes positive mass while body remains static");
    RetailPhysicsOwnerState owner{5, 750, 0, 0};
    RetailJumpController jump(owner);
    jump.setCurrentShape(*body->GetShapeList());
    require(jump.state().quadCm[0] == Point{200, 400, 710} && jump.state().opaqueJumpFlag == 255,
            "Real snapshot binds body XY to ordered metadata heights");
    close(jump.height({300, 450, 750}), 760,
          "Independent original plane z=710+(y-400) through actual producer and snapshot");
    bodies.destroy(0);
    require(world.GetBodyCount() == 1 && world.GetProxyCount() == 0 && cityID.nextID() == 0 &&
                bodies.definition(0, 0).metadata.opaqueJumpFlag == 255,
            "Deactivation retains definitions/metadata/ID");
    bodies.create(0);
    require(world.GetProxyCount() == 1 && cityID.nextID() == 0,
            "Reactivation reuses original definition without consuming ID");
    bodies.destroy(0);
    auto second = source();
    second.ownerIdentity = "different-scene-owner";
    bool ownerRejected = false;
    try {
        catalog.append(second);
    } catch (const std::invalid_argument&) {
        ownerRejected = true;
    }
    require(ownerRejected && catalog.size() == 1 && sequence.nextID() == 0,
            "Independent scene owners cannot be silently merged into one visibility catalog");
    second.ownerIdentity = input.ownerIdentity;
    require(catalog.append(second) && catalog.definition(1).metadata.opaqueJumpFlag == 0 &&
                sequence.nextID() == 1,
            "Subsequent ID0 remains a real enabled jump, not a boolean clear");
}
void skipsAndFirstVertex() {
    RetailJumpSurfaceSequence nonmeshSequence(42);
    RetailJumpSurfaceCatalog nonmeshCatalog(nonmeshSequence);
    auto nonmesh = source();
    nonmesh.runtimeType = retailSceneEmptyType;
    require(!nonmeshCatalog.append(nonmesh) && nonmeshSequence.nextID() == 42,
            "Unrecognized original runtime node type skips the direct leaf producer without consuming ID");

    RetailJumpSurfaceSequence sequence;
    RetailJumpSurfaceCatalog catalog(sequence);
    auto input = source();
    input.uid = "jump-node";
    require(!catalog.append(input) && sequence.nextID() == 0, "Original UID matching is case sensitive");
    input.uid = "Jump-node";
    input.verticesCm.pop_back();
    require(!catalog.append(input) && sequence.nextID() == 0,
            "Non-four-vertex original buffer skips without ID");
    input = source();
    for (auto& v : input.verticesCm)
        v[1] += 50;
    require(catalog.append(input), "No qualifying lower-left vertex uses original wrap-to-zero ordering");
    require(catalog.definition(0).metadata.heightsCm == std::array<float, 4>{10, 110, 110, 10},
            "y==50 does not pass strict y<50 seed condition");
    auto next = source();
    next.verticesCm[3][0] = 0;
    require(catalog.append(next) &&
                catalog.definition(1).metadata.heightsCm == std::array<float, 4>{10, 110, 110, 10},
            "x==0 does not pass strict x<0 seed condition");
}
struct Observer : b2DestructionListener {
    const RetailGs3dCollisionBodies* bodies = nullptr;
    std::vector<const b2Body*> before; // the slots before the first body goes
    size_t seen = 0;
    bool metadataLive = true, slotsKept = true;
    void SayGoodbye(b2Joint*) override {}
    void SayGoodbye(b2Shape* shape) override {
        const auto* data = static_cast<RetailPhysicsBodyData*>(shape->GetBody()->GetUserData());
        metadataLive = metadataLive && data && data->jumpSurface && std::isfinite(data->heightsCm[0]);
        const auto& slots = bodies->bodies(0);
        // The slots of the bodies that are gone keep their pointers, too.
        slotsKept = slotsKept && before.size() == 2 && slots.size() == 2 && slots.at(seen) == shape->GetBody() &&
                    std::equal(slots.begin(), slots.end(), before.begin());
        ++seen;
    }
};
void lifetimeAndRange() {
    RetailJumpSurfaceSequence sequence;
    auto a = source(), b = source();
    b.currentAbsolute[12] = 1000;
    Markers markers;
    markers.add(a);
    markers.add(b);
    b2World world(bounds(), b2Vec2(0, 0), true);
    RetailGs3dCollisionBodies bodies(markers.city, sequence, world);
    bodies.create(0);
    Observer listener;
    listener.bodies = &bodies;
    listener.before.assign(bodies.bodies(0).begin(), bodies.bodies(0).end());
    world.SetDestructionListener(&listener);
    bodies.destroy(0);
    world.SetDestructionListener(nullptr);
    // updateVisibility 0x2ddad2..0x2ddaec: DestroyBody of each slot in order, no store to a slot, then used = 0.
    require(listener.seen == 2 && listener.metadataLive && listener.slotsKept && bodies.bodies(0).empty(),
            "Real destruction callback sees live metadata, and the array is emptied after the last body");
    Markers distant;
    a.currentAbsolute[12] = 300000;
    distant.add(a);
    RetailGs3dCollisionBodies outside(distant.city, sequence, world);
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool failed = false;
        try {
            outside.create(0);
        } catch (const std::runtime_error& e) {
            failed = std::string(e.what()).find("outside the world's proxy range") != std::string::npos;
        }
        require(failed && outside.bodies(0).empty() && world.GetBodyCount() == 1 && world.GetProxyCount() == 0,
                "World-range preflight never silently drops jump proxy, on the first try and on the next");
    }
}
void actualFilter() {
    RetailJumpSurfaceSequence sequence;
    Markers markers;
    markers.add(source());
    b2World world(bounds(), b2Vec2(0, 0), true);
    RetailGs3dCollisionBodies bodies(markers.city, sequence, world);
    world.SetContinuousPhysics(false);
    RetailPhysicsOwnerState owner{5, 0, 0, 0};
    RetailJumpController jump(owner);
    unsigned calls = 0;
    RetailContactFilter filter(&owner, [&](RetailPhysicsOwnerState& supplied, b2Shape& shape) {
        require(&supplied == &owner, "Actual jump filter owner identity");
        jump.setCurrentShape(shape);
        ++calls;
    });
    world.SetContactFilter(&filter);
    bodies.create(0);
    RetailPhysicsBodyData actorData{&owner, RetailPhysicsZBounds{-25, 150}, {}, false};
    b2BodyDef bd;
    bd.position.Set(0, .25f);
    bd.userData = &actorData;
    auto* body = world.CreateBody(&bd);
    body->SetLinearVelocity(b2Vec2(0, 1));
    b2CircleDef circle;
    circle.radius = .2f;
    circle.density = 1;
    body->CreateShape(&circle);
    body->SetMassFromShapes();
    world.Step(1.f / 60, 10);
    require(calls && jump.state().enabled && jump.state().opaqueJumpFlag == 0,
            "Genuine produced polygon drives verified original filter and ID0 snapshot");
    close(jump.height({0, 50, 0}), 60, "Real produced surface/filter plane z=10+y");
    world.DestroyBody(body);
    bodies.destroy(0);
    world.SetContactFilter(nullptr);
}
CityNode node(std::string name, Point translation = {}) {
    CityNode n{};
    n.name = std::move(name);
    n.parent = -1;
    n.translation = translation;
    n.rotation = {0, 0, 0, 1};
    n.scale = {1, 1, 1};
    return n;
}
void decodedBinding(bool emit = false) {
    CityAssets city;
    CityScene model;
    model.path = "model";
    CityMesh visible;
    visible.name = "visible";
    visible.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    visible.buffers.push_back({"", {0, 1, 2}});
    visible.rawBoundsCm = RetailSkinBoundingBox{{{0, 0, 0}, {1, 1, 0}}};
    CityMesh mesh;
    mesh.name = "Jump-mesh";
    mesh.positions = source().verticesCm;
    mesh.buffers.push_back({"", {3, 2, 1, 1, 0, 3}});
    mesh.rawBoundsCm = RetailSkinBoundingBox{{{-100, 0, 10}, {100, 100, 110}}};
    model.meshes = {visible, mesh};
    // Enclosing SNode UID deliberately disagrees with generated mesh UID.
    auto v = node("Jump-container-with-visible-child", {2, 3, 4});
    v.geometry.push_back({"", "visible", {}});
    v.instances.push_back({3, 0, "", "visible", false});
    auto j = node("ordinary-container", {9, 8, 7});
    j.geometry.push_back({"", "Jump-mesh", {}});
    j.instances.push_back({3, 0, "", "Jump-mesh", false});
    model.nodes = {v, j};
    model.visualScenes.push_back({"visual", "visual", 0, 2});
    city.geometryLibraries.emplace("model", model);
    CityScene scene;
    scene.path = "district";
    auto inst = node("instance", {100, 200, 300});
    inst.scale = {5, 6, 7};
    inst.geometry.push_back({"model", "visible", {}});
    inst.instances.push_back({3, 0, "model", "visible", false});
    scene.nodes.push_back(inst);
    scene.visualScenes.push_back({"visual", "visual", 0, 1});
    city.geometryLibraries.at("model").path = "road_sign.bdae";
    for (uint32_t kind : {1u, 2u, 11u}) {
        city.geometryLibraries.at("model").nodes[1].instances.push_back(
            {kind, std::nullopt, {}, "Jump-controller", false});
        bool rejected = false;
        try {
            worldOf(city, scene);
        } catch (const std::runtime_error& error) {
            rejected = std::string(error.what()).find("Unsupported city instance kind") != std::string::npos;
        }
        require(rejected, "Ordinary filename predicate cannot silently discard unsupported recognized "
                          "controller/node classes");
        city.geometryLibraries.at("model").nodes[1].instances.pop_back();
    }
    require(worldOf(city, scene).staticBodies.empty(),
            "Original database-path sign marker makes generated mesh type empty, so no Jump collider");
    city.geometryLibraries.at("model").path = "model";
    const auto bound = worldOf(city, scene);
    const auto& result = bound.staticBodies;
    require(result.size() == 1, "External scene binds authored Jump mesh exactly once");
    require(result[0].uid == "Jump-mesh",
            "Generated geometry UID comes from mesh, never enclosing SNode UID");
    require(result[0].current[12] == 109 && result[0].current[13] == 208 &&
                result[0].placement[12] == 102 && result[0].placement[14] == 304,
            "Distinct authored Jump and visible placement offsets, instance scale not copied by AddXRef");
    RetailJumpSurfaceSequence sequence;
    b2World physics(bounds(), b2Vec2(0, 0), true);
    const RetailGs3dCollisionBodies bodies(bound, sequence, physics);
    require(bodies.definition(0, 0).body.position.x == 1.09f &&
                bodies.definition(0, 0).metadata.heightsCm[0] == 314,
            "Decoded binding reaches genuine original descriptor");
    city.geometryLibraries.at("model").nodes[0].scale[0] = 1.f + 0.5e-6f;
    require(worldOf(city, scene).staticBodies.at(0).placement[0] == 1.f,
            "Original inclusive near-unit scale comparison retains raw quaternion matrix");
    city.geometryLibraries.at("model").nodes[0].scale[0] = 1.f + 2.e-6f;
    require(worldOf(city, scene).staticBodies.at(0).placement[0] == 1.f + 2.e-6f,
            "Outside original scale tolerance applies authored scale");
    // Generated mesh children have identity local TRS; their absolute matrices
    // inherit these distinct nonidentity SNode containers and external root.
    auto& authored = city.geometryLibraries.at("model");
    authored.nodes[0].rotation = {0, 0, .6f, .8f};
    authored.nodes[0].scale = {2, 3, 4};
    authored.nodes[1].rotation = {.125f, .25f, .375f, .875f};
    authored.nodes[1].scale = {1.5f, 2.5f, .75f};
    scene.nodes[0].rotation = {0, 0, -.6f, .8f};
    const auto turned = worldOf(city, scene);
    const auto& transformed = turned.staticBodies;
    require(transformed.size() == 1 && transformed[0].uid == "Jump-mesh" &&
                transformed[0].current != transformed[0].placement &&
                transformed[0].current[12] != 0 && transformed[0].current[1] != 0,
            "Identity-local generated children inherit distinct nonidentity container absolute TRS");
    RetailJumpSurfaceSequence transformedSequence(231);
    const RetailGs3dCollisionBodies transformedBodies(turned, transformedSequence, physics);
    require(transformedBodies.definition(0, 0).body.angle != 0,
            "Producer body yaw uses generated child's absolute matrix, not identity local rotation");
    if (emit)
        dump(sourceOf(transformed[0], "district"), 231, transformedBodies.definition(0, 0), transformedSequence.nextID());
}
void rawSceneChildIdentity(bool emit) {
    struct SerializedScene {
        std::vector<unsigned char> bytes = std::vector<unsigned char>(156);
        uint32_t allocate(uint32_t count) {
            const auto offset = static_cast<uint32_t>(bytes.size());
            bytes.resize(offset + count);
            return offset;
        }
        void word(uint32_t at, uint32_t value) {
            for (unsigned i = 0; i < 4; ++i)
                bytes.at(at + i) = static_cast<unsigned char>(value >> (8 * i));
        }
        void scalar(uint32_t at, float value) { word(at, bits(value)); }
        uint32_t text(const std::string& value) {
            const auto offset = allocate(static_cast<uint32_t>((value.size() + 4) & ~size_t(3)));
            std::copy(value.begin(), value.end(), bytes.begin() + offset);
            return offset;
        }
        void visual(uint32_t count, uint32_t nodes) {
            const auto table = allocate(16), instance = allocate(8), reference = allocate(8);
            word(32 + 108, 1);
            word(32 + 112, table);
            word(table, text("Scene"));
            word(table + 8, count);
            word(table + 12, nodes);
            word(32 + 116, 1);
            word(32 + 120, instance);
            word(instance, 6);
            word(instance + 4, reference);
            word(reference + 4, text("#Scene"));
        }
        void node(uint32_t at, const std::string& uid, const std::string& mesh, bool external) {
            word(at, text(uid));
            word(at + 4, text("distinct display name"));
            scalar(at + 36, 1); // Raw identity quaternion.
            for (unsigned i = 0; i < 3; ++i)
                scalar(at + 40 + i * 4, i == 0 && !external ? -1.f : 1.f);
            const auto instance = allocate(8), reference = allocate(20);
            word(at + 64, 1);
            word(at + 68, instance);
            word(instance, 3);
            word(instance + 4, reference);
            if (external)
                word(reference, text("zero-model.bdae"));
            word(reference + 4, text("#" + mesh));
        }
        void mesh(uint32_t geometry, const std::string& uid) {
            word(geometry, text(uid));
            const auto record = allocate(44), stream = allocate(32), buffer = allocate(60);
            const auto offsets = allocate(4), types = allocate(4), data = allocate(48),
                       indices = allocate(12);
            word(geometry + 12, record);
            word(record, 1);
            word(record + 4, 4);
            word(record + 8, stream);
            word(record + 12, 1);
            word(record + 16, buffer);
            word(stream, 12);
            word(stream + 4, 1);
            word(stream + 8, offsets);
            word(stream + 16, types);
            word(types, 6);
            word(stream + 28, data);
            for (unsigned field : {13u, 16u, 19u, 22u, 23u})
                bytes[buffer + field] = 255;
            word(buffer + 8, 2);
            word(buffer + 24, 6);
            word(buffer + 28, indices);
            word(buffer + 32, 3u << 16);
            constexpr std::array<uint16_t, 6> order{0, 1, 2, 2, 3, 0};
            for (size_t i = 0; i < order.size(); ++i) {
                bytes[indices + i * 2] = static_cast<unsigned char>(order[i]);
                bytes[indices + i * 2 + 1] = 0;
            }
            const auto points = source().verticesCm;
            for (size_t i = 0; i < 4; ++i)
                for (size_t axis = 0; axis < 3; ++axis)
                    scalar(data + uint32_t(i * 12 + axis * 4), points[i][axis]);
        }
        void write(const std::filesystem::path& path) {
            std::copy_n("BRES", 4, bytes.begin());
            word(4, 0xfffe);
            word(8, 32);
            word(12, static_cast<uint32_t>(bytes.size()));
            word(20, 32);
            word(24, 32);
            word(28, 32);
            std::ofstream out(path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size()));
            require(bool(out), "Write raw generated-child scene fixture");
        }
    } library, outer;
    const auto geometries = library.allocate(32), nodes = library.allocate(160);
    library.word(32 + 76, 2);
    library.word(32 + 80, geometries);
    library.mesh(geometries, "visible-mesh");
    library.mesh(geometries + 16, "Jump-mesh");
    library.node(nodes, "Jump-container-only", "visible-mesh", false);
    library.node(nodes + 80, "ordinary-container", "Jump-mesh", false);
    for (size_t axis = 0; axis < 3; ++axis) {
        library.scalar(nodes + 12 + uint32_t(axis * 4), float(axis + 2));
        library.scalar(nodes + 80 + 12 + uint32_t(axis * 4), float(9 - axis));
    }
    library.visual(2, nodes);
    const auto instance = outer.allocate(80);
    outer.node(instance, "external-instance", "visible-mesh", true);
    for (unsigned axis = 0; axis < 3; ++axis)
        outer.scalar(instance + 12 + axis * 4, float(100 * (axis + 1)));
    outer.scalar(instance + 28, 1);
    outer.scalar(instance + 36, 0); // Exact quaternion (0,1,0,0).
    outer.visual(1, instance);
    const OwnedTemporary temporary(std::filesystem::temp_directory_path());
    library.write(temporary.directory / "zero-model.bdae");
    outer.write(temporary.directory / "zero-root.bdae");
    injectTemporaryFault();
    ResourceFileSystem files(temporary.directory);
    CityAssets assets;
    assets.geometryLibraries.emplace("zero-model.bdae", loadCityScene(files, "zero-model.bdae"));
    const auto scene = loadCityScene(files, "zero-root.bdae");
    const auto city = worldOf(assets, scene);
    const auto& sources = city.staticBodies;
    require(sources.size() == 1 && sources[0].uid == "Jump-mesh", "Raw mesh UID qualification");
    // Independent actual original generated-child update+producer capture: all
    // off-diagonal zeros become +0 after mult34(container,identity), including M1.
    const RetailJumpMatrix expectedCurrent{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 91, 208, 293, 1};
    const RetailJumpMatrix expectedPlacement{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 98, 203, 296, 1};
    RetailJumpSurfaceSequence sequence(231);
    b2World world(bounds(), b2Vec2(0, 0), true);
    RetailGs3dCollisionBodies bodies(city, sequence, world);
    if (emit)
        dump(sourceOf(sources[0], "zero-root.bdae"), 231, bodies.definition(0, 0), sequence.nextID());
    for (size_t i = 0; i < expectedCurrent.size(); ++i) {
        require(bits(sources[0].current[i]) == bits(expectedCurrent[i]),
                "Original identity-child current matrix signed-zero bits");
        require(bits(sources[0].placement[i]) == bits(expectedPlacement[i]),
                "Original identity-child placement matrix signed-zero bits");
    }
    require(bits(bodies.definition(0, 0).body.angle) == 0, "Original generated-child body yaw is +0, not -0");
    require(sequence.nextID() == 232, "Raw generated-child original wrapping ID transition");
    bodies.create(0);
    require(world.GetProxyCount() == 1 && bodies.bodies(0)[0]->IsStatic() &&
                bits(bodies.bodies(0)[0]->GetAngle()) == 0,
            "Raw generated-child creates genuine static proxy with +0 body angle");
    RetailPhysicsOwnerState owner{5, 0, 0, 0};
    RetailJumpController jump(owner);
    jump.setCurrentShape(*bodies.bodies(0)[0]->GetShapeList());
    close(jump.height(jump.state().centreCm), 236, "Raw generated-child original jump centre height");
    bodies.destroy(0);
    require(world.GetProxyCount() == 0, "Raw generated-child proxy released");
}
void dump(const RetailJumpSurfaceSource& input, uint8_t before, const RetailJumpSurfaceDefinition& def,
          uint8_t after) {
    std::cout << "surface {\"identity\":" << std::quoted(input.identity) << ",\"before\":" << unsigned(before)
              << ",\"after\":" << unsigned(after) << ",\"vertices\":[";
    for (size_t i = 0; i < 4; ++i)
        for (size_t k = 0; k < 3; ++k) {
            if (i || k)
                std::cout << ',';
            std::cout << bits(input.verticesCm[i][k]);
        }
    for (auto item : {std::pair<const char*, const RetailJumpMatrix&>{"current", input.currentAbsolute},
                      {"placement", input.placementAbsolute}}) {
        std::cout << "],\"" << item.first << "\":[";
        for (size_t i = 0; i < 16; ++i) {
            if (i)
                std::cout << ',';
            std::cout << bits(item.second[i]);
        }
    }
    std::cout << "],\"body\":[" << bits(def.body.position.x) << ',' << bits(def.body.position.y) << ','
              << bits(def.body.angle) << "],\"polygon\":[";
    for (size_t i = 0; i < 4; ++i) {
        if (i)
            std::cout << ',';
        std::cout << bits(def.polygon.vertices[i].x) << ',' << bits(def.polygon.vertices[i].y);
    }
    std::cout << "],\"heights\":[";
    for (size_t i = 0; i < 4; ++i) {
        if (i)
            std::cout << ',';
        std::cout << bits(def.metadata.heightsCm[i]);
    }
    std::cout << "],\"flag\":" << unsigned(def.metadata.opaqueJumpFlag)
              << ",\"density\":" << bits(def.polygon.density)
              << ",\"friction\":" << bits(def.polygon.friction)
              << ",\"restitution\":" << bits(def.polygon.restitution) << "}\n";
}
void syntheticOracleDump() {
    for (float angle : {0.f, .125f, -.625f, 1.5707963267948966f, 3.14159265358979323846f})
        for (unsigned rotation = 0; rotation < 4; ++rotation) {
            RetailJumpSurfaceSequence sequence(uint8_t(rotation == 3 ? 255 : rotation));
            RetailJumpSurfaceCatalog catalog(sequence);
            auto input = source();
            std::rotate(input.verticesCm.begin(), input.verticesCm.begin() + rotation,
                        input.verticesCm.end());
            const float c = std::cos(angle), s = std::sin(angle);
            input.currentAbsolute = {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 300, 400, 500, 1};
            input.placementAbsolute = {c, s, .1f, 0, -s, c, -.05f, 0, 0, 0, 1, 0, 1000, 2000, 700, 1};
            const auto before = sequence.nextID();
            catalog.append(input);
            dump(input, before, catalog.definition(0), sequence.nextID());
        }
    for (float pitch : {-1.f, 1.f, 1.1f}) {
        RetailJumpSurfaceSequence sequence;
        RetailJumpSurfaceCatalog catalog(sequence);
        auto input = source();
        input.currentAbsolute = {0,         0,   pitch, 0, -.5f, .8660254f, 0,   0,
                                 .8660254f, .5f, 0,     0, 300,  400,       500, 1};
        const auto before = sequence.nextID();
        catalog.append(input);
        dump(input, before, catalog.definition(0), sequence.nextID());
    }
}
void retail(const std::filesystem::path& root, bool emit) {
    ResourceFileSystem resources(root);
    auto city = loadCityAssets(resources);
    const auto districts = std::move(city.districts);
    RetailJumpSurfaceSequence sequence;
    b2World world(bounds(), b2Vec2(0, 0), true);
    // One scene as the city's only part: its markers, and the bodies of every CollisionBodyDef that has a jump.
    const auto jumpsOf = [&](const CityScene& scene) {
        if (scene.path.empty())
            return size_t(0);
        const auto part = worldOf(city, scene);
        const auto before = sequence.nextID();
        RetailGs3dCollisionBodies bodies(part, sequence, world);
        std::vector<size_t> position(static_cast<size_t>(part.collisionOwners)); // of the next marker in its CollisionBodyDef
        std::map<int, std::vector<size_t>> jumps;
        size_t count = 0;
        for (size_t m = 0; m < part.staticBodies.size(); ++m) {
            const auto& marker = part.staticBodies[m];
            const auto index = position.at(static_cast<size_t>(marker.collision))++;
            if (!marker.jump)
                continue;
            jumps[marker.collision].push_back(index);
            const auto& definition = bodies.definition(marker.collision, index);
            require(definition.metadata.jumpSurface && definition.metadata.opaqueJumpFlag == uint8_t(before + count),
                    "Supplied authored jump has original four-vertex buffer and the next ID");
            if (emit)
                dump(sourceOf(marker, scene.path + "#" + std::to_string(m)), uint8_t(before + count), definition,
                     uint8_t(before + count + 1));
            ++count;
        }
        require(sequence.nextID() == uint8_t(before + count), "Only the jumps of a scene consume an ID");
        size_t created = 0;
        for (const auto& [owner, indices] : jumps) {
            bodies.create(owner);
            created += bodies.definitions(owner);
            for (const auto index : indices) {
                auto* body = bodies.bodies(owner).at(index);
                require(body->IsStatic() && body->GetMass() == 0, "Supplied producer retains original static body");
                RetailPhysicsOwnerState state{5, 0, 0, 0};
                RetailJumpController jump(state);
                jump.setCurrentShape(*body->GetShapeList());
                require(std::isfinite(jump.height(jump.state().centreCm)),
                        "Every supplied authored jump reaches finite verified snapshot/plane query");
            }
        }
        require(world.GetProxyCount() == int32(created) && world.GetBodyCount() == int32(created) + 1,
                "Every supplied authored jump creates actual original-world static body/proxy");
        for (const auto& entry : jumps)
            bodies.destroy(entry.first);
        require(world.GetBodyCount() == 1 && world.GetProxyCount() == 0,
                "Supplied producer completely releases actual world ownership");
        return count;
    };
    size_t high = 0, low = 0;
    for (const auto& district : districts)
        for (const auto* scene : {&district.scene, &district.lowDetailScene}) {
            const auto count = jumpsOf(*scene);
            (scene == &district.scene ? high : low) += count;
            std::cout << "Manifest scene " << scene->path << ": " << count << " jumps.\n";
        }
    // This additional supplied scene is not a low-detail path selected by the
    // current WorldDescriptor manifests. Validate it explicitly as a separate
    // resource, without claiming simultaneous production activation.
    const auto alternative = loadCityScene(resources, "santa_monica_lite.bdae");
    for (const auto& node : alternative.nodes)
        for (const auto& reference : node.geometry)
            if (!reference.sourcePath.empty() && !city.geometryLibraries.count(reference.sourcePath))
                city.geometryLibraries.emplace(reference.sourcePath,
                                               loadCityScene(resources, reference.sourcePath));
    const auto extra = jumpsOf(alternative);
    std::cout << "Supplied authored jumps: " << high << " manifest high-detail, " << low
              << " manifest low-detail, " << extra << " additional-scene descriptors.\n";
    require(high == 11 && low == 0 && extra == 4, "All supplied raw external jump instances accounted for");
}
// OG-406: runs this test as a child once per failing exit path, with TMP/TEMP pointing at
// a folder of its own, and requires the child's fixture folder to be gone afterwards.
void temporaryExitPaths() {
    wchar_t self[MAX_PATH * 4];
    const DWORD length = GetModuleFileNameW(nullptr, self, DWORD(std::size(self)));
    require(length > 0 && length < std::size(self), "Locate the jump surface test executable");
    const OwnedTemporary root(std::filesystem::temp_directory_path());
    struct Environment {
        const wchar_t* name;
        std::optional<std::wstring> saved;
    } environment[] = {{L"TMP", {}}, {L"TEMP", {}}};
    struct Restore {
        Environment (&items)[2];
        ~Restore() {
            for (auto& item : items)
                SetEnvironmentVariableW(item.name, item.saved ? item.saved->c_str() : nullptr);
        }
    } restore{environment};
    for (auto& item : environment) {
        wchar_t value[32768];
        const DWORD size = GetEnvironmentVariableW(item.name, value, DWORD(std::size(value)));
        if (size > 0 && size < std::size(value))
            item.saved = std::wstring(value, size);
        require(SetEnvironmentVariableW(item.name, root.directory.c_str()) != 0, "Point TMP/TEMP at the probe");
    }
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    const HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                                   OPEN_EXISTING, 0, nullptr);
    require(nul != INVALID_HANDLE_VALUE, "Open NUL for the probe output");
    struct Close {
        HANDLE handle;
        ~Close() { CloseHandle(handle); }
    } closeNul{nul};
    const struct {
        const wchar_t* mode;
        DWORD exitCode;
    } probes[] = {{L"throw", 1},
                  {L"assert", 3},
                  {L"abort", 3},
                  {L"terminate", 3},
                  {L"crash", DWORD(EXCEPTION_ACCESS_VIOLATION)}};
    for (const auto& probe : probes) {
        std::wstring command = L"\"" + std::wstring(self, length) + L"\" --og406-exit=" + probe.mode;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = nul;
        startup.hStdOutput = nul;
        startup.hStdError = nul;
        PROCESS_INFORMATION process{};
        require(CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                               nullptr, &startup, &process) != 0,
                "Start the OG-406 exit path probe");
        CloseHandle(process.hThread);
        const DWORD wait = WaitForSingleObject(process.hProcess, 60000);
        if (wait != WAIT_OBJECT_0)
            TerminateProcess(process.hProcess, 0xdead);
        DWORD exitCode = 0;
        GetExitCodeProcess(process.hProcess, &exitCode);
        CloseHandle(process.hProcess);
        require(wait == WAIT_OBJECT_0, "OG-406 exit path probe finished");
        size_t left = 0;
        std::error_code error;
        for (std::filesystem::directory_iterator entry(root.directory, error), end; !error && entry != end;
             entry.increment(error))
            ++left;
        require(!error, "List the OG-406 probe folder");
        std::string mode;
        for (const wchar_t* c = probe.mode; *c; ++c)
            mode += static_cast<char>(*c); // the modes are ASCII
        std::cout << "OG-406: --og406-exit=" << mode << " exit code 0x" << std::hex << exitCode << std::dec << ", " << left
                  << " fixture folders left.\n";
        require(exitCode == probe.exitCode, "OG-406 exit path probe took the expected exit path");
        require(left == 0, "OG-406 exit path removed the raw generated-child fixture folder");
    }
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    installTemporaryCleanup();
    if (argc == 2 && std::wstring(argv[1]).rfind(L"--og406-exit=", 0) == 0) {
        faultMode = std::wstring(argv[1]).substr(13);
        try {
            rawSceneChildIdentity(false);
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            return 1;
        }
        std::cerr << "OG-406 probe reached no failure.\n";
        return 2;
    }
    try {
        const bool dumping = argc >= 2 && std::wstring(argv[argc - 1]).find(L"-oracle-dump") != std::wstring::npos;
        const size_t swept = sweepAbandonedTemporaries();
        if (!dumping)
            std::cout << "OG-406: " << swept << " fixture folders of ended runs removed.\n";
        const auto baseline = b2_byteCount;
        descriptorAndNativeSnapshot();
        skipsAndFirstVertex();
        lifetimeAndRange();
        actualFilter();
        const bool bindingDump = argc == 2 && std::wstring(argv[1]) == L"--binding-oracle-dump";
        decodedBinding(bindingDump);
        const bool signedDump = argc == 2 && std::wstring(argv[1]) == L"--signed-child-oracle-dump";
        rawSceneChildIdentity(signedDump);
        if (argc == 2 && std::wstring(argv[1]) == L"--oracle-dump")
            syntheticOracleDump();
        else if (argc >= 2 && !bindingDump && !signedDump)
            retail(argv[1], argc == 3 && std::wstring(argv[2]) == L"--oracle-dump");
        require(b2_byteCount == baseline,
                "Authored jump producer/probes/bodies release all native physics allocations");
        require(ownTemporariesIn(std::filesystem::temp_directory_path()) == 0,
                "The raw generated-child fixture folder is removed on success");
        if (!dumping)
            temporaryExitPaths();
        std::cout << "Original authored jump definition, scene binding, native body/filter/snapshot and "
                     "lifetime fixtures passed.\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "Unknown exception.\n";
        return 1;
    }
}
