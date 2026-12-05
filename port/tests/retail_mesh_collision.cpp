// OG-352: MeshCollision::MeshCollision 0x318eed / checkCollision 0x318f01 / isRayCollideMesh 0x319119
// and CMatrix4<float>::getInverse 0x1c8fcd replayed bit for bit against original execution
// (retail_mesh_collision_original.inc, port/build/reviews/OG-352/og352_oracle.py), the native
// bounds of the original's unchecked reads, and LevelObject::CastRay 0x3179d5's getType mesh
// selection over native actor scene nodes (retailActorNodeCastRayMesh).
#include "retail_mesh_collision.h"
#include "retail_actor_deformation.h"
#include "retail_actor_scene.h"

#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Point = RetailHeightPoint;
using Bits3 = std::array<std::uint32_t, 3>;

struct OriginalInverse {
    std::array<std::uint32_t, 16> m;
    bool identity;
    int result;
    std::array<std::uint32_t, 16> out;
    int outIdentity;
};
struct OriginalBuffer {
    std::uint32_t vertexType, component;
    std::vector<std::uint8_t> bytes;
    std::uint32_t stride;
    Bits3 scale, bias;
    std::vector<std::uint16_t> indices;
};
struct OriginalRay {
    const char *name;
    std::vector<OriginalBuffer> buffers;
    std::array<std::uint32_t, 16> node;
    bool nodeIdentity;
    Bits3 start, end;
    int result;
    Bits3 constructedDirection;
    std::array<std::uint32_t, 10> state; // +8..+0x2c
};
struct OriginalCheck {
    const char *name;
    Bits3 prepareStart, prepareEnd;
    std::array<std::uint32_t, 9> triangle;
    Bits3 start, end;
    int result;
};
#include "retail_mesh_collision_original.inc"
struct OriginalSkinRay {
    int dataset;
    std::uint32_t start[3], end[3];
    int hit;
};
#include "retail_mesh_collision_skin_original.inc"

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> bool throwsNaming(F &&f, const char *text) {
    try {
        f();
    } catch (const std::exception &e) {
        return std::string(e.what()).find(text) != std::string::npos;
    }
    return false;
}
float fromBits(std::uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, 4);
    return value;
}
std::uint32_t toBits(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, 4);
    return bits;
}
Point point(const Bits3 &bits) { return {fromBits(bits[0]), fromBits(bits[1]), fromBits(bits[2])}; }
RetailSceneMatrix matrix(const std::array<std::uint32_t, 16> &bits) {
    RetailSceneMatrix m;
    for (int i = 0; i < 16; ++i)
        m[i] = fromBits(bits[i]);
    return m;
}

class Buffer final : public RetailMeshCollisionBuffer {
  public:
    explicit Buffer(const OriginalBuffer &b) : b(b) {}
    const std::uint16_t *indices() const override { return b.indices.data(); }
    std::uint32_t indexCount() const override { return static_cast<std::uint32_t>(b.indices.size()); }
    std::uint32_t vertexType() const override { return b.vertexType; }
    Point position(std::uint16_t index) const override {
        if (std::size_t(index) * 12 + 12 > b.bytes.size())
            throw std::out_of_range("fixture getPosition past the vertices");
        Point out;
        std::memcpy(out.data(), b.bytes.data() + std::size_t(index) * 12, 12);
        return out;
    }
    RetailMeshCollisionPositions positions() const override {
        RetailMeshCollisionPositions out;
        out.type = b.component;
        out.data = b.component ? b.bytes.data() : nullptr;
        out.stride = b.stride;
        out.size = b.bytes.size();
        out.scale = point(b.scale);
        out.bias = point(b.bias);
        return out;
    }

  private:
    const OriginalBuffer &b;
};
class Mesh final : public RetailMeshCollisionMesh {
  public:
    explicit Mesh(const std::vector<OriginalBuffer> &source) {
        for (const auto &b : source)
            buffers.emplace_back(b);
    }
    std::uint32_t bufferCount() const override { return static_cast<std::uint32_t>(buffers.size()); }
    const RetailMeshCollisionBuffer &buffer(std::uint32_t i) const override { return buffers.at(i); }

  private:
    std::vector<Buffer> buffers;
};
class Node final : public RetailMeshCollisionNode {
  public:
    Node(RetailSceneMatrix m, bool identity) : m(m), identity(identity) {}
    const RetailSceneMatrix &absoluteTransformation() const override { return m; }
    bool absoluteDefinitelyIdentity() const override { return identity; }

  private:
    RetailSceneMatrix m;
    bool identity;
};

std::vector<std::uint32_t> stateBits(const RetailMeshCollision &c) {
    std::vector<std::uint32_t> out;
    for (float v : c.box())
        out.push_back(toBits(v));
    out.push_back(toBits(c.lengthSquared()));
    for (float v : c.direction())
        out.push_back(toBits(v));
    return out;
}

void originalRows() {
    for (const auto &row : originalInverses) {
        RetailSceneMatrix out = retailSceneIdentity;
        bool flag = true;
        const bool result = retailMatrixInverse(matrix(row.m), row.identity, out, flag);
        require(int(result) == row.result, "getInverse result");
        for (int i = 0; i < 16; ++i)
            require(toBits(out[i]) == row.out[i], "getInverse element " + std::to_string(i));
        require(int(flag) == row.outIdentity, "getInverse +0x40 byte");
    }
    for (const auto &row : originalRays) {
        const Mesh mesh(row.buffers);
        const Node node(matrix(row.node), row.nodeIdentity);
        const RetailMeshCollision collision(mesh, node);
        for (int i = 0; i < 3; ++i)
            require(toBits(collision.direction()[i]) == row.constructedDirection[i],
                    std::string("constructor direction: ") + row.name);
        const bool result = collision.isRayCollideMesh(point(row.start), point(row.end));
        require(int(result) == row.result, std::string("isRayCollideMesh result: ") + row.name);
        const auto state = stateBits(collision);
        for (std::size_t i = 0; i < state.size(); ++i)
            require(state[i] == row.state[i], std::string("isRayCollideMesh state word ") + std::to_string(i) + ": " +
                                                  row.name);
    }
    for (const auto &row : originalChecks) {
        const Mesh mesh({});
        const Node node(retailSceneIdentity, true);
        const RetailMeshCollision collision(mesh, node);
        require(!collision.isRayCollideMesh(point(row.prepareStart), point(row.prepareEnd)), "empty mesh misses");
        const RetailMeshCollision::Triangle triangle{point({row.triangle[0], row.triangle[1], row.triangle[2]}),
                                                     point({row.triangle[3], row.triangle[4], row.triangle[5]}),
                                                     point({row.triangle[6], row.triangle[7], row.triangle[8]})};
        require(int(collision.checkCollision(triangle, point(row.start), point(row.end))) == row.result,
                std::string("checkCollision: ") + row.name);
    }
}

void nativeBounds() {
    const auto f = [](float v) { return v; };
    std::vector<std::uint8_t> bytes(3 * 12);
    const float vertices[9] = {f(0), f(0), f(0), f(100), f(0), f(0), f(0), f(100), f(0)};
    std::memcpy(bytes.data(), vertices, sizeof(vertices));
    const Bits3 one{0x3f800000, 0x3f800000, 0x3f800000}, zero{0, 0, 0};
    const Node node(retailSceneIdentity, false);
    // A count that is not a multiple of 3: the original's loop reads past the index list.
    const std::vector<OriginalBuffer> partial{{3, 6, bytes, 12, one, zero, {0, 1, 2, 0}}};
    const Mesh partialMesh(partial);
    require(throwsNaming([&] { RetailMeshCollision(partialMesh, node).isRayCollideMesh({80, 80, 10}, {80, 80, -10}); },
                         "past the buffer's index count"),
            "A partial index triple throws");
    // A hit in the first triangle returns before the partial triple is read.
    require(RetailMeshCollision(partialMesh, node).isRayCollideMesh({20, 20, 10}, {20, 20, -10}),
            "A hit before the partial triple");
    const std::vector<OriginalBuffer> bad{{3, 6, bytes, 12, one, zero, {0, 1, 7}}};
    const Mesh badMesh(bad);
    require(throwsNaming([&] { RetailMeshCollision(badMesh, node).isRayCollideMesh({20, 20, 10}, {20, 20, -10}); },
                         "past the vertex positions"),
            "An index past the vertices throws");
    const Mesh empty({});
    require(throwsNaming(
                [&] {
                    RetailMeshCollision(empty, node).checkCollision({Point{0, 0, 0}, Point{1, 0, 0}, Point{0, 1, 0}},
                                                                    {0, 0, 1}, {0, 0, -1});
                },
                "uninitialized"),
            "checkCollision before isRayCollideMesh throws");
}

// The getType selection over native actor nodes: a 'daem' mesh node (the shadow) and a 'daes' skin
// node (the body), the scene of tests/retail_actor_scene.cpp.
CityNode sceneNode(std::string uid, std::string scope, int parent) {
    CityNode result{};
    result.name = std::move(uid);
    result.jointName = std::move(scope);
    result.parent = parent;
    result.rotation = {0, 0, 0, 1};
    result.scale = {1, 1, 1};
    result.displayName = "display-" + result.name;
    return result;
}
CityMesh sceneMesh(std::string uid) {
    CityMesh result{};
    result.name = std::move(uid);
    result.positions = {{0, 0, 0}, {100, 0, 0}, {0, 100, 0}};
    result.buffers.push_back({"", {0, 1, 2}});
    result.rawBoundsCm = std::array<std::array<float, 3>, 2>{{{0, 0, 0}, {100, 100, 0}}};
    return result;
}
void selection() {
    auto source = std::make_shared<RetailActorSceneSource>();
    auto &scene = source->model;
    scene.path = "./actor.bdae";
    scene.materialCatalog.push_back({"fixture-material", {}});
    scene.meshes = {sceneMesh("body"), sceneMesh("shadow")};
    scene.nodes = {sceneNode("body-node", "", -1), sceneNode("Bip01-node", "Bone1", -1),
                   sceneNode("shadow-node", "", -1)};
    scene.nodes[2].translation = {1000, 0, 0};
    scene.nodes[0].geometry.push_back({"", "body", {{"", "fixture-material", 0}}});
    scene.nodes[0].instances.push_back({2, 0, "", "body-skin", false});
    scene.nodes[2].geometry.push_back({"", "shadow", {{"", "fixture-material", 0}}});
    scene.nodes[2].instances.push_back({3, 0, "", "shadow", false});
    scene.visualScenes.push_back({"visual-uid", "visual-display", 0, 3});
    CitySkin skin{};
    skin.meshName = "body";
    skin.controllerUid = "body-skin";
    skin.bindShape = retailSceneIdentity;
    skin.joints.push_back({1, retailSceneIdentity, "Bone1"});
    source->skins.push_back(skin);
    RetailActorScene actor(source);
    const RetailActorSceneNode *mesh = nullptr, *skinned = nullptr, *other = nullptr;
    for (const auto &n : actor.nodes()) {
        if (n->type() == retailSceneMeshType)
            mesh = n.get();
        else if (n->type() == retailSceneSkinnedMeshType)
            skinned = n.get();
        else if (!other)
            other = n.get();
    }
    require(mesh && skinned && other, "The fixture scene has mesh, skin and other nodes");
    // The mesh node's absolute translation (1000, 0, 0) is inverted into the triangle's space.
    require(retailActorNodeCastRayMesh(*mesh, {1020, 20, 10}, {1020, 20, -10}), "A 'daem' node mesh hit");
    require(!retailActorNodeCastRayMesh(*mesh, {20, 20, 10}, {20, 20, -10}), "A 'daem' node mesh miss");
    // Skinning enabled (byte +0x25 set by the IColladaSkinnedMesh constructor) selects no mesh.
    require(skinned->mesh()->skinningEnabled(), "The skin starts enabled");
    require(retailActorNodeCastRayMesh(*skinned, {5000, 0, 10}, {5000, 0, -10}), "An enabled 'daes' node accepts");
    skinned->mesh()->setSkinningEnabled(false);
    require(throwsNaming([&] { retailActorNodeCastRayMesh(*skinned, {0, 0, 10}, {0, 0, -10}); }, "skinning disabled"),
            "A disabled 'daes' node of a scene without a deformation composition throws");
    require(retailActorNodeCastRayMesh(*other, {5000, 0, 10}, {5000, 0, -10}), "Another node type selects no mesh");
}

// ---- OG-360: a 'daes' node with skinning disabled (the Vehicle body's +324 CustomSkinnedMeshSceneNode)
// selects getMesh 0x2a2679, the CColladaSkinnedMesh, whose CMeshBufferProxy buffers are its process in the
// scene's deformation composition, replayed against retail_mesh_collision_skin_original.inc
// (port/build/reviews/OG-360/og360_oracle.py): dataset 0 disabled without process buffers (the source
// stream borrowed), 1 disabled with process buffers (the skinned output kept), 2 enabled (accept, no mesh
// read), 3 enable then disable, 4 disabled over an absent (deferred morph) source stream.
float flt(std::uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}
Point point(const std::uint32_t (&bits)[3]) { return {flt(bits[0]), flt(bits[1]), flt(bits[2])}; }

// One skin over the oracle's positions / buffers; its holder translated by originalSkinNode's translation;
// one joint (Bip01-node, Bone1) at originalSkinShift with an identity inverse bind and weight 1. A morph
// source (deferred by the default factory: no current stream until prepared) for dataset 4.
std::shared_ptr<RetailActorScene> skinScene(bool morphSource) {
    auto source = std::make_shared<RetailActorSceneSource>();
    auto &model = source->model;
    model.path = morphSource ? "./og360_morph.bdae" : "./og360_skin.bdae";
    model.materialCatalog.push_back({"fixture-material", {}});
    const auto mesh = [](std::string uid) {
        CityMesh result{};
        result.name = std::move(uid);
        result.floatNormals = true;
        for (const auto &p : originalSkinPositions) {
            result.positions.push_back(point(p));
            result.normals.push_back({0, 0, 1});
        }
        result.buffers.push_back({"", {std::begin(originalSkinBuffer0), std::end(originalSkinBuffer0)}});
        result.buffers.push_back({"", {std::begin(originalSkinBuffer1), std::end(originalSkinBuffer1)}});
        result.rawBoundsCm = RetailSkinBoundingBox{{{0, 0, 0}, {300, 100, 50}}};
        return result;
    };
    model.meshes.push_back(mesh("body"));
    if (morphSource) {
        model.meshes.push_back(mesh("target"));
        model.morphControllers.push_back({"morph", "body", 0, {{1, 0}}});
    }
    model.nodes = {sceneNode("body-node", "", -1), sceneNode("Bip01-node", "Bone1", -1)};
    model.nodes[0].translation = {flt(originalSkinNode[12]), flt(originalSkinNode[13]), flt(originalSkinNode[14])};
    model.nodes[1].translation = {flt(originalSkinShift[0]), flt(originalSkinShift[1]), flt(originalSkinShift[2])};
    model.nodes[0].geometry.push_back({"", "body", {{"", "fixture-material", 0}, {"", "fixture-material", 0}}});
    model.nodes[0].instances.push_back({2, 0, "", "body-skin", false});
    model.visualScenes.push_back({"visual-uid", "visual-display", 0, model.nodes.size()});
    CitySkin skin{};
    skin.meshName = "body";
    skin.controllerUid = "body-skin";
    skin.sourceUid = morphSource ? "morph" : "body";
    skin.bindShape = retailSceneIdentity;
    skin.joints.push_back({1, retailSceneIdentity, "Bone1"});
    skin.vertices.resize(std::size(originalSkinPositions), {{0, 1}});
    skin.jointBoundsCm = std::vector<RetailSkinBoundingBox>{};
    source->skins.push_back(std::move(skin));
    return std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(source));
}

struct SkinRig {
    std::shared_ptr<RetailActorScene> scene;
    std::shared_ptr<RetailActorDeformationPipeline> pipeline;
    RetailActorSceneNode *node = nullptr;
    RetailDeformationMesh *process = nullptr;
    explicit SkinRig(bool morphSource = false) : scene(skinScene(morphSource)) {
        for (const auto &n : scene->nodes())
            if (n->type() == retailSceneSkinnedMeshType)
                node = n.get();
        require(node && node->mesh() && node->mesh()->skin(), "OG-360: the fixture has a 'daes' skin node");
        pipeline = RetailActorDeformationPipeline::create(scene);
        process = &pipeline->process(*node->mesh());
        scene->root().updateAbsolutePosition(true);
        for (int k = 0; k < 16; ++k)
            require(std::memcmp(&node->absolute()[k], &originalSkinNode[k], 4) == 0,
                    "OG-360: the skin node's absolute matrix is the oracle's");
        require(!node->absoluteIdentityHint(), "OG-360: the oracle node's +0x40 byte is clear");
    }
    // The current position stream of each proxy, as the oracle's +0x10 arrays hold it.
    void requirePositions(const char *what, bool present, const Point &shift) {
        for (std::size_t slot = 0; slot < process->bufferCount(); ++slot) {
            const auto view = process->view(slot);
            require(view.positionsPresent() == present, what);
            if (!present)
                continue;
            const auto &stream = view.streams().currentPositions;
            require(stream.size() == std::size(originalSkinPositions), what);
            // The process output covers the buffer's own vertex range, which its indices stay in.
            for (std::size_t i = view.firstVertex(); i < view.endVertex(); ++i) {
                const auto p = point(originalSkinPositions[i]);
                for (int a = 0; a < 3; ++a)
                    require(stream[i][a] == p[a] + shift[a], what);
            }
        }
    }
    void replay(int dataset) {
        std::size_t count = 0;
        for (const auto &row : originalSkinRays) {
            if (row.dataset != dataset)
                continue;
            ++count;
            const bool hit = retailActorNodeCastRayMesh(*node, point(row.start), point(row.end));
            if (hit != (row.hit != 0))
                throw std::runtime_error("OG-360 dataset " + std::to_string(dataset) + " ray " +
                                         std::to_string(count) + ": native " + std::to_string(hit) +
                                         ", original " + std::to_string(row.hit));
        }
        require(count != 0, "OG-360: the dataset has rows");
    }
};

void skinSelection() {
    const Point none{0, 0, 0};
    {
        SkinRig rig; // 0: the deferred skin has no process buffers (byte36 clear)
        require(!rig.process->processBuffersPresent(), "OG-360 dataset 0: no process buffers");
        rig.process->setSkinningEnabled(false);
        rig.requirePositions("OG-360 dataset 0: disable borrows the source stream", true, none);
        rig.replay(0);
    }
    {
        SkinRig rig; // 1: a render step's process buffers (byte36 set), then the disable keeps them
        for (std::size_t slot = 0; slot < rig.process->bufferCount(); ++slot)
            rig.process->prepare(1, slot);
        require(rig.process->processBuffersPresent(), "OG-360 dataset 1: process buffers present");
        rig.process->setSkinningEnabled(false);
        const auto shift = point(originalSkinShift);
        rig.requirePositions("OG-360 dataset 1: disable keeps the skinned output", true, shift);
        rig.replay(1);
    }
    {
        SkinRig rig; // 2: enabled accepts before any mesh read; 3: enable, then disable again
        rig.process->setSkinningEnabled(true);
        rig.requirePositions("OG-360 dataset 2: enable clears the borrowed stream", false, none);
        rig.replay(2);
        rig.process->setSkinningEnabled(false);
        rig.replay(3);
    }
    {
        SkinRig rig(true); // 4: the source is a deferred morph without a current stream
        rig.process->setSkinningEnabled(false);
        rig.requirePositions("OG-360 dataset 4: the borrowed source stream is absent", false, none);
        rig.replay(4);
    }
    {
        // No composition: the getMesh 0x2a2679 skin has no CMeshBufferProxy owner, which throws.
        auto scene = skinScene(false);
        RetailActorSceneNode *node = nullptr;
        for (const auto &n : scene->nodes())
            if (n->type() == retailSceneSkinnedMeshType)
                node = n.get();
        node->mesh()->setSkinningEnabled(false);
        require(throwsNaming([&] { retailActorNodeCastRayMesh(*node, {0, 0, 10}, {0, 0, -10}); },
                             "no live deformation composition"),
                "OG-360: a disabled skin without a composition throws");
    }
}
} // namespace

int main() {
    try {
        originalRows();
        nativeBounds();
        selection();
        skinSelection();
    } catch (const std::exception &e) {
        std::cerr << "retail_mesh_collision_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "MeshCollision rows passed: " << std::size(originalInverses) << " getInverse, "
              << std::size(originalRays) << " isRayCollideMesh, " << std::size(originalChecks) << " checkCollision, " << std::size(originalSkinRays)
              << " OG-360 skin proxy rays.\n";
    return 0;
}
