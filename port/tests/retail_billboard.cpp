// OG-139 billboard scene nodes: native contracts, original-execution fixtures and
// the retail inventory. `--dump <file>` writes the inputs and native results the
// original-execution oracle (BILLBOARD.md) replays; `--assets <dir>` adds the
// retail inventory and the city billboard roots.
#include "retail_billboard.h"
#include "retail_visibility.h"
#include "filesystem.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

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

// Deterministic generator for the synthetic corpus (the oracle reads the dump,
// not this generator).
struct Lcg {
    std::uint64_t state = 0x139139139ull;
    std::uint32_t next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::uint32_t>(state >> 33);
    }
    float range(float low, float high) { return low + (high - low) * (next() % 100000) / 100000.f; }
};

using Words = std::vector<std::uint32_t>;
void put(Words& w, float v) { w.push_back(bits(v)); }
void put(Words& w, const RetailBillboardPoint& p) {
    for (float v : p)
        put(w, v);
}
void put(Words& w, const RetailSceneQuaternion& q) {
    for (float v : q)
        put(w, v);
}
void put(Words& w, const RetailBillboardBox& b) {
    for (const auto& p : b)
        for (float v : p)
            put(w, v);
}
std::uint64_t digest(const Words& w) {
    auto h = fnvBasis;
    h = fnv(h, static_cast<std::uint32_t>(w.size()));
    for (auto v : w)
        h = fnv(h, v);
    return h;
}
void writeWords(std::ostream& o, const Words& w) {
    o << "[";
    for (size_t i = 0; i < w.size(); ++i)
        o << (i ? "," : "") << w[i];
    o << "]";
}

// Material words in original SMaterial order: word0, type, texture id x4 (0/1/2),
// flags40, color48, color52, color56, color84, dirty.
void putMaterial(Words& w, const RetailBillboardMaterial& m) {
    w.push_back(m.state.vertexColorControl);
    w.push_back(m.type);
    for (auto t : m.textures)
        w.push_back(static_cast<std::uint32_t>(t));
    w.push_back(m.state.flags);
    w.push_back(m.state.ambient);
    w.push_back(m.state.emissive);
    w.push_back(m.state.specular);
    w.push_back(m.state.diffuse);
    w.push_back(m.state.dirtyFlags);
}

// ---------------------------------------------------------------------------
// irr::scene::CBillboardSceneNode corpus. Each case: ctor inputs, setter ops,
// render inputs; outputs: size, box, material, vertices, indices, render flags.
struct IrrCase {
    std::array<float, 2> ctorSize{};
    std::uint32_t top = 0, bottom = 0;
    Words ops; // opcode stream: 1 texture(layer,id) 2 type 3 flag(flag,value) 4 size(w,h) 5 color(c) 6 color(t,b)
    RetailBillboardPoint position{}, camera{}, target{}, up{0, 0, 1};
    RetailSceneQuaternion rotation{0, 0, 0, 1};
    bool draw = true;
};
Words runIrr(const IrrCase& c) {
    RetailIrrBillboard node(c.ctorSize, c.top, c.bottom);
    for (size_t i = 0; i < c.ops.size();) {
        const auto op = c.ops[i++];
        if (op == 1) {
            node.material().setTexture(c.ops[i], c.ops[i + 1]);
            i += 2;
        } else if (op == 2) {
            node.material().setType(c.ops[i++]);
        } else if (op == 3) {
            node.material().state.setFlag(c.ops[i], c.ops[i + 1] != 0);
            i += 2;
        } else if (op == 4) {
            node.setSize({fromBits(c.ops[i]), fromBits(c.ops[i + 1])});
            i += 2;
        } else if (op == 5) {
            node.setColor(c.ops[i++]);
        } else if (op == 6) {
            node.setColor(c.ops[i], c.ops[i + 1]);
            i += 2;
        } else {
            throw std::runtime_error("bad irr op");
        }
    }
    const auto result = node.render({c.position, c.rotation, c.camera, c.target, c.up, c.draw});
    Words w;
    put(w, node.size()[0]);
    put(w, node.size()[1]);
    put(w, node.boundingBox());
    putMaterial(w, node.material());
    for (const auto& v : node.vertices()) {
        put(w, v.position);
        put(w, v.normal);
        w.push_back(v.color);
        put(w, v.texture[0]);
        put(w, v.texture[1]);
    }
    for (auto index : node.indices())
        w.push_back(index);
    w.push_back(result.drawn);
    const auto [top, bottom] = node.color();
    w.push_back(top);
    w.push_back(bottom);
    return w;
}
Words sunGlowOps() { // GS3DStuff loading case 8: add-glow.tga, type 13, flags off, size 2048
    return {1, 0, 1, 2, 13, 3, 2, 0, 3, 128, 0, 3, 256, 0, 3, 512, 0, 4, bits(2048.f), bits(2048.f)};
}
Words skySunOps() { // CustomSkyBoxSceneNode ctor: add-sun.tga, type 13, flag4 on, size 1024
    return {1, 0, 2, 2, 13, 3, 4, 1, 3, 2, 0, 3, 128, 0, 3, 256, 0, 3, 512, 0, 4, bits(1024.f), bits(1024.f)};
}
std::vector<IrrCase> irrCorpus() {
    std::vector<IrrCase> out;
    Lcg r;
    for (int i = 0; i < 96; ++i) {
        IrrCase c;
        c.ctorSize = i % 2 ? std::array<float, 2>{10.f, 10.f} : std::array<float, 2>{r.range(-50, 300), r.range(0, 300)};
        if (i % 11 == 3)
            c.ctorSize = {0.f, 0.f};
        c.top = r.next();
        c.bottom = r.next();
        if (i % 4 == 0)
            c.ops = sunGlowOps();
        else if (i % 4 == 1)
            c.ops = skySunOps();
        else
            c.ops = {2, r.next() % 20, 3, 1u << (r.next() % 12), r.next() % 2, 4, bits(r.range(-10, 3000)),
                     bits(i % 7 == 0 ? 0.f : r.range(0, 3000)), 1, r.next() % 5, 1 + r.next() % 2, 5, r.next()};
        if (i % 3 == 0)
            c.ops.insert(c.ops.end(), {6, r.next(), r.next()});
        c.position = {r.range(-9000, 9000), r.range(-9000, 9000), r.range(-500, 2000)};
        c.camera = {r.range(-9000, 9000), r.range(-9000, 9000), r.range(-500, 2000)};
        c.target = {r.range(-9000, 9000), r.range(-9000, 9000), r.range(-500, 2000)};
        if (i % 5 == 2)
            c.up = {r.range(-1, 1), r.range(-1, 1), r.range(-1, 1)};
        if (i % 13 == 4) { // up parallel to view: horizontal length 0 fallback
            c.target = {c.camera[0], c.camera[1], c.camera[2] + 500.f};
            c.up = {0, 0, 1};
        }
        if (i % 17 == 5)
            c.target = c.camera; // zero view
        if (i % 2 == 0) {
            const auto q = retailSceneNormalizeQuaternion({r.range(-1, 1), r.range(-1, 1), r.range(-1, 1), r.range(-1, 1)});
            c.rotation = q;
        }
        c.draw = i % 6 != 1;
        out.push_back(c);
    }
    return out;
}

// ---------------------------------------------------------------------------
// CustomBillboardSceneNode op stream: 1 visible(v) 2 parent(id) 3 length(L,hasClip,clip)
// 4 offsetZ(z) 5 activate 6 animate(time, camera3, target3, parent3).
struct CustomCase {
    Words ops;
};
Words runCustom(const CustomCase& c) {
    RetailCustomBillboard node;
    Words w;
    const auto state = [&] {
        w.push_back(node.visible());
        w.push_back(static_cast<std::uint32_t>(node.parent()));
        w.push_back(node.active());
        w.push_back(node.loops());
        w.push_back(node.time());
        w.push_back(node.length());
        w.push_back(node.lastTime());
        w.push_back(static_cast<std::uint32_t>(node.offsetZ()));
    };
    state();
    for (size_t i = 0; i < c.ops.size();) {
        const auto op = c.ops[i++];
        if (op == 1) {
            node.setVisible(c.ops[i++] != 0);
        } else if (op == 2) {
            node.setParent(c.ops[i++]);
        } else if (op == 3) {
            node.setLength(c.ops[i], c.ops[i + 1] ? std::optional<std::uint32_t>(c.ops[i + 2]) : std::nullopt);
            i += 3;
        } else if (op == 4) {
            node.setParentOffsetZ(static_cast<int>(c.ops[i++]));
        } else if (op == 5) {
            node.activateAnimation();
        } else if (op == 6) {
            RetailCustomBillboard::AnimateInput in;
            in.time = c.ops[i++];
            for (auto* p : {&in.cameraPosition, &in.cameraTarget, &in.parentPosition})
                for (auto& v : *p)
                    v = fromBits(c.ops[i++]);
            const auto result = node.onAnimate(in);
            w.push_back(result.ran);
            if (result.ran) {
                put(w, result.rotation);
                w.push_back(result.position.has_value());
                if (result.position)
                    put(w, *result.position);
                w.push_back(result.rootAnimateTime);
            }
        } else {
            throw std::runtime_error("bad custom op");
        }
        state();
    }
    return w;
}
CustomCase customCorpus() {
    CustomCase c;
    Lcg r;
    r.state = 0x5151;
    auto animate = [&](std::uint32_t time, bool degenerate = false) {
        c.ops.push_back(6);
        c.ops.push_back(time);
        RetailBillboardPoint camera{r.range(-9000, 9000), r.range(-9000, 9000), r.range(0, 3000)};
        RetailBillboardPoint target{r.range(-9000, 9000), r.range(-9000, 9000), r.range(0, 3000)};
        if (degenerate)
            target = {camera[0], camera[1], camera[2] - 100.f}; // straight down: forward zero
        for (const auto& p : {camera, target, RetailBillboardPoint{r.range(-9000, 9000), r.range(-9000, 9000), r.range(0, 900)}})
            for (float v : p)
                c.ops.push_back(bits(v));
    };
    std::uint32_t t = 1000;
    animate(t += 33);                // invisible: only the time
    c.ops.insert(c.ops.end(), {1, 1});
    animate(t += 33);                // visible, no parent
    animate(t += 16, true);
    c.ops.insert(c.ops.end(), {3, 1000, 0, 0, 4, 100, 2, 7});
    for (int i = 0; i < 40; ++i)
        animate(t += 16 + r.next() % 40);
    c.ops.insert(c.ops.end(), {2, 7, 5, 3, 500, 1, 250});
    for (int i = 0; i < 30; ++i)
        animate(t += 16 + r.next() % 40);
    c.ops.insert(c.ops.end(), {2, 9, 4, static_cast<std::uint32_t>(-40)});
    for (int i = 0; i < 20; ++i)
        animate(t += 16 + r.next() % 40);
    c.ops.insert(c.ops.end(), {2, 0});
    animate(t += 20);
    c.ops.insert(c.ops.end(), {1, 1});
    animate(t - 5000u); // time going backwards wraps the clock
    animate(t += 20);
    return c;
}

// ---------------------------------------------------------------------------
// Lock::Lock material sequence over a small tree (root billboard without materials).
Words runLockTree() {
    RetailBillboardMaterialNode root, mesh, empty, skin, deep;
    root.type = 0x72656164;
    mesh.type = 0x6d656164;
    mesh.materials.resize(1);
    empty.type = 0x79746d65;
    skin.type = 0x73656164;
    skin.materials.resize(2);
    deep.type = 0x6d656164;
    deep.materials.resize(1);
    root.children = {&mesh, &empty};
    empty.children = {&skin};
    mesh.children = {&deep}; // setColor stops at the first mesh: deep keeps its color
    retailCustomBillboardSetChildrenMaterialType(root, 14);
    retailCustomBillboardSetChildrenMaterialFlag(root, 128, false);
    retailCustomBillboardSetChildrenMaterialFlag(root, 256, false);
    retailCustomBillboardSetChildrenMaterialFlag(root, 512, false);
    retailCustomBillboardSetChildrenMaterialFlag(root, 2, false);
    retailCustomBillboardSetColor(root, 0x80ff20c0u);
    retailCustomBillboardSetColor(root, 0x80ff20c0u);
    retailCustomBillboardSetColor(root, 0x00ffffffu);
    Words w;
    for (auto* n : {&mesh, &skin, &deep})
        for (const auto& m : n->materials)
            putMaterial(w, m);
    return w;
}

// Original-execution digests (BILLBOARD.md oracle; filled from its output).
const std::map<std::string, std::uint64_t> originalFixtures{
#include "retail_billboard_fixtures.inc"
};

bool recording = false; // --dump: print digests instead of requiring fixtures

void checkFixture(const std::string& name, const Words& words, size_t& checked) {
    if (recording) {
        std::cout << "native digest " << name << " " << std::hex << digest(words) << std::dec << " ("
                  << words.size() << " words)\n";
        return;
    }
    const auto found = originalFixtures.find(name);
    require(found != originalFixtures.end(), "missing original fixture " + name);
    std::ostringstream text;
    text << std::hex << digest(words);
    require(found->second == digest(words), "original-execution fixture mismatch for " + name + " (native " + text.str() + ")");
    ++checked;
}

void contracts() {
    RetailCustomBillboard custom;
    require(!custom.visible() && custom.parent() == 0, "ctor setParent(NULL) hides");
    custom.setParent(5);
    require(custom.visible() && custom.active(), "new parent shows and arms");
    custom.setVisible(false);
    custom.setParent(5);
    require(!custom.visible(), "same parent changes nothing");
    custom.setParent(0);
    require(!custom.visible() && custom.parent() == 0, "NULL parent hides");
    custom.setLength(1000, 250u);
    require(custom.length() == 250, "timeline clip length wins");
    custom.setLength(1000);
    require(custom.length() == 1000, "plain length");
    require(RetailCustomBillboard::boundingBox() == retailEmptySceneNodeBox, "CEmptySceneNode box");
    const auto q = retailCustomBillboardRotation({0, 0, 0}, {0, 100, 0});
    require(q[0] == 0.f && q[1] == 0.f && q[2] == 0.f && q[3] == 1.f, "camera along +Y is identity");

    RetailIrrBillboard irr({0.f, 6.f}, 1, 2);
    require(irr.size()[0] == 1.f && irr.size()[1] == 6.f, "zero width becomes 1");
    require(irr.boundingBox()[1][0] == 1.f && irr.boundingBox()[0][0] == -1.f, "box from supplied size");
    require(irr.color() == std::make_pair(1u, 2u), "top/bottom colors");
    require(irr.vertices()[0].color == 2 && irr.vertices()[1].color == 1, "vertex colors");
    require(irr.material().type == 0 && irr.material().state.flags == 0x387, "default SMaterial");
    irr.material().setType(13);
    require(irr.material().state.dirtyFlags == (0xfcu | 1u), "type dirties mask1");
}

void synthetic(std::ostream* dump, size_t& checked) {
    const auto irr = irrCorpus();
    Words irrAll;
    for (const auto& c : irr) {
        const auto w = runIrr(c);
        irrAll.insert(irrAll.end(), w.begin(), w.end());
    }
    checkFixture("irr", irrAll, checked);
    const auto custom = customCorpus();
    const auto customWords = runCustom(custom);
    checkFixture("custom", customWords, checked);
    const auto lock = runLockTree();
    checkFixture("lock", lock, checked);
    if (dump) {
        auto& o = *dump;
        o << "\"irr\":[";
        for (size_t i = 0; i < irr.size(); ++i) {
            const auto& c = irr[i];
            Words in{bits(c.ctorSize[0]), bits(c.ctorSize[1]), c.top, c.bottom};
            for (const auto* p : {&c.position, &c.camera, &c.target, &c.up})
                for (float v : *p)
                    put(in, v);
            put(in, c.rotation);
            in.push_back(c.draw);
            o << (i ? "," : "") << "{\"in\":";
            writeWords(o, in);
            o << ",\"ops\":";
            writeWords(o, c.ops);
            o << ",\"out\":";
            writeWords(o, runIrr(c));
            o << "}";
        }
        o << "],\"custom\":{\"ops\":";
        writeWords(o, custom.ops);
        o << ",\"out\":";
        writeWords(o, customWords);
        o << "},\"lock\":";
        writeWords(o, lock);
    }
}

// ---------------------------------------------------------------------------
// Same 37 cameras as retail_visibility_assets (tests/retail_visibility.cpp).
struct Camera {
    std::string name;
    RetailVisibilityCamera camera;
};
std::vector<Camera> cameras(const CityAssets& city) {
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

std::string folded(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

void retail(const std::filesystem::path& root, std::ostream* dump, size_t& checked) {
    ResourceFileSystem files(root);
    // Inventory: every retail .bdae, SNode+76 (createBillboard selector) and the
    // `billboard` user property as GS3DStuff::getProperty + atoi reads it.
    size_t scenes = 0, failed = 0, snodes = 0, selector = 0, propertyNodes = 0, anySpelling = 0;
    std::map<std::string, size_t> perFile;
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(root))
        if (entry.is_regular_file() && folded(entry.path().extension().string()) == ".bdae")
            names.push_back(entry.path().filename().string());
    std::sort(names.begin(), names.end());
    std::map<std::string, std::vector<CityNode>> nodesByFile;
    for (const auto& name : names) {
        CityScene scene;
        try {
            scene = loadCityScene(files, name);
        } catch (const std::exception& error) {
            ++failed;
            std::cout << "inventory: " << name << " not decoded: " << error.what() << "\n";
            continue;
        }
        ++scenes;
        for (const auto& node : scene.nodes) {
            ++snodes;
            selector += node.factorySelector != 0;
            anySpelling += folded(node.userProperties).find("billboard") != std::string::npos;
            const auto value = retailVisibilityProperty(node.userProperties, "billboard");
            if (value && std::atoi(value->c_str()) == 1) {
                ++propertyNodes;
                ++perFile[name];
            }
        }
        nodesByFile[name] = scene.nodes;
    }
    std::cout << "inventory: " << names.size() << " bdae, " << scenes << " decoded, " << failed << " failed, "
              << snodes << " SNodes, SNode+76 nonzero " << selector << ", billboard=1 nodes " << propertyNodes
              << ", any 'billboard' spelling " << anySpelling << "\n";
    for (const auto& [name, count] : perFile)
        std::cout << "  billboard=1 " << name << " " << count << "\n";
    require(failed == 0, "every retail bdae decodes");
    require(selector == 0, "no retail SNode selects collada::CBillboardSceneNode");
    // CCarFactory::createNode 0x30a6a1 path: the 21 vehicle models.
    std::set<std::string> models;
    for (const auto& vehicle : loadCityVehicleMetatypes(files))
        models.insert(vehicle.model);
    const auto city = loadCityAssets(files);
    for (const auto& district : city.districts)
        for (const auto& vehicle : district.vehicles)
            models.insert(vehicle.model);
    size_t vehicleSpellings = 0;
    for (const auto& model : models) {
        const auto scene = loadCityScene(files, model);
        for (const auto& node : scene.nodes)
            vehicleSpellings += folded(node.userProperties).find("billboard") != std::string::npos;
    }
    std::cout << "CarFactory models " << models.size() << ", nodes naming 'billboard' " << vehicleSpellings << "\n";
    require(models.size() == 21 && vehicleSpellings == 0, "no retail vehicle uses the CarFactory billboard path");

    // City billboard roots: getTransformedBoundingBox of the CEmptySceneNode box.
    const auto world = retailVisibilityCityWorld(city);
    require(world.assumptions.billboardNodeBounds == 0, "no assumed billboard bounds");
    std::map<std::uint32_t, const RetailVisibilityRoot*> rootByNode;
    for (const auto& r : world.roots.roots)
        if (r.sceneNode >= 0)
            rootByNode[static_cast<std::uint32_t>(r.sceneNode)] = &r;
    Words boxes;
    size_t custom = 0;
    for (const auto& b : world.billboardRoots) {
        custom += b.customBillboard;
        const auto box = retailBillboardTransformedBox(b.absolute);
        const auto found = rootByNode.find(b.node);
        require(found != rootByNode.end(), "billboard root in the root list");
        require(found->second->bounds.minimum == box[0] && found->second->bounds.maximum == box[1],
                "visibility root uses the billboard box");
        for (float v : b.absolute)
            put(boxes, v);
        put(boxes, box);
    }
    std::cout << "city billboard roots " << world.billboardRoots.size() << " (" << custom
              << " CustomBillboardSceneNode)\n";
    require(world.billboardRoots.size() == 801 && custom == 801, "801 CGameFactory billboard roots");
    checkFixture("cityBounds", boxes, checked);

    // Per-camera orientation of every visible city billboard (OnAnimate depends
    // only on the camera), and the two irr billboards rendered from each camera.
    const auto list = cameras(city);
    Words orientation, irrCamera;
    for (const auto& [name, camera] : list) {
        RetailCustomBillboard node;
        node.setVisible(true); // updateVisibility shows a billboard root in the frustum
        RetailCustomBillboard::AnimateInput in;
        in.time = 16;
        in.cameraPosition = camera.position;
        in.cameraTarget = camera.target;
        const auto result = node.onAnimate(in);
        put(orientation, result.rotation);
        for (int config = 0; config < 2; ++config) {
            IrrCase c;
            c.ctorSize = {10.f, 10.f};
            c.top = c.bottom = 0xffffffffu;
            c.ops = config ? skySunOps() : sunGlowOps();
            const auto direction = retailSceneNormalizeVector({0.3f, -0.5f, 0.8f});
            c.position = {camera.position[0] + direction[0] * 1000.f, camera.position[1] + direction[1] * 1000.f,
                          camera.position[2] + direction[2] * 1000.f};
            c.camera = camera.position;
            c.target = camera.target;
            c.up = camera.up;
            c.draw = config == 0; // sky box renders its sun with render(0)
            const auto w = runIrr(c);
            irrCamera.insert(irrCamera.end(), w.begin(), w.end());
        }
    }
    std::cout << "cameras " << list.size() << ": billboard orientation and sun quads computed\n";
    checkFixture("cameraOrientation", orientation, checked);
    checkFixture("cameraIrr", irrCamera, checked);
    if (dump) {
        auto& o = *dump;
        o << ",\"cityRoots\":";
        writeWords(o, boxes);
        o << ",\"cameras\":[";
        for (size_t i = 0; i < list.size(); ++i) {
            const auto& c = list[i].camera;
            Words w;
            put(w, c.position);
            put(w, c.target);
            put(w, c.up);
            o << (i ? "," : "") << "{\"name\":\"" << list[i].name << "\",\"camera\":";
            writeWords(o, w);
            o << "}";
        }
        o << "],\"orientation\":";
        writeWords(o, orientation);
        o << ",\"cameraIrr\":";
        writeWords(o, irrCamera);
    }
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        std::filesystem::path assets, dumpPath;
        for (int i = 1; i + 1 < argc; ++i) {
            if (std::wstring(argv[i]) == L"--assets")
                assets = argv[i + 1];
            if (std::wstring(argv[i]) == L"--dump")
                dumpPath = argv[i + 1];
        }
        std::ofstream dumpFile;
        std::ostream* dump = nullptr;
        if (!dumpPath.empty()) {
            dumpFile.open(dumpPath);
            dump = &dumpFile;
            recording = true;
            dumpFile << "{";
        }
        contracts();
        size_t checked = 0;
        synthetic(dump, checked);
        std::cout << "Synthetic billboard checks passed (" << checked << " original fixtures).\n";
        if (!assets.empty())
            retail(assets, dump, checked);
        if (dump)
            dumpFile << "}\n";
        std::cout << "Original fixtures checked " << checked << "\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
