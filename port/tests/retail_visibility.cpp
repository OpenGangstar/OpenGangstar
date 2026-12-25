#include "retail_visibility.h"
#include "filesystem.h"
#include "retail_scene_manager.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace {
void require(bool value, const std::string& message) {
    if (!value)
        throw std::runtime_error(message);
}
std::uint32_t bits(float value) {
    std::uint32_t out;
    std::memcpy(&out, &value, 4);
    return out;
}
float fromBits(std::uint32_t value) {
    float out;
    std::memcpy(&out, &value, 4);
    return out;
}
std::uint64_t fnv(std::uint64_t hash, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        hash ^= (value >> (8 * i)) & 0xffu;
        hash *= 1099511628211ull;
    }
    return hash;
}
constexpr std::uint64_t fnvBasis = 14695981039346656037ull;

// Host over a plain graph. Visibility follows load step 4: BuildRootNodes hides
// every root, SetVisibility(city,true) shows nodes with materials again, and the
// reparented billboard roots stay hidden.
class GraphHost : public RetailVisibilityHost {
  public:
    struct Node {
        std::uint32_t type = 0;
        std::vector<std::uint32_t> children;
        bool visible = true;
    };
    std::vector<Node> nodes;
    std::vector<std::string> log;
    RetailVisibilityDynamic dynamic;
    std::uint32_t type(std::uint32_t node) const override { return nodes.at(node).type; }
    bool visible(std::uint32_t node) const override { return nodes.at(node).visible; }
    void setVisible(std::uint32_t node, bool value) override {
        if (nodes.at(node).visible != value)
            log.push_back((value ? "show " : "hide ") + std::to_string(node));
        nodes.at(node).visible = value;
    }
    std::vector<std::uint32_t> children(std::uint32_t node) const override { return nodes.at(node).children; }
    void updateSpawnPoint(std::int32_t spawn, std::uint32_t elapsed) override {
        log.push_back("spawn " + std::to_string(spawn) + " " + std::to_string(elapsed));
    }
    void destroyCollisionBodies(std::int32_t c) override { log.push_back("destroy " + std::to_string(c)); }
    void createCollisionBodies(std::int32_t c) override { log.push_back("create " + std::to_string(c)); }
    RetailVisibilityDynamic dynamicScene() override {
        log.push_back("dynamic");
        return dynamic;
    }
};

void syntheticTree() {
    // Leaf when at most `limit` roots; children only where roots intersect.
    std::vector<RetailVisibilityRoot> roots;
    for (int i = 0; i < 5; ++i)
        roots.push_back({-1, -1, i, {{float(i * 100), 0, 0}, {float(i * 100), 0, 0}}});
    RetailVisibilityOctTree small(roots, 20);
    require(small.nodeCount() == 1 && small.flatten().size() == 1 && small.flatten()[0].leaf, "single leaf");
    RetailVisibilityQuery q;
    small.calculatePolys({{-1000, -1000, -1000}, {1000, 1000, 1000}}, q);
    require(q.spawns == std::vector<std::int32_t>({0, 1, 2, 3, 4}), "leaf returns roots in order");
    // A leaf touching the box returns ALL its roots, even those outside the box.
    small.calculatePolys({{-1, -1, -1}, {1, 1, 1}}, q);
    require(q.spawns.size() == 5, "leaf-granular query");
    small.calculatePolys({{1000, 1000, 1000}, {2000, 2000, 2000}}, q);
    require(q.spawns.empty(), "disjoint query");

    // Split: a root on a split plane is stored in several leaves and repeats.
    std::vector<RetailVisibilityRoot> many;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            many.push_back({-1, -1, i * 4 + j, {{float(i * 100), float(j * 100), 0}, {float(i * 100), float(j * 100), 0}}});
    many.push_back({7, 0, -1, {{140, 140, -10}, {160, 160, 10}}});
    many.push_back({8, 0, -1, {{0, 0, 0}, {300, 300, 0}}}); // shares CollisionBodyDef 0
    many.push_back({-1, 1, -1, {{290, 290, 0}, {300, 300, 0}}});
    RetailVisibilityOctTree split(many, 4);
    require(split.nodeCount() > 1, "split tree");
    RetailVisibilityQuery all;
    split.calculatePolys({{-1e6f, -1e6f, -1e6f}, {1e6f, 1e6f, 1e6f}}, all);
    require(all.collisions == std::vector<std::int32_t>({0, 1}), "collisions de-duplicated through inQueryResults");
    require(all.sceneNodes.size() == 1, "scene node pushed only with its first collision");
    require(all.spawns.size() > 16, "boundary spawn points repeat across leaves");
    // calculatePolys resets only the previous result's flags.
    split.calculatePolys({{-1e6f, -1e6f, -1e6f}, {1e6f, 1e6f, 1e6f}}, all);
    require(all.collisions.size() == 2, "flags reset from previous result");
    RetailVisibilityQuery fresh;
    split.calculatePolys({{-1e6f, -1e6f, -1e6f}, {1e6f, 1e6f, 1e6f}}, fresh);
    require(fresh.collisions.empty(), "fresh result keeps the other result's flags set (original semantics)");

    const auto edges = retailVisibilityEdges({{0, 0, 0}, {2, 4, 6}});
    require(edges[0] == RetailVisibilityVector{0, 0, 0} && edges[7] == RetailVisibilityVector{2, 4, 6} &&
                edges[1] == RetailVisibilityVector{0, 4, 0} && edges[4] == RetailVisibilityVector{2, 0, 0},
            "irrlicht getEdges order");
    require(retailVisibilityEquals({1, 1, 1}, {1.0000005f, 1, 1}, 0.000001f), "equals tolerance");
    require(retailVisibilityProperty("lodmax=5", "lod") == std::string("5"), "strstr lod matches lodmax");
    require(retailVisibilityProperty("a=1;billboard=1\nx=2", "billboard") == std::string("1"), "property value");
}

void syntheticPass() {
    GraphHost host;
    host.nodes.resize(12);
    host.nodes[0] = {retailVisibilityMeshType, {1, 2}, false}; // billboard root
    host.nodes[1].type = retailVisibilityMeshType;
    host.nodes[2].type = retailVisibilitySkinType;
    host.nodes[3] = {retailVisibilityMeshType, {}, false};      // second billboard root
    host.nodes[4] = {0x79746d65, {5, 6}, true};                 // object scene node
    host.nodes[5].type = retailVisibilityMeshType;
    host.nodes[6].type = retailVisibilitySkinType;
    host.nodes[7].type = retailVisibilityMeshType;               // shadow
    host.nodes[8].type = retailVisibilitySkyBoxType;
    host.nodes[9].type = retailVisibilityUnknownType;            // bullet manager
    host.nodes[10].type = retailVisibilityMeshType;              // impact
    host.nodes[11].type = 0x7468676c;
    host.dynamic.objects.push_back({5, 4, 7});
    host.dynamic.objects.back().vehicleNode = 5;
    host.dynamic.skyBox = 8;
    host.dynamic.bulletManager = 9;
    host.dynamic.impacts[3] = 10;
    host.dynamic.lights = {11};
    std::vector<RetailVisibilityRoot> roots{{0, 0, -1, {{0, 0, 0}, {10, 10, 10}}},
                                            {3, -1, -1, {{5000, 0, 0}, {5010, 10, 10}}},
                                            {-1, -1, 0, {{1, 1, 1}, {1, 1, 1}}},
                                            {-1, 1, -1, {{6000, 0, 0}, {6001, 1, 1}}}};
    RetailVisibilityOctTree tree(roots, 2);
    RetailVisibilityPass pass(tree);
    const auto& first = pass.update(host, {{-5, -5, -5}, {20, 20, 20}}, 16);
    std::vector<RetailVisibilityEntry> expected{0u, 1u, 2u, 5u, 6u, 5u, 7u, std::nullopt, 8u, 9u, 10u, 11u};
    require(first.renderables == expected, "original renderable order");
    require(first.created == std::vector<std::int32_t>({0}) && pass.active(0), "collision activated last");
    require(host.log.front() == "show 0" && host.log[1] == "spawn 0 16", "show then spawn update");
    host.log.clear();
    const auto& second = pass.update(host, {{4990, -5, -5}, {6020, 20, 20}}, 17);
    require(second.hidden == std::vector<std::uint32_t>({0}) && second.destroyed == std::vector<std::int32_t>({0}),
            "previous node hidden and bodies destroyed");
    require(second.created == std::vector<std::int32_t>({1}), "new collision created");
    require(second.renderables.front() == RetailVisibilityEntry{3u}, "new billboard first");
}

// OG-373: RetailCityScene over one hand-built part: SNode a (10, 0, 0) instancing mesh M, under the part's root
// and visual scene.
void syntheticCityScene() {
    CityAssets city;
    city.districts.resize(2);
    auto& scene = city.districts[0].scene;
    scene.path = "part.bdae";
    CityMesh mesh;
    mesh.name = "M";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.buffers.push_back({"material", {0, 1, 2}});
    mesh.rawBoundsCm = std::array<std::array<float, 3>, 2>{{{0, 0, 0}, {1, 1, 0}}};
    scene.meshes.push_back(mesh);
    CityNode a{};
    a.name = "a";
    a.parent = -1;
    a.translation = {10, 0, 0};
    a.rotation = {0, 0, 0, 1};
    a.scale = {1, 1, 1};
    a.geometry.push_back({"", "M", {}});
    a.instances.push_back({});
    a.instances.back().kind = 3;
    a.instances.back().geometry = 0;
    scene.nodes.push_back(a);
    scene.visualScenes.push_back({"scene", "scene", 0, 1});
    // Part 1's scene path is empty: constructScene returns NULL and loadCityPart returns.

    RetailCityScene live(city);
    bool early = false;
    try {
        live.animateCity(1, {});
    } catch (const std::logic_error&) {
        early = true;
    }
    require(early && !live.hasCityNode(), "no city node before the first constructed part");
    require(live.loadPart(0) && live.hasCityNode() && !live.loadPart(1), "part 0 creates the city node; part 1 is NULL");
    RetailCityScene::RootParent root;
    root.changed = true;
    live.animateCity(16, root);
    // city ('emty'), the part's CRootSceneNode, its visual scene, a, the mesh node.
    const auto city0 = live.cityNode();
    require(live.lastWalk().size() == 5 && city0.attached && !city0.changed && city0.absolute &&
                *city0.absolute == retailSceneIdentity,
            "the first walk recomputes the city node under the root and clears its 0x40");
    root.changed = false;
    const auto world = live.buildWorld(root);
    std::uint32_t meshNode = 0;
    for (std::uint32_t i = 0; i < world.meshBindings.size(); ++i)
        if (world.meshBindings[i].mesh)
            meshNode = i;
    const auto meshBefore = live.exportedNode(meshNode);
    require(world.roots.hiddenNodes.size() == 1 && world.roots.hiddenNodes[0] == meshNode && meshBefore.visible &&
                (meshBefore.options & 1u) && live.lightCount() == 0 && live.billboardRootCount() == 0,
            "BuildRootNodes hides the mesh root and sets option 1; SetVisibility shows it again");
    // A root whose absolute moved (0x40 set): every visible node recomputes below it, except the option-1 mesh root.
    RetailCityScene::RootParent moved;
    moved.absolute[14] = 100.f;
    moved.changed = true;
    live.animateCity(32, moved);
    const auto meshAfter = live.exportedNode(meshNode);
    const auto cityAfter = live.cityNode();
    require(live.lastWalk().size() == 5 && meshAfter.absolute && (*meshAfter.absolute)[12] == 10.f &&
                (*meshAfter.absolute)[14] == 0.f && cityAfter.absolute && (*cityAfter.absolute)[14] == 100.f,
            "the walk reaches the option-1 mesh root, whose ISceneNode::OnAnimate returns at GetOption(1)");
    // compileBatch registered the mesh: CleanParents climbs to the city node and removes it from the root.
    live.detachCompiled({meshNode});
    require(!live.cityNode().attached && !live.exportedNode(meshNode).attached,
            "CleanParents 0x2d7efd: the emptied city node leaves the root");
}

void writeBox(std::ostream& o, const RetailVisibilityBox& b);
template <class T> void writeList(std::ostream& o, const std::vector<T>& v);

// Dynamic-category scenario for the original-execution oracle: every
// updateVisibility participant, all LevelObject categories, null/invisible cases.
struct DynamicScenario {
    GraphHost host;
    std::vector<RetailVisibilityRoot> roots;
    std::vector<RetailVisibilityBox> boxes;
};
DynamicScenario dynamicScenario() {
    DynamicScenario s;
    auto& n = s.host.nodes;
    const auto add = [&](std::uint32_t type, bool visible = true) {
        n.push_back({type, {}, visible});
        return static_cast<std::uint32_t>(n.size() - 1);
    };
    const auto child = [&](std::uint32_t parent, std::uint32_t type, bool visible = true) {
        const auto c = add(type, visible);
        n[parent].children.push_back(c);
        return c;
    };
    constexpr auto mesh = retailVisibilityMeshType, skin = retailVisibilitySkinType, empty = 0x79746d65u;
    // two billboard roots with subtrees
    const auto b0 = add(empty, false);
    child(b0, mesh);
    child(child(b0, empty), skin);
    const auto b1 = add(mesh, false);
    child(b1, mesh, false);
    // object nodes
    const auto vehicleScene = add(empty);
    child(vehicleScene, skin);
    child(vehicleScene, mesh);
    const auto vehicleBody = add(mesh);
    child(vehicleBody, mesh);
    const auto shadow = add(mesh);
    const auto characterScene = add(skin);
    child(characterScene, mesh);
    const auto characterNode = add(empty);
    child(characterNode, mesh);
    const auto c816 = add(empty);
    child(c816, skin);
    const auto c896 = add(empty, false);
    const auto weapon0 = add(mesh);
    const auto weapon2 = add(empty);
    child(weapon2, mesh);
    const auto itemScene = add(mesh);
    const auto itemBillboard = add(empty);
    child(itemBillboard, mesh);
    const auto otherScene = add(empty);
    child(otherScene, mesh);
    const auto hiddenScene = add(mesh, false);
    const auto sun = add(empty);
    const auto sky = add(retailVisibilitySkyBoxType);
    child(sky, mesh);
    const auto bullets = add(retailVisibilityUnknownType);
    child(bullets, retailVisibilityUnknownType);
    const auto player20 = add(skin);
    child(player20, mesh);
    const auto player180 = add(mesh);
    const auto lock = add(mesh);
    const auto explosion = add(empty);
    child(explosion, mesh);
    const auto explosionNode = add(mesh);
    const auto blood = add(mesh);
    child(blood, skin);
    const auto impact = add(mesh);
    const auto light = add(0x7468676c);
    auto& d = s.host.dynamic;
    RetailVisibilityObject vehicle{5, vehicleScene, shadow};
    vehicle.vehicleNode = vehicleBody;
    RetailVisibilityObject character{3, characterScene};
    character.characterNode = characterNode;
    character.characterNode816 = c816;
    character.characterNode896 = c896;
    character.weaponNodes = {weapon0, std::nullopt, weapon2, std::nullopt};
    RetailVisibilityObject item{15, itemScene};
    item.itemBillboard = itemBillboard;
    RetailVisibilityObject other{7, otherScene, shadow};
    RetailVisibilityObject invisible{5, hiddenScene};
    RetailVisibilityObject absent{3};
    d.objects = {vehicle, character, item, other, invisible, absent};
    d.explosion = explosion;
    d.bloodSplash = blood;
    d.sunGlow = sun;
    d.skyBox = sky;
    d.bulletManager = bullets;
    d.playerNode20 = player20;
    d.playerNode180 = player180;
    d.lockBillboard = lock;
    d.explosionNode = explosionNode;
    d.impacts[0] = impact;
    d.impacts[5] = impact;
    d.lights = {light, light};
    s.roots = {{static_cast<std::int32_t>(b0), 0, -1, {{0, 0, 0}, {10, 10, 10}}},
               {-1, -1, 0, {{5, 5, 5}, {5, 5, 5}}},
               {static_cast<std::int32_t>(b1), -1, -1, {{100, 0, 0}, {110, 10, 10}}},
               {-1, 1, -1, {{100, 0, 0}, {101, 1, 1}}},
               {-1, -1, 1, {{105, 5, 5}, {105, 5, 5}}}};
    s.boxes = {{{-5, -5, -5}, {20, 20, 20}}, {{-5, -5, -5}, {200, 20, 20}}, {{90, -5, -5}, {200, 20, 20}},
               {{1000, 0, 0}, {2000, 1, 1}}};
    return s;
}

void writeDynamic(const std::filesystem::path& path) {
    auto s = dynamicScenario();
    std::ofstream out(path);
    out << "{\"nodes\":[";
    for (size_t i = 0; i < s.host.nodes.size(); ++i) {
        out << (i ? "," : "") << "[" << s.host.nodes[i].type << "," << s.host.nodes[i].visible << ",";
        writeList(out, s.host.nodes[i].children);
        out << "]";
    }
    out << "],\"roots\":[";
    for (size_t i = 0; i < s.roots.size(); ++i) {
        const auto& r = s.roots[i];
        out << (i ? "," : "") << "[" << r.sceneNode << "," << r.collision << "," << r.spawn << ",";
        writeBox(out, r.bounds);
        out << "]";
    }
    const auto opt = [](const std::optional<std::uint32_t>& v) { return v ? std::to_string(*v) : "-1"; };
    const auto& d = s.host.dynamic;
    out << "],\"objects\":[";
    for (size_t i = 0; i < d.objects.size(); ++i) {
        const auto& o = d.objects[i];
        out << (i ? "," : "") << "[" << o.category << "," << opt(o.sceneNode) << "," << opt(o.shadowNode) << ","
            << opt(o.itemBillboard) << "," << opt(o.vehicleNode) << "," << opt(o.characterNode) << ","
            << opt(o.characterNode816) << "," << opt(o.characterNode896);
        for (const auto& w : o.weaponNodes)
            out << "," << opt(w);
        out << "]";
    }
    out << "],\"globals\":[" << opt(d.explosion) << "," << opt(d.bloodSplash) << "," << opt(d.sunGlow) << ","
        << opt(d.skyBox) << "," << opt(d.bulletManager) << "," << opt(d.playerNode20) << ","
        << opt(d.playerNode180) << "," << opt(d.lockBillboard) << "," << opt(d.explosionNode) << "],\"impacts\":[";
    for (size_t i = 0; i < 8; ++i)
        out << (i ? "," : "") << opt(d.impacts[i]);
    out << "],\"lights\":";
    writeList(out, d.lights);
    out << ",\"passes\":[";
    RetailVisibilityOctTree tree(s.roots, 2);
    RetailVisibilityPass pass(tree);
    for (size_t i = 0; i < s.boxes.size(); ++i) {
        s.host.log.clear();
        const auto& f = pass.update(s.host, s.boxes[i], 20 + static_cast<std::uint32_t>(i));
        out << (i ? "," : "") << "{\"box\":";
        writeBox(out, s.boxes[i]);
        out << ",\"renderables\":[";
        for (size_t k = 0; k < f.renderables.size(); ++k)
            out << (k ? "," : "") << (f.renderables[k] ? std::to_string(*f.renderables[k]) : "-1");
        out << "],\"collisions\":";
        writeList(out, f.query.collisions);
        out << ",\"spawns\":";
        writeList(out, f.query.spawns);
        out << ",\"nodes\":";
        writeList(out, f.query.sceneNodes);
        out << ",\"hidden\":";
        writeList(out, f.hidden);
        out << ",\"created\":";
        writeList(out, f.created);
        out << ",\"destroyed\":";
        writeList(out, f.destroyed);
        out << "}";
    }
    out << "]}\n";
}

void syntheticFrustum() {
    RetailVisibilityCamera camera;
    camera.position = {0, 0, 0};
    camera.target = {0, 100, 0};
    const auto f = retailVisibilityFrustum(camera);
    // Far corners at y = far; x = far*tan(fov/2)*aspect.
    require(f.boundingBox.minimum[1] == 0.f && std::abs(f.boundingBox.maximum[1] - 9000.f) < 0.5f, "far depth");
    const float half = 9000.f * std::tan(camera.fovRadians * .5f);
    require(std::abs(f.boundingBox.maximum[0] - half * camera.aspect) < 1.f, "horizontal extent");
    require(std::abs(f.boundingBox.maximum[2] - half) < 1.f, "vertical extent");
    // Degenerate up (looking straight up) takes the up.X += 0.5 branch.
    camera.target = {0, 0, 100};
    const auto g = retailVisibilityFrustum(camera);
    require(std::isfinite(g.boundingBox.maximum[0]), "degenerate up branch stays finite");
}

// OG-748 (from the city's tap lock test): CSceneCollisionManager::getRayFromScreenCoordinates 0x282681.
void screenRay() {
    RetailVisibilityCamera camera;
    camera.position = {0, 500, 300};
    camera.target = {0, -100, 90};
    const auto f = retailVisibilityFrustum(camera);
    constexpr std::int32_t width = 569, height = 320;
    const auto direction = [&](std::int32_t x, std::int32_t y) {
        const auto ray = retailVisibilityRayFromScreen(f, x, y, width, height);
        require(ray[0] == camera.position, "OG-748: a screen ray starts at the camera");
        std::array<float, 3> d{};
        for (std::size_t k = 0; k < 3; ++k) d[k] = ray[1][k] - ray[0][k];
        const float length = std::hypot(d[0], d[1], d[2]);
        for (auto& v : d) v /= length;
        return d;
    };
    const float length = std::hypot(600.f, 210.f);
    const std::array<float, 3> axis{0, -600 / length, -210 / length}, up{0, -210 / length, 600 / length};
    const auto dot = [](const std::array<float, 3>& a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    require(dot(direction(width / 2, height / 2), axis) > 0.9999f, "OG-748: the middle of the screen looks along the camera");
    // Seen from +Y the camera's left is +X. The edges are half the field of view away from the axis.
    const float half = std::tan(camera.fovRadians * .5f);
    const auto left = direction(0, height / 2), top = direction(width / 2, 0);
    require(std::abs(left[0] / dot(left, axis) - half * camera.aspect) < 0.01f, "OG-748: the left edge of the screen");
    require(std::abs(dot(top, up) / dot(top, axis) - half) < 0.01f, "OG-748: the top edge of the screen");
}

struct Camera {
    std::string name;
    RetailVisibilityCamera camera;
};

std::vector<Camera> cameras(const CityAssets& city) {
    // Several deterministic cameras per retail district: at the first and the
    // middle spawn point, 6 m behind/above, looking along +X/-Y, plus a high
    // overview. Game camera constants: CameraManager(50,8000,50deg), far 9000.
    std::vector<Camera> out;
    for (size_t d = 0; d < city.districts.size(); ++d) {
        const auto& points = city.districts[d].spawnPoints;
        if (points.empty() || city.districts[d].scene.path.empty())
            continue;
        for (const size_t index : {size_t(0), points.size() / 2}) {
            const auto& p = points[index].position;
            Camera a{"d" + std::to_string(d) + "s" + std::to_string(index) + "x", {}};
            a.camera.position = {p[0] - 600.f, p[1], p[2] + 300.f};
            a.camera.target = {p[0] + 400.f, p[1], p[2] + 100.f};
            out.push_back(a);
            Camera b{"d" + std::to_string(d) + "s" + std::to_string(index) + "y", {}};
            b.camera.position = {p[0], p[1] + 600.f, p[2] + 250.f};
            b.camera.target = {p[0], p[1] - 400.f, p[2] + 120.f};
            b.camera.aspect = 800.f / 480.f;
            out.push_back(b);
        }
        const auto& p = points.back().position;
        Camera c{"d" + std::to_string(d) + "high", {}};
        c.camera.position = {p[0], p[1], p[2] + 5000.f};
        c.camera.target = {p[0] + 100.f, p[1] + 50.f, p[2]};
        c.camera.farValue = 8000.f;
        out.push_back(c);
    }
    // Straight down (|dot(dir, up)| == 1: OnRegisterSceneNode's up.X += 0.5) and a
    // rolled up vector (CameraManager::updateUpVector) over the first district.
    const auto& p = city.districts.at(2).spawnPoints.at(1).position;
    Camera v{"vertical", {}};
    v.camera.position = {p[0], p[1], p[2] + 3000.f};
    v.camera.target = {p[0], p[1], p[2]};
    out.push_back(v);
    Camera r{"rolled", {}};
    r.camera.position = {p[0] - 500.f, p[1] - 500.f, p[2] + 200.f};
    r.camera.target = {p[0], p[1], p[2] + 150.f};
    r.camera.up = {0.25f, -0.1f, 0.96f};
    r.camera.fovRadians = 60.f * (3.14159265358979323846f / 180.f);
    out.push_back(r);
    return out;
}

void writeBox(std::ostream& o, const RetailVisibilityBox& b) {
    o << "[";
    for (int i = 0; i < 3; ++i)
        o << bits(b.minimum[i]) << ",";
    for (int i = 0; i < 3; ++i)
        o << bits(b.maximum[i]) << (i < 2 ? "," : "");
    o << "]";
}
template <class T> void writeList(std::ostream& o, const std::vector<T>& v) {
    o << "[";
    for (size_t i = 0; i < v.size(); ++i)
        o << (i ? "," : "") << v[i];
    o << "]";
}

// FNV-1a over (size, values...) of: collisions, spawns, scene nodes,
// renderables (NULL = 0xffffffff), hidden, created, destroyed. Same in the oracle.
std::uint64_t digest(const RetailVisibilityFrame& f) {
    auto h = fnvBasis;
    const auto add = [&](const auto& list) {
        h = fnv(h, static_cast<std::uint32_t>(list.size()));
        for (const auto v : list)
            h = fnv(h, static_cast<std::uint32_t>(v));
    };
    add(f.query.collisions);
    add(f.query.spawns);
    add(f.query.sceneNodes);
    std::vector<std::uint32_t> renderables;
    for (const auto& entry : f.renderables)
        renderables.push_back(entry ? *entry : 0xffffffffu);
    add(renderables);
    add(f.hidden);
    add(f.created);
    add(f.destroyed);
    return h;
}

// Original-execution fixtures (port/build/reviews/OG-118 oracle; see VISIBILITY.md).
// camera name -> {frustum box digest, query digest}.
// Captured by og118_oracle.py from the original ARM code: frustum box words
// (recalculateProjectionMatrix + OnRegisterSceneNode) and the sequential
// updateVisibility passes over the reconstructed retail root list.
const std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> originalFixtures{
    {"d2s0x", {0xd91812d14234bbf7ull, 0x1e258f025eb4e5e9ull}},
    {"d2s0y", {0x49903bcdf55c4446ull, 0xc3440efcfe16f546ull}},
    {"d2s245x", {0x248e61dee6dbbc4full, 0x8d5e39d1285e81faull}},
    {"d2s245y", {0xbd0c7da92dbce3dfull, 0x303c7255e3bc3a16ull}},
    {"d2high", {0xc99a7a2efe38e071ull, 0xea25b8ac1d10f8e4ull}},
    {"d3s0x", {0x994fa1a8f7749393ull, 0x68d5fa3e2a43d844ull}},
    {"d3s0y", {0xb8e14b5dd2376749ull, 0xe0e865037d5411b1ull}},
    {"d3s214x", {0xab6fa7a670751d6bull, 0x289c8b23633bf99full}},
    {"d3s214y", {0x23d7231353131a7cull, 0x1318e27a5bbd338cull}},
    {"d3high", {0x378b932677f67dabull, 0x48b0606ad4045a11ull}},
    {"d4s0x", {0x291b6df0d4156274ull, 0x7a4ad3e077b1db1full}},
    {"d4s0y", {0x27222c6d2496da08ull, 0x31544bd29bdc076ull}},
    {"d4s289x", {0x61dfc61711466a1full, 0xcb814419c295c023ull}},
    {"d4s289y", {0x839363429874dde7ull, 0x50df710ee88a0872ull}},
    {"d4high", {0x4b0142f8f0d4eda0ull, 0x6be070fa7746d1f0ull}},
    {"d5s0x", {0x11cd4e5170a4e863ull, 0x386ac64817db4a7bull}},
    {"d5s0y", {0xe535517668faa7cfull, 0xb3978f90e8c7cb6aull}},
    {"d5s138x", {0xf86899cb51bcd8d4ull, 0xc4c958af521459b0ull}},
    {"d5s138y", {0x28553a304dfc33c4ull, 0xfc9871b41bcd4d4cull}},
    {"d5high", {0x185e0c1b00165b9full, 0x13ea5585801ee121ull}},
    {"d6s0x", {0x85958e1e520cc467ull, 0xd9e9a9b262030a9full}},
    {"d6s0y", {0x6d5b9c08637d938bull, 0x77879f39d8c8eb58ull}},
    {"d6s319x", {0x6024c3b8aa17cd57ull, 0x3293a69fa1df9a8cull}},
    {"d6s319y", {0x2e9d2d2c762eeadcull, 0x6f881d47e4bff5aeull}},
    {"d6high", {0xfebc977976a31824ull, 0x269f2395c0ad8245ull}},
    {"d7s0x", {0xfb0e623a7868efdbull, 0xdc97f66762f1790dull}},
    {"d7s0y", {0x59fb62cfbc4ed7e7ull, 0xa8b8d37fe9ff5e1cull}},
    {"d7s346x", {0xebe69b137393cdd0ull, 0xa9f10def7fb6ad86ull}},
    {"d7s346y", {0x88d4b67480658850ull, 0x9e49c369bdcd44ffull}},
    {"d7high", {0x248e450ea70b2d7dull, 0x22b6be2cbc7076aaull}},
    {"d8s0x", {0x2cd552711edccf14ull, 0xc1fd2f057fa72aaull}},
    {"d8s0y", {0xe7156a4896657defull, 0xc8021ae70b8b503eull}},
    {"d8s13x", {0xf613ee71f0777d68ull, 0xc8021ae70b8b503eull}},
    {"d8s13y", {0xe700e6a4b3b40805ull, 0x2a1c05edde53a422ull}},
    {"d8high", {0x4230e5a376f75974ull, 0xc8021ae70b8b503eull}},
    {"vertical", {0xedc6fc655fb55f2eull, 0xa0693ffcbcb2de5aull}},
    {"rolled", {0x4289cf172ad8e3b4ull, 0x438e65c425f664d2ull}},
};
// og118_dynamic.py: the four original updateVisibility passes of dynamicScenario().
const std::array<std::uint64_t, 4> originalDynamicFixtures{
    0x116f2229b70a7a5ull, 0x3dbeb48382fca2f4ull, 0x2b432f0ba97b4030ull, 0x93c335473be60a21ull};

void dynamicFixtures() {
    auto s = dynamicScenario();
    RetailVisibilityOctTree tree(s.roots, 2);
    RetailVisibilityPass pass(tree);
    for (size_t i = 0; i < s.boxes.size(); ++i)
        require(digest(pass.update(s.host, s.boxes[i], 20 + static_cast<std::uint32_t>(i))) ==
                    originalDynamicFixtures.at(i),
                "dynamic original-execution fixture " + std::to_string(i));
}

void retail(const std::filesystem::path& root, const std::filesystem::path& dump) {
    ResourceFileSystem files(root);
    const auto city = loadCityAssets(files);
    const auto world = retailVisibilityCityWorld(city);
    int billboards = 0, meshRoots = 0, collisionRoots = 0;
    for (const auto& r : world.roots.roots) {
        billboards += r.sceneNode >= 0;
        meshRoots += r.sceneNode < 0 && r.spawn < 0;
        collisionRoots += r.collision >= 0;
    }
    std::cout << "City graph " << world.graph.size() << " nodes, roots " << world.roots.roots.size() << " ("
              << meshRoots << " mesh, " << billboards << " billboard, " << world.spawnPositions.size()
              << " spawn), collision owners " << world.collisionOwners << " (" << collisionRoots
              << " roots), xrefs " << world.replacedXRefs << ", LOD groups " << world.lodGroups << ", markers removed "
              << world.removedMarkers << "/" << world.hiddenMarkers << ", lights " << world.lights.size()
              << ", assumptions: billboard bounds " << world.assumptions.billboardNodeBounds << ", stale-box risk "
              << world.assumptions.staleBoundsRisk << " (of " << world.assumptions.planeBoxCachesChangedByFinalGraph
              << " CreateStaticBodies Plane box caches that differ from the final box)\n";
    require(world.spawnPositions.size() == 3133, "all retail spawn points become roots");
    // OG-330: the staleBoundsRisk check is not vacuous: the final graph changes these cached Plane boxes, and
    // BuildRootNodes' own recomputes (0x2dbbc9) refresh every one before it reads them.
    require(world.assumptions.planeBoxCachesChangedByFinalGraph == 16 &&
                world.assumptions.staleBoundsRisk == 0,
            "16 CreateStaticBodies Plane box caches differ from the final box; none is read stale");
    RetailVisibilityOctTree tree(world.roots.roots, 20);
    std::cout << "OctTreeAABB nodes " << tree.nodeCount() << ", depth " << tree.maximumDepth() << "\n";

    std::ofstream out;
    if (!dump.empty()) {
        out.open(dump);
        out << "{\"roots\":[";
        for (size_t i = 0; i < world.roots.roots.size(); ++i) {
            const auto& r = world.roots.roots[i];
            out << (i ? "," : "") << "[" << r.sceneNode << "," << r.collision << "," << r.spawn << ",";
            writeBox(out, r.bounds);
            out << "]";
        }
        out << "],\"graph\":[";
        for (size_t i = 0; i < world.graph.size(); ++i) {
            out << (i ? "," : "") << "[" << world.graph[i].type << ",";
            writeList(out, world.graph[i].children);
            out << "]";
        }
        out << "],\"billboardNodes\":";
        writeList(out, world.roots.billboardNodes);
        out << ",\"nodeCount\":" << tree.nodeCount() << ",\"rootBox\":";
        writeBox(out, tree.bounds());
        out << ",\"cameras\":[";
    }
    // Persistent pass over the real graph; the dynamic scene is the minimal
    // original requirement (bullet manager present, no objects).
    GraphHost host;
    host.nodes.resize(world.graph.size() + 1);
    for (size_t i = 0; i < world.graph.size(); ++i) {
        host.nodes[i].type = world.graph[i].type;
        host.nodes[i].children = world.graph[i].children;
    }
    for (const auto node : world.roots.billboardNodes)
        host.nodes[node].visible = false;
    host.nodes.back().type = retailVisibilityUnknownType;
    host.dynamic.bulletManager = static_cast<std::uint32_t>(world.graph.size());
    RetailVisibilityPass pass(tree);
    const auto list = cameras(city);
    std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> observed;
    size_t index = 0, checked = 0;
    for (const auto& [name, camera] : list) {
        const auto frustum = retailVisibilityFrustum(camera);
        host.log.clear();
        const auto& frame = pass.update(host, frustum.boundingBox, 16);
        auto boxHash = fnvBasis;
        for (int i = 0; i < 3; ++i)
            boxHash = fnv(boxHash, bits(frustum.boundingBox.minimum[i]));
        for (int i = 0; i < 3; ++i)
            boxHash = fnv(boxHash, bits(frustum.boundingBox.maximum[i]));
        observed[name] = {boxHash, digest(frame)};
        std::cout << std::left << std::setw(12) << name << " box " << std::hex << boxHash << " query "
                  << digest(frame) << std::dec << " collisions " << frame.query.collisions.size() << " spawns "
                  << frame.query.spawns.size() << " billboards " << frame.query.sceneNodes.size() << " renderables "
                  << frame.renderables.size() << " hidden " << frame.hidden.size() << " created "
                  << frame.created.size() << " destroyed " << frame.destroyed.size() << "\n";
        if (const auto fixture = originalFixtures.find(name); fixture != originalFixtures.end()) {
            require(fixture->second == observed[name], "original-execution fixture mismatch for " + name);
            ++checked;
        }
        if (out) {
            const auto& c = camera;
            out << (index++ ? "," : "") << "{\"name\":\"" << name << "\",\"camera\":[" << bits(c.position[0]) << ","
                << bits(c.position[1]) << "," << bits(c.position[2]) << "," << bits(c.target[0]) << ","
                << bits(c.target[1]) << "," << bits(c.target[2]) << "," << bits(c.up[0]) << "," << bits(c.up[1])
                << "," << bits(c.up[2]) << "," << bits(c.fovRadians) << "," << bits(c.aspect) << ","
                << bits(c.nearValue) << "," << bits(c.farValue) << "],\"box\":";
            writeBox(out, frustum.boundingBox);
            out << ",\"planes\":[";
            for (size_t p = 0; p < 6; ++p)
                for (size_t k = 0; k < 4; ++k)
                    out << (p || k ? "," : "") << bits(frustum.planes[p][k]);
            out << "],\"collisions\":";
            writeList(out, frame.query.collisions);
            out << ",\"spawns\":";
            writeList(out, frame.query.spawns);
            out << ",\"nodes\":";
            writeList(out, frame.query.sceneNodes);
            out << ",\"hidden\":";
            writeList(out, frame.hidden);
            out << ",\"created\":";
            writeList(out, frame.created);
            out << ",\"destroyed\":";
            writeList(out, frame.destroyed);
            out << ",\"renderables\":[";
            for (size_t i = 0; i < frame.renderables.size(); ++i)
                out << (i ? "," : "") << (frame.renderables[i] ? std::to_string(*frame.renderables[i]) : "-1");
            out << "]}";
        }
    }
    if (out)
        out << "]}\n";
    std::cout << "Cameras " << list.size() << ", original fixtures checked " << checked << "/"
              << originalFixtures.size() << "\n";
    require(checked == originalFixtures.size(), "every original fixture camera was evaluated");

    // OG-373: the live city scene (RetailCityScene). Load step 3 one part per GSLoading update with a root walk
    // between them, the step-4 build (equal to the one-shot reconstruction), then walks over the city node, the
    // step-4 lights and the billboard roots with the last camera's updateVisibility state.
    RetailCityScene scene(city);
    RetailCityScene::RootParent rootParent;
    rootParent.changed = true; // the root's first walk (flags 0x240)
    std::uint32_t time = 0;
    for (size_t part = 0; part < city.districts.size(); ++part) {
        scene.loadPart(part);
        if (scene.hasCityNode()) {
            scene.animateCity(time += 16, rootParent);
            rootParent.changed = false;
        }
    }
    bool reordered = false;
    try {
        scene.loadPart(0);
    } catch (const std::logic_error&) {
        reordered = true;
    }
    require(reordered, "loadCityPart runs once per part, in cityparts.array order");
    const auto built = scene.buildWorld(rootParent);
    bool same = built.graph.size() == world.graph.size() && built.roots.roots.size() == world.roots.roots.size() &&
                built.lights.size() == world.lights.size() && built.roots.billboardNodes == world.roots.billboardNodes;
    for (size_t i = 0; same && i < world.graph.size(); ++i)
        same = built.graph[i].type == world.graph[i].type && built.graph[i].children == world.graph[i].children &&
               built.graph[i].transformedBounds.minimum == world.graph[i].transformedBounds.minimum &&
               built.graph[i].transformedBounds.maximum == world.graph[i].transformedBounds.maximum;
    require(same && built.assumptions.staleBoundsRisk == 0, "the incremental build equals the one-shot one");
    require(scene.lightCount() == world.lights.size() &&
                scene.billboardRootCount() == world.roots.billboardNodes.size(),
            "load step 4 moves every light and every billboard root to the root");
    scene.animateCity(time += 16, rootParent);
    const auto cityWalk = scene.lastWalk().size();
    std::size_t meshRootsSkipped = 0, partRoots = 0;
    for (const auto node : scene.lastWalk()) {
        const auto state = scene.exportedNode(node);
        meshRootsSkipped += (state.options & 1u) != 0;
        partRoots += state.rootTime && *state.rootTime == time; // CRootSceneNode::OnAnimate's +0x1dc
    }
    require(partRoots > 0 && meshRootsSkipped > 0, "the city walk reaches the parts' roots and the option-1 roots");
    std::size_t knownLights = 0;
    for (size_t i = 0; i < scene.lightCount(); ++i) {
        scene.animateLight(i, time, rootParent);
        const auto light = scene.lightNode(i);
        require(light.attached && !light.changed, "a step-4 light is a root child; OnAnimate clears its 0x40");
        knownLights += light.absolute.has_value();
    }
    // OG-396: santa_monica.bdae's SCollada+44 SLight rows field by field (CityLight), and the step-4 lights' collada::
    // CLightSceneNode words (ctor 0x2a00f1). The expected words are og396_light_ctor.py's rows 0 and 1 (the original
    // ctor under unicorn over these two rows).
    {
        const CityScene* santaMonica = nullptr;
        for (const auto& district : city.districts)
            if (district.scene.path.find("santa_monica.bdae") != std::string::npos)
                santaMonica = &district.scene;
        require(santaMonica && santaMonica->lights.size() == 2, "OG-396: santa_monica.bdae has two SLight rows");
        const auto& direct = santaMonica->lights[0];
        const auto& ambient = santaMonica->lights[1];
        require(direct.uid == "Direct01-light" && direct.name.empty() && direct.kind == 3 &&
                    direct.colour == std::array<std::uint8_t, 4>{255, 207, 181, 255} &&
                    direct.intensityBits == 0x3f800000u && !direct.parameterBits,
                "OG-396: SLight row 0 (+0 uid, +4 name, +8 kind 3, +0xc colour, +0x10 1.0, +0x14 NULL)");
        require(ambient.uid == "ambient-environment-light" && ambient.name == "Ambient" && ambient.kind == 0 &&
                    ambient.colour == std::array<std::uint8_t, 4>{124, 130, 160, 255} &&
                    ambient.intensityBits == 0x3f800000u && !ambient.parameterBits,
                "OG-396: SLight row 1 (kind 0)");
        require(santaMonica->findLight("ambient-environment-light") == &ambient && !santaMonica->findLight("Ambient"),
                "OG-396: getLight matches the +0 uid, not the +4 name");
        require(scene.lightCount() == 2, "OG-396: two step-4 lights");
        const auto colour = [](const std::array<float, 4>& c) {
            return std::array<std::uint32_t, 4>{bits(c[0]), bits(c[1]), bits(c[2]), bits(c[3])};
        };
        const std::array<std::uint32_t, 4> zero{0, 0, 0, 0}, ctorAmbient{0, 0, 0, 0x3f800000u};
        // getSceneNodesFromType's preorder lists the ambient light's node first.
        const auto& d = scene.lightState(1);
        require(d.lightData.type == 2 &&
                    colour(d.lightData.diffuse) ==
                        std::array<std::uint32_t, 4>{0x3f800000u, 0x3f4fcfd1u, 0x3f35b5b6u, 0x3f800000u} &&
                    colour(d.lightData.specular) == colour(d.lightData.diffuse) &&
                    colour(d.lightData.ambient) == ctorAmbient && d.lightData.radius == 100.f &&
                    d.automaticCulling == 0 && d.box.minimum == std::array<float, 3>{0, 0, 0} &&
                    d.box.maximum == std::array<float, 3>{0, 0, 0},
                "OG-396: light 1 is Direct01-light: Type 2, Diffuse = Specular = colour / 255, BBox 0, EAC_OFF");
        const auto& a = scene.lightState(0);
        require(a.lightData.type == 3 &&
                    colour(a.lightData.ambient) ==
                        std::array<std::uint32_t, 4>{0x3ef8f8fau, 0x3f028283u, 0x3f20a0a1u, 0x3f800000u} &&
                    colour(a.lightData.diffuse) == zero && colour(a.lightData.specular) == zero &&
                    a.automaticCulling == 1 && a.box.minimum == std::array<float, 3>{-0.5f, -0.5f, -0.5f} &&
                    a.box.maximum == std::array<float, 3>{0.5f, 0.5f, 0.5f},
                "OG-396: light 0 is ambient-environment-light: Type 3, Ambient = colour / 255, the base ctor's "
                "doLightRecalc box +-0.5, EAC_BOX");
    }
    const RetailVisibilityCamera camera = list.back().camera;
    std::size_t shown = 0, ran = 0;
    for (size_t i = 0; i < scene.billboardRootCount(); ++i) {
        const auto node = scene.billboardRootNode(i);
        shown += host.visible(node);
        scene.animateBillboardRoot(i, time, rootParent, host, [&] {
            RetailCityScene::BillboardCamera view;
            view.position = camera.position;
            view.target = camera.target;
            return view;
        });
        const auto state = scene.exportedNode(node);
        if (state.rootTime && *state.rootTime == time) {
            ++ran;
            require(state.absolute.has_value(), "a visible billboard root's CRootSceneNode::OnAnimate stores +0x24");
        }
    }
    std::cout << "RetailCityScene: city walk " << cityWalk << " nodes (" << meshRootsSkipped
              << " option-1 roots), lights " << scene.lightCount() << " (" << knownLights
              << " with a known +0x24), billboard roots " << scene.billboardRootCount()
              << " (" << shown << " shown, " << ran << " animated)\n";
    require(ran == shown, "every shown billboard root runs CRootSceneNode::OnAnimate; hidden ones store the time");
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        for (const auto& [name, test] : std::vector<std::pair<const char*, void (*)()>>{
                 {"tree", syntheticTree}, {"frustum", syntheticFrustum}, {"screen ray", screenRay}, {"pass", syntheticPass},
                 {"dynamic", dynamicFixtures}, {"cityScene", syntheticCityScene}}) {
            try {
                test();
            } catch (const std::exception& error) {
                throw std::runtime_error(std::string(name) + ": " + error.what());
            }
        }
        std::cout << "Synthetic visibility checks passed.\n";
        std::filesystem::path assets, dump;
        for (int i = 1; i + 1 < argc; ++i) {
            if (std::wstring(argv[i]) == L"--assets")
                assets = argv[i + 1];
            if (std::wstring(argv[i]) == L"--dump")
                dump = argv[i + 1];
            if (std::wstring(argv[i]) == L"--dump-dynamic")
                writeDynamic(argv[i + 1]);
        }
        if (!assets.empty())
            retail(assets, dump);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
