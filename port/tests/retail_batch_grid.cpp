#include "retail_batch_grid.h"
#include "city_assets.h"
#include "filesystem.h"
#include "retail_visibility.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

void require(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}

std::uint64_t fnv(std::uint64_t h, std::uint64_t v, int bytes = 4) {
    for (int i = 0; i < bytes; ++i) h = (h ^ ((v >> (8 * i)) & 0xff)) * 0x100000001b3ull;
    return h;
}
std::uint32_t bits(float f) { std::uint32_t b; std::memcpy(&b, &f, 4); return b; }
std::uint64_t boxHash(std::uint64_t h, const RetailBatchBox& b) {
    for (const auto v : b.minimum) h = fnv(h, bits(v));
    for (const auto v : b.maximum) h = fnv(h, bits(v));
    return h;
}
std::uint64_t materialHash(std::uint64_t h, const RetailBatchMaterial& m) {
    for (const auto w : {m.word0, m.type, m.texture[0], m.texture[1], m.texture[2], m.texture[3], m.flags, m.word2c,
                         m.ambient, m.emissive, m.specular, m.word3c, m.word40, m.words44[0], m.words44[1],
                         m.words44[2], m.words44[3], m.diffuse, m.dirty})
        h = fnv(h, w);
    return h;
}

// Digest of everything batch construction produces (compared with original execution).
std::uint64_t constructionDigest(const RetailBatchGrid& grid) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    h = fnv(h, grid.batches().size());
    h = fnv(h, grid.opaqueBatchCount());
    h = fnv(h, grid.maxIndexCount());
    h = boxHash(h, grid.bounds());
    for (const auto& b : grid.batches()) {
        h = fnv(h, b.originalIndex);
        h = fnv(h, b.firstSegment);
        h = fnv(h, b.endSegment);
        h = fnv(h, b.buffer.stride);
        h = fnv(h, b.buffer.componentMask);
        h = fnv(h, retailBatchVertexDigest(b.buffer), 8);
        h = fnv(h, retailBatchIndexDigest(b.buffer.indices), 8);
        h = materialHash(h, b.buffer.material);
        h = boxHash(h, b.staticBounds);
        for (int i = 0; i < 2; ++i)
            for (int a = 0; a < 3; ++a) h = fnv(fnv(h, bits(b.buffer.texScale[i][a])), bits(b.buffer.texBias[i][a]));
    }
    for (const auto& s : grid.segments()) {
        h = fnv(h, s.vertexStart);
        h = fnv(h, s.vertexEnd);
        h = fnv(h, s.indexStart);
        h = fnv(h, s.indexEnd);
        h = boxHash(h, s.bounds);
    }
    for (const auto& cell : grid.cells()) {
        h = fnv(h, cell.size());
        for (const auto& id : cell) h = fnv(fnv(h, id[0]), id[1]);
    }
    return h;
}

std::uint64_t frameDigest(const RetailBatchFrame& f) { return retailBatchFrameDigest(f); }

// --- synthetic --------------------------------------------------------------
RetailBatchCompileDraw quad(std::uint32_t node, float x, float y, std::uint32_t type, std::uint32_t texture,
                            std::shared_ptr<std::vector<std::uint8_t>> storage) {
    RetailBatchCompileDraw d;
    d.node = node;
    const std::uint32_t base = static_cast<std::uint32_t>(storage->size());
    // interleaved: pos f3, uv f2, color u32 (stride 24)
    const float verts[4][5] = {{0, 0, 0, 0, 0}, {100, 0, 0, 1, 0}, {100, 100, 5, 1, 1}, {0, 100, 5, 0, 1}};
    for (const auto& v : verts) {
        for (int i = 0; i < 5; ++i) {
            const float value = i == 0 ? v[0] + x : i == 1 ? v[1] + y : v[i];
            std::uint8_t b[4];
            std::memcpy(b, &value, 4);
            storage->insert(storage->end(), b, b + 4);
        }
        const std::uint8_t c[4] = {10, 20, 30, 255};
        storage->insert(storage->end(), c, c + 4);
    }
    d.vertices.bytes = storage;
    d.vertices.position = {6, base, 24};
    d.vertices.tex[0] = {6, base + 12, 24};
    d.vertices.color0 = {1, base + 20, 24};
    d.vertices.normal = {6, std::nullopt, 24};
    d.vertices.tex[1] = {6, std::nullopt, 24};
    d.indices = std::make_shared<const std::vector<std::uint16_t>>(std::vector<std::uint16_t>{0, 1, 2, 0, 2, 3});
    d.vertexStart = 0;
    d.vertexEnd = 4;
    d.material.type = type;
    d.material.texture[0] = texture;
    d.world.identity = false;
    d.world.m = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 3, 4, 5, 1};
    return d;
}

// OG-399 review: retailCityMeshMaterialWords (compileBatch's material words, also the session city mesh nodes'
// CMaterial images) and retailBatchCityTextureIdentity, against values written out from the rules they port:
// loadCityPart's SetMaterialFlag 2 / 4 / 16, SetMaterialTypeCondition 0x2dc41d (props_alpha*.tga -> type 15, dirty
// bit 0 on a change), CMaterial::get 0x2a2625's first-use texture copy (dirty bit 1 for a textured layer 0), the
// layer textures and non-identity texture matrices; the compile stream's identities 0x0A000000 + 0x40 k continued
// past its table in first-use order.
void cityMeshMaterialWordsRows() {
    RetailBatchCityStream stream;
    stream.textures = {"x.tga", "y.tga"};
    std::vector<std::string> extension;
    const auto id = [&](const std::string& name) { return retailBatchCityTextureIdentity(stream, extension, name); };
    require(id("") == 0 && id("y.tga") == 0x0A000040u && id("z.tga") == 0x0A000080u && id("w.tga") == 0x0A0000C0u &&
                id("z.tga") == 0x0A000080u && id("x.tga") == 0x0A000000u &&
                extension == std::vector<std::string>{"z.tga", "w.tga"},
            "OG-399: city texture identities continue the compile stream's numbering past its table");
    CityMaterial plain;
    plain.mode = CityMaterialMode::additive;
    auto base = plain.state;
    retailLoadCityPartMaterialFlags(base);
    std::uint32_t matrices = 0;
    const auto a = retailCityMeshMaterialWords(plain, id, &matrices);
    require(a.type == 13 && a.flags == base.flags && a.dirty == base.dirtyFlags && a.texture[0] == 0 &&
                a.word0 == base.vertexColorControl && matrices == 0,
            "OG-399: an untextured additive city material keeps its type and the loadCityPart flags");
    CityMaterial alpha;
    alpha.texture = "maps/props_alpha.tga";
    alpha.additionalTextures = {"y.tga"};
    alpha.textureTransforms[1] = {2, 3, 4, 5, 6, 7};
    const auto b = retailCityMeshMaterialWords(alpha, id, &matrices);
    require(b.type == 15 && b.dirty == (base.dirtyFlags | 3u) && b.texture[0] == id(alpha.texture) &&
                b.texture[1] == 0x0A000040u && b.texture[2] == 0 && !b.textureMatrix[0] && b.textureMatrix[1] &&
                b.textureMatrix[1]->m[0] == 2 && b.textureMatrix[1]->m[4] == 3 && b.textureMatrix[1]->m[8] == 4 &&
                b.textureMatrix[1]->m[1] == 5 && b.textureMatrix[1]->m[5] == 6 && b.textureMatrix[1]->m[9] == 7 &&
                matrices == 1,
            "OG-399: SetMaterialTypeCondition's props_alpha type 15 dirties bit 0, the texture copy bit 1");
    CityMaterial already;
    already.texture = "props_alpha_01.tga";
    already.mode = CityMaterialMode::alphaReference;
    const auto c = retailCityMeshMaterialWords(already, id);
    require(c.type == 15 && c.dirty == (base.dirtyFlags | 2u), "OG-399: an unchanged type leaves dirty bit 0 clear");
    std::cout << "OG-399 city mesh material words checked\n";
}

// OG-583: the compile stream's table under CTextureManager::getTexture's NULL rule (0x2b8665: a NULL result is never
// added, 0x2b8766 / 0x2b8758), against values written out from the rule: a name whose BRES load got NULL takes no slot
// and its word is NULL (CMaterial::get 0x2a2625: no copy, no dirty bit 1); a loaded name and a name no BRES load named
// take the next slots; the session's extension numbering continues after the slots actually taken.
void compileTextureNullRule() {
    const std::map<std::string, std::optional<bool>> results = {
        {"a.tga", true}, {"null.tga", false}, {"mem.tga", std::nullopt}, {"b.tga", true}};
    std::size_t asked = 0;
    const auto loaded = [&](const std::string& name) {
        ++asked;
        return results.at(name);
    };
    RetailBatchCityStream stream;
    const auto id = [&](const std::string& name) { return retailBatchCompileTextureIdentity(stream, name, loaded); };
    require(id("") == 0 && asked == 0, "OG-583: the empty name is NULL without a getTexture");
    require(id("a.tga") == 0x0A000000u, "OG-583: a loaded image takes slot 0");
    require(id("null.tga") == 0, "OG-583: an image whose getTexture was NULL is NULL");
    require(id("mem.tga") == 0x0A000040u, "OG-583: a NULL image takes no slot; an unreported name is numbered");
    require(id("b.tga") == 0x0A000080u && id("null.tga") == 0 && id("a.tga") == 0x0A000000u && asked == 4,
            "OG-583: one result per name (findTexture), asked once");
    require(stream.textures == std::vector<std::string>{"a.tga", "mem.tga", "b.tga"} &&
                stream.nullTextures == std::vector<std::string>{"null.tga"},
            "OG-583: the table holds the slots taken, nullTextures the NULL names in first-use order");
    std::vector<std::string> extension;
    require(retailBatchCityTextureIdentity(stream, extension, "later.tga") == 0x0A0000C0u,
            "OG-583: the session's numbering continues after the slots the compile took");
    CityMaterial missing;
    missing.texture = "null.tga";
    CityMaterial present;
    present.texture = "a.tga";
    auto base = missing.state;
    retailLoadCityPartMaterialFlags(base);
    const auto m = retailCityMeshMaterialWords(missing, id);
    const auto p = retailCityMeshMaterialWords(present, id);
    require(m.texture[0] == 0 && m.dirty == base.dirtyFlags && p.texture[0] == 0x0A000000u &&
                p.dirty == (base.dirtyFlags | 2u),
            "OG-583: a NULL layer-0 texture leaves CMaterial::get's dirty bit 1 clear");
    std::cout << "OG-583 compile texture NULL rule checked\n";
}

// OG-582: a city node with one kind 3 instance (library geometry, materials' libraries) and a kind 4 light.
CityNode og582Node(const std::string& library, const std::vector<std::string>& materialLibraries) {
    CityNode node{};
    CityGeometryRef geometry;
    geometry.sourcePath = library;
    geometry.meshName = "mesh";
    for (const auto& material : materialLibraries) geometry.materials.push_back({material, "m", std::nullopt});
    node.geometry.push_back(geometry);
    node.instances.push_back(CityNodeInstance{4, std::nullopt, {}, {}, false});
    node.instances.push_back(CityNodeInstance{3, std::size_t{0}, library, "mesh", false});
    return node;
}

CityScene og582Scene(const std::string& path, const std::vector<std::string>& images, std::vector<CityNode> nodes = {}) {
    CityScene scene;
    scene.path = path;
    scene.images = images;
    scene.nodes = std::move(nodes);
    return scene;
}

void cityTextureLoadOrder() {
    const auto base = cityTextureLoads(0);
    for (const char* name : {"props_alpha.tga", "props_alpha_01.tga"})
        require(std::find(base.begin(), base.end(), name) == base.end(), "OG-582: the synthetic loads start clean");
    const auto added = [&] { return cityTextureLoads(base.size()); };
    CityAssets city;
    city.districts.resize(3); // A part with no scene (shared_gmap), then two parts.
    city.districts[1].scene = og582Scene("./og582_p1.bdae", {"og582_a.tga", "", "og582_shared.tga"},
                                         {og582Node("og582_lib1.bdae", {"og582_lib2.bdae"}),
                                          og582Node("", {"og582_lib3.bdae"})});
    city.districts[1].lowDetailScene = og582Scene("./og582_p1_low.bdae", {"og582_low.tga"});
    city.districts[2].scene = og582Scene("./og582_p2.bdae", {"og582_b.tga"},
                                         {og582Node("og582_lib1.bdae", {"og582_lib1.bdae"}),
                                          og582Node("og582_lib4.bdae", {})});
    city.geometryLibraries["og582_lib1.bdae"] = og582Scene("og582_lib1.bdae", {"og582_l1.tga", "og582_a.tga"});
    city.geometryLibraries["og582_lib2.bdae"] = og582Scene("og582_lib2.bdae", {"og582_l2.tga"});
    city.geometryLibraries["og582_lib3.bdae"] = og582Scene("og582_lib3.bdae", {"og582_l3.tga"});
    city.geometryLibraries["og582_lib4.bdae"] = og582Scene("og582_lib4.bdae", {"og582_l4.tga"});
    std::vector<std::string> asked;
    const auto driver = [&](const std::string& name) {
        asked.push_back(name);
        return name == "props_alpha.tga";
    };
    recordCityAssetsTextureLoads(city, driver);
    require(added() == std::vector<std::string>{"og582_a.tga", "og582_shared.tga", "og582_l1.tga", "og582_l2.tga",
                                                 "og582_l3.tga", "props_alpha.tga", "og582_b.tga", "og582_l4.tga"},
            "OG-582: each part's image table, its libraries depth first (geometry, then materials), then the "
            "props_alpha getTextures; the low-detail scene is never loaded");
    require(asked == std::vector<std::string>{"props_alpha.tga", "props_alpha_01.tga", "props_alpha_01.tga"},
            "OG-582: the driver is asked only for a props_alpha name not yet loaded (findTexture)");
    require(cityBresTextureLoads() == std::vector<std::string>{"og582_a.tga", "og582_shared.tga", "og582_l1.tga",
                                                                "og582_l2.tga", "og582_l3.tga", "og582_b.tga",
                                                                "og582_l4.tga"},
            "OG-598: the BRES-loaded names exclude a driver-only load");
    recordCityAssetsTextureLoads(city, driver);
    require(added().size() == 8, "OG-582: a second report of the same city adds nothing");

    auto missing = city;
    missing.geometryLibraries.erase("og582_lib4.bdae");
    bool refused = false;
    try {
        recordCityAssetsTextureLoads(missing, driver);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    require(refused, "OG-582: a library the city did not decode is refused");
    auto nested = city;
    nested.geometryLibraries["og582_lib4.bdae"].nodes.push_back(og582Node("og582_lib2.bdae", {}));
    refused = false;
    try {
        recordCityAssetsTextureLoads(nested, driver);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    require(refused, "OG-582: a library that references another BRES (AddXRef would load it) is refused");

    // OG-598: GS3DStuff::unload. A driver-only load survives; a kept name (still held) keeps its place.
    recordCityTextureLoad("og582_sun.tga");
    const auto released = releaseCityBresTextureLoads({"og582_l2.tga"});
    require(released == std::vector<std::string>{"og582_a.tga", "og582_shared.tga", "og582_l1.tga", "og582_l3.tga",
                                                  "og582_b.tga", "og582_l4.tga"},
            "OG-598: the released names, in their load order");
    require(added() == std::vector<std::string>{"og582_l2.tga", "props_alpha.tga", "og582_sun.tga"},
            "OG-598: survivors keep their order once the session's BRES names are released");
    require(cityBresTextureLoads() == std::vector<std::string>{"og582_l2.tga"},
            "OG-598: a kept name stays a BRES-loaded name");
    // The next session loads the parts in another order: released names come back after the survivors.
    CityAssets next;
    next.districts.push_back(CityDistrict{});
    next.districts.back().scene = city.districts[2].scene;
    next.districts.push_back(CityDistrict{});
    next.districts.back().scene = city.districts[1].scene;
    next.geometryLibraries = city.geometryLibraries;
    recordCityAssetsTextureLoads(next, driver);
    require(added() == std::vector<std::string>{"og582_l2.tga", "props_alpha.tga", "og582_sun.tga", "og582_b.tga",
                                                 "og582_l1.tga", "og582_a.tga", "og582_l4.tga", "og582_shared.tga",
                                                 "og582_l3.tga"},
            "OG-598: a released texture is numbered in the next session's load order");
    require(releaseCityTextureLoad("og582_sun.tga") && !releaseCityTextureLoad("og582_sun.tga"),
            "OG-598: an explicit driver removeTexture erases one name, once");
    // Leave the process's load order as it was for the retail assets run.
    releaseCityBresTextureLoads({});
    require(releaseCityTextureLoad("props_alpha.tga") && cityTextureLoads(0) == base && cityBresTextureLoads().empty(),
            "OG-598: releasing every name restores the load order");
    std::cout << "OG-582 city texture load order and OG-598 release checked\n";
}

void synthetic() {
    // Hash and matches.
    RetailBatchMaterial a, b;
    require(retailBatchMaterialMatches(a, b), "default materials match");
    b.texture[0] = 0x0A000040;
    require(!retailBatchMaterialMatches(a, b), "texture breaks match");
    RetailBatchMaterial c, d;
    c.flags = 0x383; // bit2 clear -> diffuse compared
    d.flags = 0x383;
    d.diffuse = 0xff00ff00;
    require(!retailBatchMaterialMatches(c, d), "diffuse compared when flag4 clear");
    // Grid over four quads, two materials, one transparent.
    auto storage = std::make_shared<std::vector<std::uint8_t>>();
    std::vector<RetailBatchCompileDraw> stream;
    stream.push_back(quad(0, 0, 0, 0, 0x0A000000, storage));
    stream.push_back(quad(1, 1000, 0, 0, 0x0A000000, storage));
    stream.push_back(quad(2, 0, 1000, 14, 0x0A000040, storage));
    stream.push_back(quad(3, 1000, 1000, 0, 0x0A000000, storage));
    RetailBatchGrid grid(stream);
    require(grid.batches().size() == 3, "material runs become batches");
    require(grid.opaqueBatchCount() == 2, "transparent batch partitioned last");
    require(grid.batches()[0].endSegment - grid.batches()[0].firstSegment == 2, "matching run merged");
    require(grid.batches()[0].buffer.stride == 24, "quantized layout pos+normal(flag2)+color+tex0");
    RetailVisibilityCamera cam;
    cam.position = {1000, 1000, 2000};
    cam.target = {1000, 1001, 0};
    const auto f = retailVisibilityFrustum(cam);
    const auto& frame = grid.frame(f, 1);
    require(!frame.registrations.empty(), "overhead camera registers batches");
    require(frame.registrations.front().opaqueGroup, "opaque group registers first");
    const auto& frame2 = grid.frame(f, 1);
    require(frame2.registrations.empty(), "same tick does not re-add segments");

    // OG-381: CBatchGridSceneNode::OnRegisterSceneNode 0x2da2e1 against a scene manager host, then
    // IBatchSceneNode::render's batches per registration: the same registrations and draws as frame().
    struct Host : RetailBatchGridSceneHost {
        const RetailVisibilityFrustum& f;
        bool visible = true, culling = true, culled = false, failRegister = false;
        std::uint32_t tick = 7;
        std::vector<std::string> calls;
        std::vector<std::pair<RetailBatchMaterial*, std::uint32_t>> registered;
        explicit Host(const RetailVisibilityFrustum& frustum) : f(frustum) {}
        bool isVisible() override { calls.push_back("isVisible"); return visible; }
        bool isCullingEnabled() override { calls.push_back("isCullingEnabled"); return culling; }
        bool isCulled() override { calls.push_back("isCulled"); return culled; }
        void disableCulling() override { calls.push_back("disableCulling"); culling = false; }
        void enableCulling() override { calls.push_back("enableCulling"); culling = true; }
        const RetailVisibilityFrustum& viewFrustum() override { calls.push_back("viewFrustum"); return f; }
        std::uint32_t tickCount() override { calls.push_back("tickCount"); return tick; }
        void registerNodeForRendering(RetailBatchMaterial* m, std::uint32_t data, std::int32_t pass) override {
            require(pass == 3, "the grid registers pass 3");
            calls.push_back("register " + std::to_string(data));
            if (failRegister) throw std::logic_error("registration stop");
            registered.emplace_back(m, data);
        }
    };
    RetailBatchGrid reference(stream), hosted(stream);
    const auto& expected = reference.frame(f, 7);
    Host host(f);
    hosted.onRegisterSceneNode(host);
    require(host.calls.size() >= 6 && host.calls[0] == "isVisible" && host.calls[1] == "isCullingEnabled" &&
                host.calls[2] == "isCulled" && host.calls[3] == "disableCulling" && host.calls[4] == "viewFrustum" &&
                host.calls.back() == "enableCulling" && host.culling,
            "OnRegisterSceneNode: isVisible, isCullingEnabled, isCulled, disableCulling, getViewFrustum, ..., "
            "enableCulling");
    require(host.registered.size() == expected.registrations.size(), "the hosted registrations are frame()'s");
    for (std::size_t i = 0; i < host.registered.size(); ++i) {
        const auto& want = expected.registrations[i];
        const auto [material, data] = host.registered[i];
        require(want.opaqueGroup ? (material == nullptr && data == 0)
                                 : (material == &hosted.bufferMaterial(want.batch) && data == want.batch + 1),
                "registration " + std::to_string(i) + ": (NULL, NULL) for the opaque group, else (buffer material, "
                "batch + 1)");
        const auto draws = hosted.renderBatches(data ? std::optional<std::uint32_t>(data - 1) : std::nullopt);
        require(draws.size() == want.draws.size(), "render(data) draws frame()'s batches");
        for (std::size_t k = 0; k < draws.size(); ++k)
            require(draws[k].batch == want.draws[k].batch && draws[k].indices == want.draws[k].indices &&
                        draws[k].rebuilt == want.draws[k].rebuilt,
                    "render(data) draws frame()'s indices");
    }
    require(hosted.lastFrame().visibleSegments == expected.visibleSegments &&
                hosted.lastFrame().passedCells == expected.passedCells,
            "the hosted visit selects frame()'s segments");
    // A culled node: ISceneNode::OnRegisterSceneNode (bx lr); culling is never toggled.
    Host culledHost(f);
    culledHost.culled = true;
    culledHost.tick = 8;
    hosted.onRegisterSceneNode(culledHost);
    require(culledHost.calls == std::vector<std::string>{"isVisible", "isCullingEnabled", "isCulled"} &&
                culledHost.registered.empty(),
            "a culled grid node registers nothing");
    Host hidden(f);
    hidden.visible = false;
    hosted.onRegisterSceneNode(hidden);
    require(hidden.calls == std::vector<std::string>{"isVisible"}, "an invisible grid node returns at once");
    Host noCulling(f);
    noCulling.culling = false;
    bool threw = false;
    try {
        hosted.onRegisterSceneNode(noCulling);
    } catch (const std::logic_error& e) {
        threw = std::string(e.what()).find("0x2d95cd") != std::string::npos;
    }
    require(threw, "culling disabled is CBatchSceneNode::OnRegisterSceneNode 0x2d95cd (a strict stop)");
    // OG-381 review: a stop inside the disableCulling / enableCulling window leaves the scene manager's culling on.
    Host stopping(f);
    stopping.failRegister = true;
    stopping.tick = 9;
    threw = false;
    try {
        hosted.onRegisterSceneNode(stopping);
    } catch (const std::logic_error& e) {
        threw = std::string(e.what()) == "registration stop";
    }
    require(threw && stopping.culling && stopping.calls.back() == "enableCulling",
            "a stop between disableCulling and enableCulling restores culling");
    threw = false;
    try {
        hosted.renderBatches(static_cast<std::uint32_t>(hosted.batches().size()));
    } catch (const std::out_of_range&) {
        threw = true;
    }
    require(threw, "render data past the batches is refused");
}

// --- retail ------------------------------------------------------------------
struct Camera {
    std::string name;
    RetailVisibilityCamera camera;
};
float word(std::uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; }
// Identical to the 37 OG-118 cameras (tests/retail_visibility.cpp), then OG-138's
// production opening camera: the first New Game frame (startup script camera at 0 ms)
// as vulkan.cpp hands it to retailVisibilityFrustum (CameraManager up (0,0,1), FOV 50
// degrees, near 50, far 9000, 480x320 aspect). vulkan.cpp checks the same words and
// this camera's fixture digest in the opening smoke test.
std::vector<Camera> cameras(const CityAssets& city) {
    std::vector<Camera> out;
    for (size_t d = 0; d < city.districts.size(); ++d) {
        const auto& points = city.districts[d].spawnPoints;
        if (points.empty() || city.districts[d].scene.path.empty()) continue;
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
    Camera o{"opening", {}};
    o.camera.position = {word(0xc7464100), word(0xc6ff9000), word(0x447a8000)};
    o.camera.target = {word(0xc74cd900), word(0xc70ba300), word(0x44600000)};
    o.camera.aspect = word(0x3fc00000);
    require(o.camera.fovRadians == word(0x3f5f66f3) && o.camera.nearValue == word(0x42480000) &&
                o.camera.farValue == word(0x460ca000),
            "opening camera uses the original CameraManager projection values");
    out.push_back(o);
    // OG-148: the production camera is the original CameraManager. The first frame drawn from a
    // SceneCamera is the startup's CamSet SceneCamera_C2M0_08 (0 ms) then SceneCamera_C2M0_07
    // (20000 ms) in one frame, followed by CameraManager::update(250): the node is 0.0125 of the
    // way from shot 08 to shot 07 (the smoke test's 250 ms frames). vulkan.cpp checks these words.
    Camera s{"opening148", {}};
    s.camera.position = {word(0xc745e356), word(0xc6ff72d3), word(0x447add9a)};
    s.camera.target = {word(0xc74c5463), word(0xc70b9d70), word(0x4460d266)};
    s.camera.aspect = word(0x3fc00000);
    out.push_back(s);
    // OG-516: the OG-508 device-screen opening camera (vulkan.cpp openingCameraBits): the OG-148 node with
    // CCameraSceneNode's aspect from the device screen, 569 / 320 (0x3fe3999a). The opening smoke draws it on the
    // sorted (sWindowWidth 854) grid; retail() checks it there, not on the 480 grid of the 39 cameras above.
    Camera d{"opening508", {}};
    d.camera.position = s.camera.position;
    d.camera.target = s.camera.target;
    d.camera.aspect = word(0x3fe3999a);
    require(d.camera.aspect == 569.f / 320.f, "device-screen aspect 569 / 320");
    out.push_back(d);
    return out;
}

#include "retail_batch_grid_fixtures.inc"

void writeFloats(std::ostream& o, const float* v, int n) {
    o << "[";
    for (int i = 0; i < n; ++i) o << (i ? "," : "") << bits(v[i]);
    o << "]";
}
void writeBoxBits(std::ostream& o, const RetailBatchBox& b) {
    o << "[";
    for (int i = 0; i < 3; ++i) o << bits(b.minimum[i]) << ",";
    for (int i = 0; i < 3; ++i) o << bits(b.maximum[i]) << (i < 2 ? "," : "");
    o << "]";
}
void writeComponent(std::ostream& o, const RetailBatchComponent& c, std::uint64_t blobBase) {
    o << "[" << c.type << "," << (c.offset ? std::int64_t(blobBase + *c.offset) : -1) << "," << c.stride << "]";
}


// OG-144: the reconstructed world graph with construction provenance, for the
// original-execution compile oracle (port/build/reviews/OG-144/og144_compile.py).
std::string jsonText(const std::string& v) {
    std::string o = "\"";
    for (const char c : v) {
        if (c == '"' || c == '\\') o += '\\';
        if (static_cast<unsigned char>(c) < 0x20) { o += ' '; continue; }
        o += c;
    }
    return o + "\"";
}
void writeScene(const std::filesystem::path& path, const CityAssets& city, const RetailVisibilityWorld& world,
                const RetailBatchCityStream& stream) {
    std::ofstream o(path);
    o << "{\"districts\":[";
    bool first = true;
    for (const auto& d : city.districts) {
        if (d.scene.path.empty()) continue;
        o << (first ? "" : ",") << jsonText(d.scene.path);
        first = false;
    }
    o << "],\"nodes\":[";
    for (size_t i = 0; i < world.graph.size(); ++i) {
        const auto& n = world.graph[i];
        const auto& g = world.origins[i];
        const auto& b = world.meshBindings[i];
        o << (i ? "," : "") << "{\"t\":" << n.type << ",\"c\":[";
        for (size_t k = 0; k < n.children.size(); ++k) o << (k ? "," : "") << n.children[k];
        o << "],\"u\":" << jsonText(world.uids[i]) << ",\"s\":" << jsonText(g.scenePath) << ",\"k\":" << g.construct
          << ",\"i\":" << g.index << ",\"gf\":" << g.gameFactory << ",\"v\":" << g.visible << ",\"bb\":"
          << n.billboardProperty << ",\"p\":" << g.placed << ",\"tr\":";
        writeFloats(o, g.translation.data(), 3);
        o << ",\"q\":";
        writeFloats(o, g.rotation.data(), 4);
        if (b.mesh) {
            o << ",\"mesh\":" << jsonText(b.mesh->name) << ",\"ms\":" << jsonText(b.scene->path)
              << ",\"nb\":" << b.mesh->buffers.size() << ",\"nv\":" << b.mesh->positions.size() << ",\"abs\":";
            writeFloats(o, b.absolute.data(), 16);
        }
        o << "}";
    }
    o << "],\"billboards\":[";
    for (size_t k = 0; k < world.roots.billboardNodes.size(); ++k) o << (k ? "," : "") << world.roots.billboardNodes[k];
    o << "],\"hidden\":[";
    for (size_t k = 0; k < world.roots.hiddenNodes.size(); ++k) o << (k ? "," : "") << world.roots.hiddenNodes[k];
    o << "],\"drawNodes\":[";
    for (size_t k = 0; k < stream.draws.size(); ++k)
        o << (k ? "," : "") << "[" << stream.nodeGraph[stream.draws[k].node] << "," << stream.draws[k].buffer << "]";
    o << "],\"textures\":[";
    for (size_t k = 0; k < stream.textures.size(); ++k) o << (k ? "," : "") << jsonText(stream.textures[k]);
    o << "],\"registered\":[";
    for (size_t k = 0; k < stream.registeredNodes.size(); ++k) o << (k ? "," : "") << stream.registeredNodes[k];
    o << "]}";
}

void retail(const std::filesystem::path& root, const std::filesystem::path& dump,
            const std::filesystem::path& scene, std::int32_t width) {
    ResourceFileSystem files(root);
    const auto loadsBefore = cityTextureLoads(0).size();
    const auto city = loadCityAssets(files);
    // OG-582: the city's loads in the original's order. No low-detail scene is loaded, so low_city_01.tga and
    // low_city_02.tga (only in the _low scenes) are never asked for; the rest come part by part, each part's libraries
    // after its own table. OPENGANGSTAR_OG582_DECODE_ORDER_TEXTURE_LOADS=1 restores the decode order (47 names).
    {
        const auto loads = cityTextureLoads(loadsBefore);
        std::uint64_t order = 0xcbf29ce484222325ull;
        for (const auto& name : loads)
            for (const char c : name + "\n") order = fnv(order, static_cast<unsigned char>(c), 1);
        const auto has = [&](const std::string& name) {
            return std::find(loads.begin(), loads.end(), name) != loads.end();
        };
        if (cityOg582DecodeOrderTextureLoads()) {
            require(loads.size() == 47 && has("low_city_01.tga") && has("low_city_02.tga"),
                    "OG-582: the decode order's city texture loads");
        } else {
            require(loads.size() == 45 && !has("low_city_01.tga") && !has("low_city_02.tga") &&
                        loads.front() == "1062_road.tga" && loads[19] == "sm_sidewalk.tga" &&
                        loads[20] == "building_hotel_00.tga" && order == 0x6cfce4381c4f8150ull,
                    "OG-582: the city's texture loads in the original's order");
        }
        std::cout << "OG-582: city texture loads " << loads.size() << ", order 0x" << std::hex << order << std::dec
                  << (cityOg582DecodeOrderTextureLoads() ? " (decode order)" : "") << "\n";
        for (std::size_t k = 0; k < loads.size(); ++k) std::cout << "  load " << k << " " << loads[k] << "\n";
    }
    const auto world = retailVisibilityCityWorld(city);
    const auto stream = retailBatchCityStream(city, world, width);
    // OG-583: every compile image's BRES load recorded a getTexture result; with the retail assets all 33 load, so no
    // compile name is NULL (light_parking.tga, the one city image that does not open, is not a compile name).
    std::size_t loadedTextures = 0;
    for (const auto& name : stream.textures) loadedTextures += cityBresTextureLoaded(name) == std::optional<bool>(true);
    require(stream.textures.size() == 33 && loadedTextures == 33 && stream.nullTextures.empty() &&
                cityBresTextureLoaded("light_parking.tga") == std::optional<bool>(false),
            "OG-583: the retail compile textures' getTexture results");
    std::cout << "OG-583: compile textures " << loadedTextures << " loaded, " << stream.nullTextures.size()
              << " NULL; light_parking.tga NULL at its BRES load\n";
    RetailBatchGrid grid(stream.draws);
    if (!scene.empty()) writeScene(scene, city, world, stream);
    std::uint32_t segments = 0, vertices = 0, indices = 0, undefinedBytes = 0;
    for (const auto& b : grid.batches()) {
        segments += b.endSegment - b.firstSegment;
        vertices += b.buffer.vertexCount();
        indices += static_cast<std::uint32_t>(b.buffer.indices.size());
        for (const auto u : b.buffer.undefinedMask) undefinedBytes += u;
    }
    std::cout << "Compile stream " << stream.draws.size() << " draws (" << stream.nodeNames.size() << " nodes, "
              << stream.textures.size() << " textures, " << stream.filteredNodes << " name-filtered), dropped "
              << grid.droppedDraws().size() << "; batches " << grid.batches().size() << " (opaque "
              << grid.opaqueBatchCount() << "), segments " << segments << ", vertices " << vertices << ", indices "
              << indices << ", undefined bytes " << undefinedBytes << "; assumptions: SMaterial from CityMaterial "
              << stream.assumptions.materialFromCityMaterial << ", texture matrices "
              << stream.assumptions.textureMatrices << "\n";
    const auto construction = constructionDigest(grid);
    std::cout << "Construction digest " << std::hex << construction << std::dec << "\n";

    std::ofstream out;
    std::ofstream blob;
    std::map<const std::vector<std::uint8_t>*, std::uint64_t> blobs;
    std::uint64_t blobSize = 0;
    if (!dump.empty()) {
        out.open(dump);
        blob.open(dump.string() + ".bin", std::ios::binary);
        out << "{\"draws\":[";
        for (size_t i = 0; i < stream.draws.size(); ++i) {
            const auto& d = stream.draws[i];
            auto found = blobs.find(d.vertices.bytes.get());
            if (found == blobs.end()) {
                found = blobs.emplace(d.vertices.bytes.get(), blobSize).first;
                blob.write(reinterpret_cast<const char*>(d.vertices.bytes->data()), d.vertices.bytes->size());
                blobSize += d.vertices.bytes->size();
                while (blobSize % 4) { blob.put(0); ++blobSize; }
            }
            const auto base = found->second;
            const auto& m = d.material;
            out << (i ? "," : "") << "{\"node\":" << d.node << ",\"world\":";
            writeFloats(out, d.world.m.data(), 16);
            out << ",\"wid\":" << d.world.identity << ",\"mat\":[" << m.word0 << "," << m.type << "," << m.texture[0]
                << "," << m.texture[1] << "," << m.texture[2] << "," << m.texture[3] << "," << m.flags << ","
                << m.word2c << "," << m.ambient << "," << m.emissive << "," << m.specular << "," << m.word3c << ","
                << m.word40 << "," << m.words44[0] << "," << m.words44[1] << "," << m.words44[2] << ","
                << m.words44[3] << "," << m.diffuse << "," << m.dirty << "],\"tm\":[";
            for (int t = 0; t < 4; ++t) {
                out << (t ? "," : "");
                if (m.textureMatrix[t]) writeFloats(out, m.textureMatrix[t]->m.data(), 16);
                else out << "null";
            }
            out << "],\"pos\":";
            writeComponent(out, d.vertices.position, base);
            out << ",\"nrm\":";
            writeComponent(out, d.vertices.normal, base);
            out << ",\"t0\":";
            writeComponent(out, d.vertices.tex[0], base);
            out << ",\"t1\":";
            writeComponent(out, d.vertices.tex[1], base);
            out << ",\"col\":";
            writeComponent(out, d.vertices.color0, base);
            out << ",\"tsb\":[";
            for (int t = 0; t < 2; ++t) {
                writeFloats(out, d.vertices.texScale[t].data(), 3);
                out << ",";
                writeFloats(out, d.vertices.texBias[t].data(), 3);
                out << (t ? "" : ",");
            }
            out << "],\"vs\":" << d.vertexStart << ",\"ve\":" << d.vertexEnd << ",\"pt\":" << d.primitiveType
                << ",\"idx\":\"";
            for (const auto v : *d.indices) out << std::hex << std::setw(4) << std::setfill('0') << v;
            out << std::dec << "\",\"bb\":";
            writeBoxBits(out, d.bufferBounds);
            out << "}";
        }
        out << "],\"textures\":" << stream.textures.size() << ",\"native\":{\"construction\":\"" << std::hex
            << construction << std::dec << "\",\"opaque\":" << grid.opaqueBatchCount()
            << ",\"maxIndices\":" << grid.maxIndexCount() << ",\"bounds\":";
        writeBoxBits(out, grid.bounds());
        out << ",\"dropped\":" << grid.droppedDraws().size() << ",\"batches\":[";
        for (size_t i = 0; i < grid.batches().size(); ++i) {
            const auto& b = grid.batches()[i];
            out << (i ? "," : "") << "[" << b.originalIndex << "," << b.firstSegment << "," << b.endSegment << ","
                << b.buffer.stride << "," << b.buffer.componentMask << "," << b.buffer.vertexCount() << ","
                << b.buffer.indices.size() << ",\"" << std::hex << retailBatchVertexDigest(b.buffer) << "\",\""
                << retailBatchIndexDigest(b.buffer.indices) << std::dec << "\",";
            writeBoxBits(out, b.staticBounds);
            out << ",[" << b.buffer.material.word0 << "," << b.buffer.material.flags << "," << b.buffer.material.dirty
                << "," << b.buffer.material.type << "," << b.buffer.material.texture[0] << "],";
            float sb[12];
            for (int t = 0; t < 2; ++t)
                for (int a = 0; a < 3; ++a) { sb[t * 6 + a] = b.buffer.texScale[t][a]; sb[t * 6 + 3 + a] = b.buffer.texBias[t][a]; }
            writeFloats(out, sb, 12);
            out << "]";
        }
        out << "],\"segments\":[";
        for (size_t i = 0; i < grid.segments().size(); ++i) {
            const auto& s = grid.segments()[i];
            out << (i ? "," : "") << "[" << s.vertexStart << "," << s.vertexEnd << "," << s.indexStart << ","
                << s.indexEnd << ",";
            writeBoxBits(out, s.bounds);
            out << "]";
        }
        out << "],\"cells\":[";
        for (size_t i = 0; i < grid.cells().size(); ++i) {
            out << (i ? "," : "") << "[";
            for (size_t k = 0; k < grid.cells()[i].size(); ++k)
                out << (k ? "," : "") << grid.cells()[i][k][0] * 65536 + grid.cells()[i][k][1];
            out << "]";
        }
        out << "]},\"cameras\":[";
    }
    const auto list = cameras(city);
    require(list.size() == 40, "37 OG-118 cameras, the OG-138, OG-148 and OG-508 opening cameras");
    // OG-516: dump mode writes every camera (the oracle replays them on the dumped grid); the check mode runs the 39
    // cameras with 480-grid fixtures here and the device-screen opening camera on the sorted grid below.
    const size_t frameCount = out.is_open() ? list.size() : originalFrameFixtures.size();
    std::uint32_t checked = 0, registered = 0, draws = 0, culled = 0;
    std::uint64_t drawnIndices = 0;
    for (size_t k = 0; k < frameCount; ++k) {
        const auto frustum = retailVisibilityFrustum(list[k].camera);
        const auto tick = static_cast<std::uint32_t>(k + 1);
        const auto& frame = grid.frame(frustum, tick);
        culled += frame.nodeCulled;
        registered += static_cast<std::uint32_t>(frame.registrations.size());
        for (const auto& r : frame.registrations)
            for (const auto& d : r.draws) { ++draws; drawnIndices += d.indices.size(); }
        const auto digest = frameDigest(frame);
        if (k < originalFrameFixtures.size() && !out.is_open()) {
            require(digest == originalFrameFixtures[k], "original-execution frame fixture " + list[k].name);
            ++checked;
        }
        // Dump mode captures for the oracle and prints the digests instead of enforcing them.
        if (out.is_open()) std::cout << "frame " << list[k].name << " 0x" << std::hex << digest << std::dec << "\n";
        if (out.is_open()) {
            out << (k ? "," : "") << "{\"name\":\"" << list[k].name << "\",\"tick\":" << tick << ",\"planes\":[";
            for (int p = 0; p < 6; ++p) {
                writeFloats(out, frustum.planes[p].data(), 4);
                out << (p < 5 ? "," : "");
            }
            out << "],\"box\":";
            writeBoxBits(out, {frustum.boundingBox.minimum, frustum.boundingBox.maximum});
            out << ",\"pos\":";
            writeFloats(out, frustum.cameraPosition.data(), 3);
            out << ",\"culled\":" << frame.nodeCulled << ",\"range\":[" << frame.rangeMin[0] << ","
                << frame.rangeMin[1] << "," << frame.rangeMax[0] << "," << frame.rangeMax[1] << "],\"passed\":[";
            for (size_t i = 0; i < frame.passedCells.size(); ++i) out << (i ? "," : "") << frame.passedCells[i];
            out << "],\"visible\":[";
            for (size_t b = 0; b < frame.visibleSegments.size(); ++b) {
                out << (b ? "," : "") << "[";
                for (size_t i = 0; i < frame.visibleSegments[b].size(); ++i)
                    out << (i ? "," : "") << frame.visibleSegments[b][i];
                out << "]";
            }
            out << "],\"regs\":[";
            for (size_t i = 0; i < frame.registrations.size(); ++i) {
                const auto& r = frame.registrations[i];
                out << (i ? "," : "") << "[" << r.opaqueGroup << "," << r.batch << ",[";
                for (size_t j = 0; j < r.draws.size(); ++j)
                    out << (j ? "," : "") << "[" << r.draws[j].batch << "," << r.draws[j].indices.size() << ",\""
                        << std::hex << retailBatchIndexDigest(r.draws[j].indices) << std::dec << "\"]";
                out << "]]";
            }
            out << "],\"digest\":\"" << std::hex << digest << std::dec << "\"}";
        }
    }
    if (out.is_open()) out << "]}";
    std::cout << "Cameras " << frameCount << ": culled " << culled << ", registrations " << registered
              << ", batch draws " << draws << ", drawn indices " << drawnIndices << "; original fixtures checked "
              << checked << "/" << frameCount << "\n";
    if (out.is_open()) return;
    require(construction == originalConstructionFixture, "original-execution batch construction fixture");
    // OG-144: sWindowWidth > 800 heapsorts drawAll's lists. The original compile traversal
    // with ITexture objects placed at the native texture ids (og144_compile.py, OG144_TEXIDS)
    // produced this stream; its batch construction digest is fixed here. OG-237 reran the control
    // with loadCityPart's SetMaterialFlag 2/4/16 executed (port/build/reviews/OG-237/oracle).
    if (width == 480) {
        const auto sorted = retailBatchCityStream(city, world, 854);
        RetailBatchGrid sortedGrid(sorted.draws);
        require(sorted.draws.size() == 1354 && sortedGrid.batches().size() == 110 &&
                    sortedGrid.opaqueBatchCount() == 81 && constructionDigest(sortedGrid) == 0xaeabec9bc7a07470ull,
                "sorted (sWindowWidth 854) compile stream");
        std::cout << "Sorted compile (sWindowWidth 854): " << sortedGrid.batches().size() << " batches ("
                  << sortedGrid.opaqueBatchCount() << " opaque)\n";
        // OG-516: the device-screen opening camera on the sorted grid, the first static frame of the opening smoke.
        // og137_oracle.py executed the original CBatchGridSceneNode::OnRegisterSceneNode / render for it on a
        // `--width 854 --dump` of this grid (port/build/reviews/OG-516/oracle: 40 cameras, 0 mismatches) and
        // og516_frustum.py the original recalculateProjectionMatrix / OnRegisterSceneNode for its frustum words.
        // vulkan.cpp openingDrawListDigest pins the same value.
        const auto& opening = list[39];
        require(opening.name == "opening508", "OG-508 opening camera");
        const auto& frame = sortedGrid.frame(retailVisibilityFrustum(opening.camera), 1);
        std::uint32_t openingDraws = 0;
        std::uint64_t openingIndices = 0;
        for (const auto& r : frame.registrations)
            for (const auto& d : r.draws) { ++openingDraws; openingIndices += d.indices.size(); }
        require(frame.registrations.size() == 1 && openingDraws == 7 && openingIndices == 3498 &&
                    frameDigest(frame) == 0xe42c482f7a1422bfull,
                "original-execution frame fixture opening508 (sorted grid, device aspect)");
        std::cout << "Opening508 (sorted grid): 1 registration, 7 batch draws, 3498 indices, digest 0x" << std::hex
                  << frameDigest(frame) << std::dec << "\n";
    }
    require(checked == frameCount, "all original frame fixtures checked");
    require(grid.batches().size() == 715 && grid.opaqueBatchCount() == 701 && stream.draws.size() == 1354 &&
                stream.registeredNodes.size() == 969 && stream.filteredGraphNodes.size() == 414 &&
                stream.billboardMeshNodes.size() == 801,
            "retail batch counts");
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        synthetic();
        cityMeshMaterialWordsRows();
        compileTextureNullRule();
        cityTextureLoadOrder();
        std::cout << "Synthetic batch-grid checks passed.\n";
        std::filesystem::path assets, dump, scene;
        std::int32_t width = 480; // sWindowWidth at load step 4 (the production reference surface)
        for (int i = 1; i + 1 < argc; ++i) {
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
            if (std::wstring(argv[i]) == L"--dump") dump = argv[i + 1];
            if (std::wstring(argv[i]) == L"--scene") scene = argv[i + 1];
            if (std::wstring(argv[i]) == L"--width") width = std::stoi(argv[i + 1]);
        }
        if (!assets.empty()) retail(assets, dump, scene, width);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
