#include "retail_actor_material.h"
#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_batch_grid.h"
#include "retail_material_renderer.h"
#include "retail_scene_manager.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <functional>
#include <map>
#include <stdexcept>

namespace {
void require(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f) {
    bool caught = false;
    try {
        f();
    } catch (const std::exception &) {
        caught = true;
    }
    require(caught, "Invalid/unsupported material binding was accepted");
}
CityMaterialSource material(std::string uid, uint32_t color) {
    CityMaterial value;
    value.state.setColor(color, 0);
    return {std::move(uid), value};
}
std::shared_ptr<RetailActorSceneSource> fixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "./material.bdae";
    m.materialCatalog = {material("same", 0x11223344), material("same", 0x55667788),
                         material("SAME", 0x99aabbcc), material("shadow", 0xddeeff00)};
    for (const char *name : {"body", "shadow-mesh"}) {
        CityMesh mesh;
        mesh.name = name;
        mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        mesh.buffers.push_back({"unused-symbol", {0, 1, 2}});
        if (mesh.name == "body")
            mesh.buffers.push_back(mesh.buffers.front());
        mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -2, -3}, {1, 2, 3}}};
        m.meshes.push_back(mesh);
    }
    auto node = [](std::string name, std::string geometry,
                   std::vector<CityGeometryRef::MaterialRef> bindings) {
        CityNode n{};
        n.name = std::move(name);
        n.parent = -1;
        n.rotation = {0, 0, 0, 1};
        n.scale = {1, 1, 1};
        n.geometry.push_back({"", geometry, std::move(bindings)});
        n.instances.push_back({3, 0, "", geometry, false});
        return n;
    };
    m.nodes.push_back(node("body-node", "body", {{"", "wrong-URL-name", 1}, {"", "", 3}}));
    m.nodes.push_back(node("shadow-node", "shadow-mesh", {{"", "", 3}}));
    m.nodes.push_back(node("alias", "body", {{"", "", 0}, {"", "", 3}}));
    m.nodes.push_back(node("case", "shadow-mesh", {{"", "", 2}}));
    m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    return result;
}
void controls() {
    auto source = fixture();
    auto actor = std::make_shared<RetailActorScene>(source);
    RetailActorScene other(source);
    auto *body = actor->root().findUid("body-node")->children().front();
    auto *shadow = actor->root().findUid("shadow-node");
    auto *shadowMesh = shadow->children().front();
    auto *alias = actor->root().findUid("alias")->children().front();
    auto *caseNode = actor->root().findUid("case")->children().front();
    require(actor->materialLibrary().size() == 3 && body->materialCount() == 2 &&
                actor->root().materialCount() == 0,
            "Actual root library/node material count");
    require(body->materialOwner(0) == alias->materialOwner(0) &&
                body->materialOwner(0)->sourceIndex() == 1 &&
                body->materialOwner(0)->state().diffuse == 0x55667788 &&
                body->materialOwner(0) != caseNode->materialOwner(0),
            "Indexed source selection precedes first exact UID lookup, preserving case");
    require(body->materialOwner(0) !=
                other.root().findUid("body-node")->children().front()->materialOwner(0),
            "Separate actors must own separate mutable materials");
    require(&body->materialOwner(0)->state() == &body->materialOwner(0)->current().state,
            "Renderer and mutation share one state");
    const auto shadowBefore = shadowMesh->materialOwner(0)->state().diffuse;
    setRetailActorColor(*body, 0x71563412, 0);
    setRetailActorAlpha(*body, 0x155, 0);
    require(body->materialOwner(0)->state().diffuse == 0x55563412 &&
                shadowMesh->materialOwner(0)->state().diffuse == shadowBefore,
            "Only recognized mesh material0 changes and alpha narrows to unsigned char");
    setRetailActorMaterialFlag(actor->root(), 16, true);
    require((body->materialOwner(0)->state().flags & 16) &&
                (shadowMesh->materialOwner(0)->state().flags & 16) &&
                body->mesh()->sourceMaterial(0).flags == 0x387,
            "Every own material/actual child changes, independently of source-buffer material");
    rejects([&] { actor->root().materialOwner(0); });
    auto bad = fixture();
    bad->model.nodes[0].geometry[0].materials[0].sourceIndex.reset();
    rejects([&] { RetailActorScene invalid(bad); });
    bad = fixture();
    bad->model.nodes[0].geometry[0].materials.pop_back();
    rejects([&] { RetailActorScene invalid(bad); });
    bad = fixture();
    bad->model.nodes[0].geometry[0].materials[0].sourceIndex = 99;
    rejects([&] { RetailActorScene invalid(bad); });
    bad = fixture();
    bad->model.nodes[0].geometry[0].materials[0].sourcePath = "external.bdae";
    rejects([&] { RetailActorScene invalid(bad); });
    bad = fixture();
    bad->model.nodes[0].geometry[0].materials.push_back({"", "", 0});
    rejects([&] { RetailActorScene invalid(bad); });
    bad = fixture();
    bad->model.materialCatalog.clear();
    rejects([&] { RetailActorScene invalid(bad); });
    rejects([&] { body->mesh()->sourceMaterial(2); });
    auto skinSource = fixture();
    CitySkin skin{};
    skin.meshName = "body";
    skin.controllerUid = "body-skin";
    skin.sourceUid = "body";
    skin.bindShape = retailSceneIdentity;
    skin.jointBoundsCm = std::vector<RetailSkinBoundingBox>{};
    skinSource->skins.push_back(skin);
    auto skinned = skinSource->model.nodes.front();
    skinned.name = "skin";
    skinned.instances[0].kind = 2;
    skinned.instances[0].target = "body-skin";
    skinned.geometry[0].materials[0].sourcePath = "ignored-controller-field.bdae";
    skinSource->model.nodes.push_back(skinned);
    ++skinSource->model.visualScenes.front().nodeCount;
    RetailActorScene skinActor(skinSource);
    auto &skinNode = *skinActor.root().findUid("skin")->children().front();
    require(
        &skinNode.mesh()->sourceMaterial(0) == &skinNode.mesh()->baseMesh().sourceMaterial(0) &&
            &skinNode.mesh()->sourceMaterial(0) != &skinActor.root()
                                                        .findUid("body-node")
                                                        ->children()
                                                        .front()
                                                        ->mesh()
                                                        ->sourceMaterial(0),
        "Skin proxies borrow actual fresh base-buffer material, independently of other resources");
    require(skinNode.materialOwner(0)->sourceIndex() == 1,
            "Controller binding uses local source index and ignores unused path");
    auto signSource = fixture();
    signSource->model.path = "./sign.bdae";
    RetailActorScene signActor(signSource);
    auto &signNode = *signActor.root().findUid("body-node")->children().front();
    const auto signColor = signNode.materialOwner(0)->state().diffuse;
    require(signNode.type() != retailSceneMeshType && signNode.materialCount() == 2,
            "Other ordinary runtime type still has actual materials");
    setRetailActorColor(signNode, 0x01020304, 0);
    setRetailActorAlpha(signNode, 0xaa, 0);
    require(signNode.materialOwner(0)->state().diffuse == signColor,
            "Color/alpha recognize exact tags, not materialCount");
    setRetailActorMaterialFlag(signNode, 16, true);
    require(signNode.materialOwner(0)->state().flags & 16,
            "Flags use actual materialCount regardless of runtime tag");
    // Only real nodes/material refs move; the detached owner never retains actor.
    RetailActorGraph graph;
    graph.attachActor(actor);
    graph.registerShadow(*actor, *shadow);
    std::weak_ptr<RetailActorScene> weakActor = actor;
    std::weak_ptr<RetailActorMaterial> weakMaterial = shadowMesh->materialOwner(0);
    auto *raw = actor.get();
    actor.reset();
    graph.releaseActor(*raw, shadow, 17);
    require(weakActor.expired() && !weakMaterial.expired(),
            "Shadow material independently survives dead actor");
    setRetailActorColor(*shadow, 0xabcdef01, 0);
    require(shadowMesh->materialOwner(0)->state().diffuse == 0xabcdef01,
            "Live moved material mutation");
    graph.removeChild(shadow);
    require(weakMaterial.expired(), "Final actual shadow removal releases material");
}
// ---- OG-234: the material type setter and the mesh node pass cache against the original code
// (tests/retail_actor_material_type_original.inc, port/build/reviews/OG-234/og234_oracle.py: GS3DStuff::
// SetMaterialType 0x2dc0a5, ISceneNode::setMaterialType 0x2729b9, setChildrenMaterialType 0x2f7c71,
// notifyMaterialChanged 0x2a26c1, OnRegisterSceneNode 0x2a2a09 / onMaterialChanged 0x2a2dd9 executed).
// The scene: root > visual > {car > {carMesh (A, B, C), door > doorMesh (B, D)}, shadow > shadowMesh (D)},
// materials A..D decoded as types 0, 14, 13, 0; B and D are shared between mesh nodes.
std::shared_ptr<RetailActorSceneSource> typeFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "./types.bdae";
    const std::array<CityMaterialMode, 4> modes{CityMaterialMode::solid, CityMaterialMode::alphaChannel,
                                                CityMaterialMode::additive, CityMaterialMode::solid};
    for (std::size_t i = 0; i < modes.size(); ++i) {
        CityMaterial value;
        value.mode = modes[i];
        m.materialCatalog.push_back({std::string(1, static_cast<char>('A' + i)), value});
    }
    const std::array<std::pair<const char *, std::size_t>, 3> meshes{
        {{"trim", 3}, {"body", 2}, {"shadow-mesh", 1}}};
    for (const auto &[name, buffers] : meshes) {
        CityMesh mesh;
        mesh.name = name;
        mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        for (std::size_t b = 0; b < buffers; ++b)
            mesh.buffers.push_back({"symbol", {0, 1, 2}});
        mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -1, -1}, {1, 1, 1}}};
        m.meshes.push_back(mesh);
    }
    auto node = [](std::string name, int parent, std::string geometry, std::vector<std::uint32_t> materials) {
        CityNode n{};
        n.name = std::move(name);
        n.parent = parent;
        n.rotation = {0, 0, 0, 1};
        n.scale = {1, 1, 1};
        std::vector<CityGeometryRef::MaterialRef> bindings;
        for (const auto index : materials)
            bindings.push_back({"", "", index});
        n.geometry.push_back({"", geometry, std::move(bindings)});
        n.instances.push_back({3, 0, "", geometry, false});
        return n;
    };
    m.nodes.push_back(node("car", -1, "trim", {0, 1, 2}));
    m.nodes.push_back(node("door", 0, "body", {1, 3}));
    m.nodes.push_back(node("shadow", -1, "shadow-mesh", {3}));
    m.visualScenes.push_back({"visual", "visual", 0, m.nodes.size()});
    return result;
}
#include "retail_actor_material_type_original.inc"
void typeOracle() {
    enum Op : std::uint32_t { reg = 1, clearDirty, setType, setChildren, visible, nodeType };
    const std::array<std::array<std::uint32_t, 3>, og234RowCount> script{{
        {reg}, {clearDirty}, {setType, 0, 25}, {reg}, {clearDirty}, {setType, 0, 25}, {reg},
        {setChildren, 4, 0}, {reg}, {setType, 4, 0}, {reg}, {visible, 7, 0}, {setType, 0, 40}, {reg},
        {visible, 7, 1}, {reg}, {setType, 2, 14}, {reg}, {nodeType, 3, 13}, {reg}, {setType, 6, 15}, {reg},
        {setType, 2, 13}, {reg}}};
    RetailActorScene scene(typeFixture());
    auto &root = scene.root();
    // The oracle's preorder: root, visual, car, carMesh, door, doorMesh, shadow, shadowMesh.
    std::vector<RetailActorSceneNode *> nodes;
    std::vector<RetailActorSceneNode *> stack{&root};
    while (!stack.empty()) {
        auto *n = stack.back();
        stack.pop_back();
        nodes.push_back(n);
        for (auto it = n->children().rbegin(); it != n->children().rend(); ++it)
            stack.push_back(*it);
    }
    require(nodes.size() == 8 && nodes[3]->type() == retailSceneMeshType && nodes[3]->materialCount() == 3 &&
                nodes[5]->type() == retailSceneMeshType && nodes[7]->type() == retailSceneMeshType &&
                nodes[4]->uid() == "door" && nodes[3]->materialOwner(1) == nodes[5]->materialOwner(0) &&
                nodes[5]->materialOwner(1) == nodes[7]->materialOwner(0),
            "type fixture: the oracle's preorder nodes and shared materials");
    const std::array<std::size_t, 3> meshes{3, 5, 7};
    const std::array<RetailActorMaterial *, 4> materials{nodes[3]->materialOwner(0).get(),
                                                        nodes[3]->materialOwner(1).get(),
                                                        nodes[3]->materialOwner(2).get(),
                                                        nodes[5]->materialOwner(1).get()};
    RetailMaterialRendererRegistry registry;
    retailCreateMaterialRenderers(registry);
    for (std::size_t r = 0; r < og234RowCount; ++r) {
        const auto [op, a, b] = script[r];
        std::vector<std::uint32_t> row{op, a, b};
        std::map<std::pair<std::size_t, std::size_t>, std::uint32_t> passes;
        switch (op) {
        case reg:
            // retail_actor_scene_draw.cpp's registerNode per collected mesh node: hierarchical visibility,
            // then the +0x155 refresh, then pass 6 / 4 per buffer from the +0x174 cache.
            for (const auto n : meshes)
                if (nodes[n]->visible()) {
                    const auto &cache = refreshRetailActorMaterialPasses(*nodes[n], registry);
                    for (std::size_t i = 0; i < nodes[n]->mesh()->geometry().buffers.size(); ++i)
                        passes[{n, i}] = cache.transparent.at(i) ? 6 : 4;
                }
            break;
        case clearDirty:
            for (auto *material : materials)
                material->state().dirtyFlags = 0;
            break;
        case setType:
            setRetailActorMaterialType(*nodes.at(a), b);
            break;
        case setChildren:
            setRetailActorChildrenMaterialType(*nodes.at(a), b);
            break;
        case visible:
            nodes.at(a)->setVisible(b != 0);
            break;
        case nodeType:
            setRetailActorNodeMaterialType(*nodes.at(a), b);
            break;
        }
        for (const auto n : meshes)
            for (std::size_t i = 0; i < nodes[n]->mesh()->geometry().buffers.size(); ++i)
                row.push_back(passes.count({n, i}) ? passes[{n, i}] : 0);
        for (const auto n : meshes) {
            const auto &cache = nodes[n]->materialPasses();
            row.push_back(cache.changed ? 1 : 0);
            row.push_back(static_cast<std::uint32_t>(cache.transparent.size()));
            for (std::size_t i = 0; i < 3; ++i)
                row.push_back(i < cache.transparent.size() ? cache.transparent[i] : 0xffu);
            row.push_back(cache.transparentCount);
            row.push_back(cache.solidCount);
        }
        for (const auto *material : materials) {
            row.push_back(material->type());
            row.push_back(material->state().dirtyFlags);
        }
        require(row.size() == og234RowWidth, "type oracle row width");
        for (std::size_t k = 0; k < og234RowWidth; ++k)
            if (row[k] != og234Rows[r * og234RowWidth + k])
                throw std::runtime_error("OG-234 material type oracle row " + std::to_string(r) + " word " +
                                         std::to_string(k) + ": native " + std::to_string(row[k]) + ", original " +
                                         std::to_string(og234Rows[r * og234RowWidth + k]));
    }
    // The renderer reads the same word: current().mode is the stored type.
    require(static_cast<std::uint32_t>(materials[0]->current().mode) == materials[0]->type(),
            "one SMaterial +4 word");
    std::cout << "OG-234 material type oracle: " << og234RowCount << " rows of " << og234RowWidth
              << " words match the original.\n";
}
void writeMaterial(const char *model, unsigned phase, const char *role,
                   const RetailActorSceneNode &node, bool dump) {
    if (!dump)
        return;
    const auto &owner = node.materialOwner(0);
    const auto &v = owner->current();
    const auto &m = v.state;
    std::cout << "actor-material " << std::quoted(model) << ' ' << phase << ' ' << role << ' '
              << std::quoted(owner->uid()) << ' ' << owner->sourceIndex() << ' ' << uint32_t(v.mode)
              << ' ' << m.vertexColorControl << ' ' << m.flags << ' ' << m.ambient << ' '
              << m.emissive << ' ' << m.specular << ' ' << m.diffuse << ' ' << m.dirtyFlags << ' '
              << owner.use_count() << '\n';
}
void retail(const std::filesystem::path &directory, bool dump) {
    ResourceFileSystem files(directory);
    for (const char *name : {"char_pthug.bdae", "char_pthug_jail.bdae"}) {
        auto source =
            std::make_shared<RetailActorSceneSource>(*loadRetailActorSceneSource(files, name));
        const auto shadowSource =
            std::find_if(source->model.nodes.begin(), source->model.nodes.end(),
                         [](const auto &n) { return n.name == "shadow-node"; });
        require(shadowSource != source->model.nodes.end(), "Real authored shadow source");
        auto duplicate = *shadowSource;
        duplicate.name = "duplicate-shadow";
        duplicate.parent = -1;
        source->model.nodes.push_back(duplicate);
        ++source->model.visualScenes.back().nodeCount;
        auto actor = std::make_shared<RetailActorScene>(source);
        RetailActorScene clone(source);
        auto *body = actor->root().findMesh();
        auto *shadow = actor->root().findUid("shadow-node");
        auto *duplicateNode = actor->root().findUid("duplicate-shadow");
        auto *shadowMesh = shadow->children().front();
        auto *cloneBody = clone.root().findMesh();
        auto *cloneShadow = clone.root().findUid("shadow-node")->children().front();
        require(body->materialOwner(0)->sourceIndex() == 0 &&
                    shadowMesh->materialOwner(0)->sourceIndex() == 1 &&
                    shadowMesh->materialOwner(0) ==
                        duplicateNode->children().front()->materialOwner(0) &&
                    body->materialOwner(0) != cloneBody->materialOwner(0),
                "Real indexed bindings, source sharing and root-local aliases");
        const auto emit = [&](unsigned phase, bool alive = true) {
            if (alive)
                writeMaterial(name, phase, "body", *body, dump);
            writeMaterial(name, phase, "shadow", *shadowMesh, dump);
            writeMaterial(name, phase, "clone-body", *cloneBody, dump);
            writeMaterial(name, phase, "clone-shadow", *cloneShadow, dump);
        };
        const auto originalClone = cloneBody->materialOwner(0)->state().diffuse;
        const auto embeddedBefore = shadowMesh->mesh()->sourceMaterial(0);
        require(&body->mesh()->sourceMaterial(0) == &body->mesh()->baseMesh().sourceMaterial(0),
                "Real skin proxy/base source material identity");
        RetailActorGraph graph;
        graph.attachActor(actor);
        emit(0);
        setRetailActorColor(*shadow, 0x71563412, 0);
        graph.registerShadow(*actor, *shadow);
        emit(1);
        setRetailActorColor(actor->root(), 0x99887766, 0);
        emit(2);
        require(shadowMesh->materialOwner(0)->state().diffuse == 0x99887766,
                "Detached shadow still shares material with actual remaining alias");
        graph.registerShadow(*actor, *duplicateNode);
        graph.removeChild(duplicateNode);
        setRetailActorColor(actor->root(), 0x01020304, 0);
        setRetailActorAlpha(*shadow, 0x55, 0);
        setRetailActorMaterialFlag(*shadow, 16, true);
        emit(3);
        require(
            shadowMesh->materialOwner(0)->state().diffuse == 0x55887766 &&
                cloneBody->materialOwner(0)->state().diffuse == originalClone,
            "Real traversal no longer reaches shadow after alias removal; other actor unchanged");
        const auto &embedded = shadowMesh->mesh()->sourceMaterial(0);
        require(embedded.vertexColorControl == embeddedBefore.vertexColorControl &&
                    embedded.flags == embeddedBefore.flags &&
                    embedded.diffuse == embeddedBefore.diffuse &&
                    embedded.ambient == embeddedBefore.ambient &&
                    embedded.emissive == embeddedBefore.emissive &&
                    embedded.specular == embeddedBefore.specular &&
                    embedded.dirtyFlags == embeddedBefore.dirtyFlags,
                "Prepared node mutations never change real embedded source buffer");
        if (dump)
            std::cout << "embedded " << std::quoted(name) << ' ' << embedded.vertexColorControl
                      << ' ' << embedded.flags << ' ' << embedded.ambient << ' '
                      << embedded.emissive << ' ' << embedded.specular << ' ' << embedded.diffuse
                      << ' ' << embedded.dirtyFlags << '\n';
        std::weak_ptr<RetailActorScene> weakActor = actor;
        std::weak_ptr<RetailActorMaterial> weakMaterial = shadowMesh->materialOwner(0);
        auto *raw = actor.get();
        actor.reset();
        graph.releaseActor(*raw, shadow, 17);
        require(weakActor.expired() && !weakMaterial.expired(),
                "Real shadow keeps material but no dead actor");
        setRetailActorColor(*shadow, 0xabcdef01, 0);
        emit(4, false);
        graph.removeChild(shadow);
        require(weakMaterial.expired(), "Final real material release after shadow drop");
        if (dump)
            std::cout << "final " << std::quoted(name) << " 1 1\n";
    }
}
void callerControls(const std::filesystem::path &directory, bool dump) {
    ResourceFileSystem files(directory);
    for (const char *name : {"char_pthug.bdae", "char_pthug_jail.bdae"}) {
        RetailActorScene scene(loadRetailActorSceneSource(files, name));
        auto &root = scene.root();
        auto *body = root.findMesh();
        auto *shadow = root.findUid("shadow-node");
        auto *shadowMesh = shadow->children().front();
        for (uint32_t flag : {2, 4, 16})
            setRetailActorMaterialFlag(root, flag, true);
        setRetailActorColor(root, 0xff000000, 3);
        for (uint32_t selector : {0, 1, 2})
            setRetailActorColor(root, 0xffffffff, selector);
        writeMaterial(name, 5, "load-body", *body, dump);
        writeMaterial(name, 5, "load-shadow", *shadowMesh, dump);
        setRetailActorColor(*shadow, 0xff000000, 3);
        for (uint32_t selector : {0, 1, 2})
            setRetailActorColor(*shadow, 0xffffffff, selector);
        setRetailActorMaterialFlag(*shadow, 1024, false);
        setRetailActorMaterialFlag(*shadow, 512, false);
        setRetailActorMaterialFlag(*shadow, 4, true);
        setRetailActorMaterialFlag(*shadow, 16, true);
        writeMaterial(name, 6, "bind-body", *body, dump);
        writeMaterial(name, 6, "bind-shadow", *shadowMesh, dump);
        require(body->mesh()->sourceMaterial(0).emissive == 0 &&
                    shadowMesh->mesh()->sourceMaterial(0).flags == 0x387,
                "Actual caller scalar sequences keep source-buffer state separate");
    }
}
struct BinaryFixture {
    std::vector<unsigned char> bytes = std::vector<unsigned char>(156);
    uint32_t alloc(size_t count) {
        const auto at = static_cast<uint32_t>(bytes.size());
        bytes.resize(at + count);
        return at;
    }
    void word(uint32_t at, uint32_t value) {
        for (unsigned i = 0; i < 4; ++i)
            bytes.at(at + i) = static_cast<unsigned char>(value >> (i * 8));
    }
    void scalar(uint32_t at, float value) {
        uint32_t raw;
        std::memcpy(&raw, &value, 4);
        word(at, raw);
    }
    uint32_t text(const std::string &value) {
        const auto at = alloc((value.size() + 4) & ~size_t(3));
        std::copy(value.begin(), value.end(), bytes.begin() + at);
        return at;
    }
};
uint32_t rawWord(const CityScene &scene, size_t at) {
    require(at + 4 <= scene.bytes.size(), "Independent raw expected-word bounds");
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
        value |= uint32_t(scene.bytes.at(at + i)) << (i * 8);
    return value;
}
std::string rawText(const CityScene &scene, uint32_t at) {
    require(at < scene.bytes.size(), "Independent raw expected-string bounds");
    std::string value;
    for (; at < scene.bytes.size() && scene.bytes[at]; ++at)
        value.push_back(static_cast<char>(scene.bytes[at]));
    require(at < scene.bytes.size(), "Independent raw expected-string terminator");
    return value;
}
void readerFixture() {
    struct Temporary {
        std::filesystem::path path;
        bool owned = false;
        ~Temporary() {
            if (owned) {
                std::error_code error;
                std::filesystem::remove(path / "materials.bdae", error);
                std::filesystem::remove(path, error);
            }
        }
    } temp{std::filesystem::temp_directory_path() /
           ("OpenGangstar-material-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};
    temp.owned = std::filesystem::create_directory(temp.path);
    require(temp.owned, "Create original-layout material fixture");
    BinaryFixture f;
    const auto effects = f.alloc(3 * 88), materials = f.alloc(3 * 64);
    f.word(32 + 60, 3);
    f.word(32 + 64, effects);
    f.word(32 + 68, 3);
    f.word(32 + 72, materials);
    const std::array<std::string, 3> names{"same", "SAME", "same"};
    const std::array<uint32_t, 3> colors{0xff112233, 0xff445566, 0xff778899};
    for (uint32_t i = 0; i < 3; ++i) {
        const auto e = effects + i * 88, m = materials + i * 64, c = f.alloc(4);
        f.word(c, colors[i]);
        f.word(e + 12, c);
        f.word(e + 20, c);
        f.word(e + 28, c);
        f.scalar(e + 56, 1.f);
        f.word(m, f.text(names[i]));
        f.word(m + 24, i);
        f.word(m + 36, UINT32_MAX);
        f.word(m + 40, UINT32_MAX);
    }
    std::copy_n("BRES", 4, f.bytes.begin());
    f.word(4, 0xfffe);
    f.word(8, 32);
    f.word(12, static_cast<uint32_t>(f.bytes.size()));
    f.word(20, 32);
    f.word(24, 32);
    f.word(28, 32);
    {
        std::ofstream file(temp.path / "materials.bdae", std::ios::binary);
        file.write(reinterpret_cast<const char *>(f.bytes.data()),
                   static_cast<std::streamsize>(f.bytes.size()));
        require(bool(file), "Write original-layout material fixture");
    }
    ResourceFileSystem files(temp.path);
    const auto decoded = loadCityScene(files, "materials.bdae");
    require(decoded.materialCatalog.size() == 3 && decoded.materials.size() == 2,
            "Ordered source records must not collapse into name map");
    for (size_t i = 0; i < 3; ++i)
        require(decoded.materialCatalog[i].uid == names[i] &&
                    decoded.materialCatalog[i].material.state.diffuse == colors[i],
                "Exact source-index identity and prepared value");
    require(decoded.materials.at("same").state.diffuse == colors[0],
            "Legacy renderer map retains first duplicate UID");
}
void catalog(const std::filesystem::path &directory, bool dump) {
    ResourceFileSystem files(directory);
    size_t libraries = 0, records = 0;
    for (const auto &entry : std::filesystem::recursive_directory_iterator(directory)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".bdae")
            continue;
        const auto path = std::filesystem::relative(entry.path(), directory).generic_string();
        const auto scene = loadCityScene(files, path);
        const auto count = rawWord(scene, scene.rootOffset + 68),
                   table = rawWord(scene, scene.rootOffset + 72);
        require(scene.materialCatalog.size() == count,
                "Raw source material count differs from ordered decoder catalogue");
        for (uint32_t i = 0; i < count; ++i) {
            const auto uid = rawText(scene, rawWord(scene, table + i * 64));
            const auto &m = scene.materialCatalog[i];
            require(m.uid == uid, "Raw indexed UID/order differs from catalogue");
            if (dump)
                std::cout << "catalog " << std::quoted(path) << ' ' << i << ' ' << std::quoted(uid)
                          << ' ' << uint32_t(m.material.mode) << ' '
                          << m.material.state.vertexColorControl << ' ' << m.material.state.flags
                          << ' ' << m.material.state.ambient << ' ' << m.material.state.emissive
                          << ' ' << m.material.state.specular << ' ' << m.material.state.diffuse
                          << ' ' << m.material.state.dirtyFlags << '\n';
            ++records;
        }
        ++libraries;
    }
    require(libraries != 0, "Retail material enumeration found no original libraries");
    std::cout << "Raw indexed material catalogues: " << libraries << " libraries, " << records
              << " records.\n";
}
} // namespace
// OG-273: SMaterial::setTexture(i, texture) 0x21d7e5 (Vehicle::repair 0x30ba94 / Update 0x314862 through
// CColladaMeshSceneNode::getMaterial 0x2a29dc): 0x21d7f0 `cmp r1, #3; bhi` (layers 0..3 only); 0x21d7f8
// the layer word (SMaterial +8 + 8 * i) compared first; 0x21d7fe..0x21d804 dirty word +0x58 |= 2; 0x21d82c
// the store. Nothing else of the material changes.
void textureLayers() {
    // Layer 0 bound (the effect image), layer 1 an empty name (unbound), layer 2 bound, layer 3 absent.
    auto source = fixture();
    for (auto &entry : source->model.materialCatalog) {
        entry.material.texture = "body.tga";
        entry.material.additionalTextures = {"", "lightmap.tga"};
    }
    auto actor = std::make_shared<RetailActorScene>(source);
    auto &material = *actor->root().findUid("body-node")->children().front()->materialOwner(0);
    const auto texture = material.current().texture;
    const auto type = material.type();
    const auto flags = material.state().flags;
    const int driverA = 0, driverB = 0; // two driver ITexture identities
    require(!material.texture(0) && !material.texture(2), "a bound layer starts as the decoded image");
    require(material.texture(1) == std::optional<const void *>(nullptr) &&
                material.texture(3) == std::optional<const void *>(nullptr),
            "an unbound layer's word starts NULL");
    material.state().dirtyFlags = 0;
    material.setTexture(1, nullptr);
    material.setTexture(3, nullptr);
    require(material.state().dirtyFlags == 0, "NULL over an unbound layer's NULL word changes nothing");
    material.setTexture(0, &driverA);
    require(material.texture(0) == std::optional<const void *>(&driverA) && material.state().dirtyFlags == 2,
            "setTexture stores the layer word and dirties mask 2 only");
    material.state().dirtyFlags = 0;
    material.setTexture(0, &driverA);
    require(material.state().dirtyFlags == 0, "the same texture changes nothing (0x21d7fc beq)");
    material.setTexture(0, &driverB);
    require(material.texture(0) == std::optional<const void *>(&driverB) && material.state().dirtyFlags == 2,
            "a different texture replaces the word");
    material.state().dirtyFlags = 1;
    material.setTexture(4, &driverA);
    material.setTexture(0xffffffffu, &driverA);
    require(material.state().dirtyFlags == 1 && material.texture(0) == std::optional<const void *>(&driverB),
            "a layer above 3 changes nothing (0x21d7f2 bhi)");
    rejects([&] { (void)material.texture(4); });
    material.setTexture(2, nullptr);
    require(material.texture(2) == std::optional<const void *>(nullptr) && material.state().dirtyFlags == 3 &&
                material.texture(1) == std::optional<const void *>(nullptr),
            "a NULL texture over a bound layer is stored on its own layer");
    material.state().dirtyFlags = 0;
    material.setTexture(2, nullptr);
    require(material.state().dirtyFlags == 0, "NULL over NULL changes nothing");
    material.setTexture(3, &driverA);
    require(material.texture(3) == std::optional<const void *>(&driverA) && material.state().dirtyFlags == 2,
            "a texture over an unbound layer's NULL word is stored");
    require(material.current().texture == texture && material.type() == type && material.state().flags == flags,
            "setTexture leaves the decoded binding name, the type and the flags");
    // The unchanged fixture: no decoded image, every word NULL.
    auto plain = std::make_shared<RetailActorScene>(fixture());
    auto &bare = *plain->root().findUid("body-node")->children().front()->materialOwner(0);
    for (std::uint32_t layer = 0; layer < 4; ++layer)
        require(bare.texture(layer) == std::optional<const void *>(nullptr), "an untextured material's words are NULL");
}

// OG-584: the image table numbering the session's identity owner does at a resource's load (RetailTextureIdentities::
// numberImageTable, world_host_boundary.cpp, CResFileManager::updateExternalResources 0x2adb90: every non-empty name in
// record order, once per resource). That owner is not linked into this test; tests/world_host_boundary.cpp checks it.
void numberImageTable(const RetailActorSceneSource &source,
                      const std::function<std::uint32_t(const std::string &)> &identity) {
    for (const auto &image : source.model.images)
        if (!image.empty())
            identity(image);
}

// OG-515: an actor CMaterial's SMaterial word image (retailActorMaterialWords) and the session's texture identity rule:
// the resource's image table numbered in record order at its load, one identity per name (a city name keeps the compile
// stream's), a setTexture store through `stored`. OG-584: the production overload, as RetailWorldSessionBoundary::
// actorMaterialWords calls it.
void og515WordImage() {
    auto source = fixture();
    source->model.images = {"lightmap.tga", "", "body.tga", "unused.tga"};
    for (auto &entry : source->model.materialCatalog) {
        entry.material.texture = "body.tga";
        entry.material.additionalTextures = {"", "lightmap.tga"};
    }
    source->model.materialCatalog[3].material.texture.clear(); // "shadow": untextured
    source->model.materialCatalog[3].material.additionalTextures.clear();
    source->model.materialCatalog[1].material.textureTransforms[0] = {2, 0, 0.5f, 0, 3, 0.25f};
    auto actor = std::make_shared<RetailActorScene>(source);
    auto *body = actor->root().findUid("body-node")->children().front();
    auto &material = *body->materialOwner(0);  // catalog 1
    auto &shadow = *body->materialOwner(1);    // catalog 3
    RetailBatchCityStream stream;
    stream.textures = {"city.tga", "body.tga"};
    std::vector<std::string> extension;
    std::vector<std::string> asked;
    const auto identity = [&](const std::string &name) {
        asked.push_back(name);
        return retailBatchCityTextureIdentity(stream, extension, name);
    };
    const int driverRecord = 0;
    const auto stored = [&](const void *word) -> std::uint32_t {
        require(word == &driverRecord, "OG-515: a setTexture store reaches `stored` with the stored word");
        return 0x0B000000u;
    };
    material.state().flags = 0x1387;
    material.state().ambient = 0x01020304;
    material.state().emissive = 0x05060708;
    material.state().specular = 0x090a0b0c;
    material.state().diffuse = 0x0d0e0f10;
    material.state().vertexColorControl = 0x00000001;
    material.state().dirtyFlags = 0xfc;
    material.setType(13);
    numberImageTable(*source, identity);
    require(extension == std::vector<std::string>{"lightmap.tga", "unused.tga"} && asked.size() == 3,
            "OG-515: the resource's image table is numbered in record order at its load (empty uri skipped; a city "
            "name keeps the stream's identity)");
    asked.clear();
    auto m = retailActorMaterialWords(material, identity, stored);
    require(asked == std::vector<std::string>{"body.tga", "lightmap.tga"},
            "OG-584: the word image asks the identity owner only for the bound layers' names");
    require(m.texture[0] == 0x0A000040u && m.texture[1] == 0 && m.texture[2] == 0x0A000080u && m.texture[3] == 0,
            "OG-515: layer words are the identities of the decoded names (the city's for body.tga), NULL when unbound");
    require(m.word0 == 1 && m.type == 13 && m.flags == 0x1387 && m.ambient == 0x01020304 && m.emissive == 0x05060708 &&
                m.specular == 0x090a0b0c && m.diffuse == 0x0d0e0f10,
            "OG-515: word0, type, flags and colours are the live state's");
    require(m.dirty == (0xfcu | 1u | 2u),
            "OG-515: dirty mask = live (setType's bit 0) | prepareMaterial's setTexture(0, image) bit 1 (OG-599)");
    require(m.word2c == 3 && m.word3c == 0 && m.word40 == 0x3f800000u && m.words44 == std::array<std::uint32_t, 4>{},
            "OG-515: the words the CMaterial never writes keep the SMaterial ctor's");
    require(m.textureMatrix[0] && !m.textureMatrix[0]->identity && m.textureMatrix[0]->m[0] == 2 &&
                m.textureMatrix[0]->m[4] == 0 && m.textureMatrix[0]->m[8] == 0.5f && m.textureMatrix[0]->m[5] == 3 &&
                m.textureMatrix[0]->m[9] == 0.25f && !m.textureMatrix[1],
            "OG-515: a non-identity texture transform is the layer's texture matrix (OG-137's layout)");
    // A second material of the same resource: an untextured one asks no identity.
    asked.clear();
    const auto s = retailActorMaterialWords(shadow, identity, stored);
    require(asked.empty() && extension.size() == 2, "OG-584: an untextured material asks the identity owner nothing");
    require(s.texture == std::array<std::uint32_t, 4>{} && s.dirty == 0xfc,
            "OG-515: an untextured material has NULL words and no setTexture bit 1");
    // A second resource: its new names continue the numbering; a shared name keeps its identity.
    auto otherSource = fixture();
    otherSource->model.images = {"car.tga", "lightmap.tga"};
    for (auto &entry : otherSource->model.materialCatalog)
        entry.material.texture = "car.tga";
    auto other = std::make_shared<RetailActorScene>(otherSource);
    numberImageTable(*otherSource, identity);
    const auto o = retailActorMaterialWords(*other->root().findUid("body-node")->children().front()->materialOwner(0),
                                            identity, stored);
    require(extension == std::vector<std::string>{"lightmap.tga", "unused.tga", "car.tga"} && o.texture[0] == 0x0A000100u,
            "OG-515: a later resource's new names take the next identities");
    // setTexture stores: a texture through `stored`, NULL as 0, on every layer. OG-599: layer 0 too, over a decoded
    // image: CMaterial::get 0x2a2625 re-binds layer 0 only from an effect image (+0x18), which the supplied data never
    // has (get returns at 0x2a2630), so the store is the word the sort reads.
    material.setTexture(0, &driverRecord);
    material.setTexture(2, nullptr);
    material.setTexture(3, &driverRecord);
    m = retailActorMaterialWords(material, identity, stored);
    require(m.texture[0] == 0x0B000000u && (m.dirty & 2u),
            "OG-599: a layer-0 setTexture store over the decoded image (body.tga) stays: `stored`'s identity, bit 1");
    require(m.texture[2] == 0 && m.texture[3] == 0x0B000000u,
            "OG-515: a setTexture store on another layer is `stored`'s identity, a NULL store 0");
    // A NULL store on layer 0 over the decoded image: NULL is the sorted word.
    material.setTexture(0, nullptr);
    m = retailActorMaterialWords(material, identity, stored);
    require(m.texture[0] == 0 && (m.dirty & 2u), "OG-599: a NULL layer-0 store over the decoded image is the NULL word");
    // Layer 0 without a decoded image: the store is the sorted word.
    shadow.setTexture(0, &driverRecord);
    const auto storedShadow = retailActorMaterialWords(shadow, identity, stored);
    require(storedShadow.texture[0] == 0x0B000000u && (storedShadow.dirty & 2u),
            "OG-515: a layer-0 store on a material without an effect image is `stored`'s identity (setTexture's bit 1)");
}

// OG-599: Vehicle::repair / Update's body store (getMaterial(0).setTexture(0, +408 / +412), world_host_vehicle_physics
// setBodyTexture) on a car body whose decoded layer 0 is car_texture.tga: the sorted layer-0 word is the store's
// identity, so a damaged body sorts with car_texture_damage and a repaired one with the repair texture's identity.
// Before OG-599 the word image re-bound layer 0 to the decoded image whatever was stored.
void og599BodyStore() {
    auto source = fixture();
    source->model.images = {"car_texture.tga"};
    for (auto &entry : source->model.materialCatalog)
        entry.material.texture = "car_texture.tga";
    auto actor = std::make_shared<RetailActorScene>(source);
    auto &body = *actor->root().findUid("body-node")->children().front()->materialOwner(0);
    RetailBatchCityStream stream;
    stream.textures = {"city.tga"};
    std::vector<std::string> extension;
    const std::function<std::uint32_t(const std::string &)> identity = [&](const std::string &name) {
        return retailBatchCityTextureIdentity(stream, extension, name);
    };
    numberImageTable(*source, identity);
    // The vehicle's driver records (RetailVideoDriverTextures::getTexture("./car_texture_damage.tga") / repair).
    // Not const and not equal: two distinct driver records whose addresses the store compares (an identical-constant
    // fold must not give them one address).
    int repairRecord = 0, damageRecord = 1;
    const auto stored = [&](const void *word) -> std::uint32_t {
        if (word == &repairRecord)
            return identity("./car_texture.tga");
        if (word == &damageRecord)
            return identity("./car_texture_damage.tga");
        throw std::logic_error("not a driver record");
    };
    const auto decoded = retailActorMaterialWords(body, identity, stored);
    require(decoded.texture[0] == 0x0A000040u && (decoded.dirty & 2u),
            "OG-599: an unstored body sorts with its decoded image and prepareMaterial's bit 1");
    body.setTexture(0, &damageRecord);
    const auto damaged = retailActorMaterialWords(body, identity, stored);
    require(damaged.texture[0] == identity("./car_texture_damage.tga") && damaged.texture[0] != decoded.texture[0] &&
                (damaged.dirty & 2u),
            "OG-599: a damaged body's layer 0 is car_texture_damage's identity (CMaterial::get returns at 0x2a2630)");
    // The sorts compare the words: the damaged body equals a batch SMaterial on car_texture_damage, not the decoded one.
    RetailBatchMaterial damageBatch = damaged, decodedBatch = decoded;
    RetailBatchMaterial damagedCopy = damaged;
    require(retailBatchMaterialMatches(damagedCopy, damageBatch) &&
                !retailBatchMaterialMatches(damagedCopy, decodedBatch),
            "OG-599: SMaterial::matches separates the damaged body from the decoded image's words");
    body.setTexture(0, &repairRecord);
    const auto repaired = retailActorMaterialWords(body, identity, stored);
    require(repaired.texture[0] == identity("./car_texture.tga") && repaired.texture[1] == 0,
            "OG-599: Vehicle::repair's store is the sorted layer-0 word");
    require(extension == std::vector<std::string>{"car_texture.tga", "./car_texture_damage.tga", "./car_texture.tga"},
            "OG-599 fixture: the driver records' names take their own identities");
}

struct SortNode final : RetailSceneRenderNode {
    std::string name;
    std::int32_t vertices = 0;
    float z = 0;
    std::vector<std::string> *log = nullptr;
    std::int32_t automaticCulling() override { return 0; }
    RetailBatchVector absoluteTranslation() override { return {0.f, 0.f, z}; }
    float cameraOffset() override { return 0.f; }
    std::int32_t renderingLayer() override { return 0; }
    void render(void *) override { log->push_back(name); }
    std::int32_t renderVertexCount(void *) override { return vertices; }
};
struct SortHost : RetailSceneDrawAllHost {
    std::int32_t width = 854;
    bool hasVideoDriver() override { return true; }
    void setDepthRange(float, float) override {}
    void setOption(std::uint32_t, bool) override {}
    void drawStencilShadow(bool, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) override {}
    void registerSceneNodes(RetailSceneManager &) override {}
    std::int32_t windowWidth() override { return width; }
};
struct WordsHost final : SortHost {
    std::function<RetailBatchMaterial(const RetailActorMaterial &)> words;
    std::size_t calls = 0;
    RetailBatchMaterial actorMaterialWords(const RetailActorMaterial &m) override {
        ++calls;
        return words(m);
    }
};

// OG-515: CCustomSceneManager::drawAll's sorts over a mixed list (batch SMaterials and actor CMaterials): every actor
// entry's word image is asked once per sort and the order is the oracle-checked OG-144 sort (retailHeapsort over
// RetailSolidEntry / RetailTransparentEntry) of the same images.
void og515Sort() {
    auto source = fixture();
    source->model.images = {"body.tga", "skin.tga"};
    source->model.materialCatalog[0].material.texture = "skin.tga";
    source->model.materialCatalog[1].material.texture = "body.tga";
    source->model.materialCatalog[2].material.texture = "body.tga";
    source->model.materialCatalog[2].material.mode = static_cast<CityMaterialMode>(2);
    auto actor = std::make_shared<RetailActorScene>(source);
    auto *body = actor->root().findUid("body-node")->children().front();
    auto *alias = actor->root().findUid("alias")->children().front();
    auto *caseNode = actor->root().findUid("case")->children().front();
    const RetailActorMaterial *materials[] = {body->materialOwner(0).get(), body->materialOwner(1).get(),
                                              alias->materialOwner(0).get(), caseNode->materialOwner(0).get()};
    RetailBatchCityStream stream;
    stream.textures = {"city.tga", "body.tga"};
    std::vector<std::string> extension;
    const std::function<std::uint32_t(const std::string &)> identity = [&](const std::string &n) {
        return retailBatchCityTextureIdentity(stream, extension, n);
    };
    numberImageTable(*source, identity);
    const auto words = [&](const RetailActorMaterial &m) {
        return retailActorMaterialWords(m, identity,
                                        [](const void *) -> std::uint32_t { throw std::logic_error("no store"); });
    };
    // A city batch SMaterial equal to the body material's image (same words, the shared body.tga identity), so the two
    // entries compare by getRenderVertexCount.
    RetailBatchMaterial city = words(*materials[0]);
    RetailBatchMaterial cityOther;
    cityOther.texture[0] = 0x0A000000u; // city.tga
    cityOther.dirty = 0xfe;
    struct Row { const char *name; std::int32_t vertices; const RetailActorMaterial *actor; RetailBatchMaterial *batch; };
    const std::vector<Row> rowsIn{{"actor-body", 3, materials[0], nullptr},  {"city-equal", 9, nullptr, &city},
                                  {"actor-shadow", 5, materials[1], nullptr}, {"city-other", 7, nullptr, &cityOther},
                                  {"actor-alias", 2, materials[2], nullptr},  {"actor-case", 4, materials[3], nullptr},
                                  {"no-material", 1, nullptr, nullptr}};
    const auto run = [&](SortHost &host, std::vector<std::string> &log, bool transparent) {
        RetailSceneManager manager;
        std::vector<std::unique_ptr<SortNode>> nodes;
        for (std::size_t k = 0; k < rowsIn.size(); ++k) {
            auto node = std::make_unique<SortNode>();
            node->name = rowsIn[k].name;
            node->vertices = rowsIn[k].vertices;
            node->z = transparent ? 10.f : 0.f; // one distance: the transparent order is decided by the SMaterials
            node->log = &log;
            if (rowsIn[k].actor)
                manager.registerNodeForRendering(*node, *rowsIn[k].actor, nullptr, transparent ? 6 : 4);
            else
                manager.registerNodeForRendering(*node, rowsIn[k].batch, nullptr, transparent ? 6 : 4);
            nodes.push_back(std::move(node));
        }
        manager.drawAll(host);
    };
    // The expected orders: the same images through the OG-144 sorts.
    std::vector<RetailBatchMaterial> images;
    images.reserve(rowsIn.size());
    std::vector<RetailBatchMaterial *> imagePointers;
    for (const auto &row : rowsIn)
        imagePointers.push_back(row.actor ? &images.emplace_back(words(*row.actor)) : row.batch);
    std::vector<RetailSolidEntry> solid;
    std::vector<RetailTransparentEntry> trans;
    for (std::uint32_t k = 0; k < rowsIn.size(); ++k) {
        solid.push_back({k, rowsIn[k].vertices, imagePointers[k]});
        trans.push_back({k, 100.f, 0, imagePointers[k]});
    }
    retailHeapsort(solid);
    retailHeapsort(trans);
    std::vector<std::string> expectedSolid, expectedTransparent;
    for (const auto &e : solid)
        expectedSolid.push_back(rowsIn[e.id].name);
    for (const auto &e : trans)
        expectedTransparent.push_back(rowsIn[e.id].name);
    const auto at = [](const std::vector<std::string> &v, const char *n) {
        return std::find(v.begin(), v.end(), n) - v.begin();
    };
    require(at(expectedSolid, "actor-body") < at(expectedSolid, "city-equal"),
            "OG-515 fixture: the equal city / actor SMaterials are ordered by their vertex counts");
    WordsHost host;
    host.words = words;
    std::vector<std::string> log;
    run(host, log, false);
    require(log == expectedSolid, "OG-515: the sorted solid list is the OG-144 sort of the actor word images");
    require(host.calls == 4, "OG-515: drawAll asks every actor entry's word image once per sort");
    log.clear();
    host.calls = 0;
    run(host, log, true);
    require(log == expectedTransparent, "OG-515: the sorted transparent list compares the actor word images on a tie");
    require(host.calls == 4, "OG-515: the transparent sort asks every actor entry's word image once");
    // sWindowWidth 800 or less: no sort, registration order, no word image.
    log.clear();
    host.calls = 0;
    host.width = 800;
    run(host, log, false);
    std::vector<std::string> registration;
    for (const auto &row : rowsIn)
        registration.push_back(row.name);
    require(log == registration && host.calls == 0, "OG-515: an unsorted drawAll asks no word image");
    // A host without a texture identity owner throws only when a sort compares an actor entry.
    SortHost bare;
    log.clear();
    rejects([&] { run(bare, log, false); });
    bare.width = 480;
    log.clear();
    run(bare, log, false);
    require(log == registration, "OG-515: the unsorted drawAll needs no word image owner");
}

int main(int argc, char **argv) {
    try {
        controls();
        textureLayers();
        og515WordImage();
        og599BodyStore();
        og515Sort();
        typeOracle();
        readerFixture();
        if (argc > 1) {
            const bool dump = argc > 2 && std::string(argv[2]) == "--dump";
            retail(argv[1], dump);
            callerControls(argv[1], dump);
            catalog(argv[1], dump);
        }
        std::cout << "Actual actor material ownership checks passed.\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
