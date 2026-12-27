// OG-231: RetailActorScene's collada::CParticleSystemSceneNode, particle_system::CForceSceneNode,
// collada::CLightSceneNode and CustomBillboardSceneNode nodes (ACTOR_SCENE.md "OG-231").
//
// Synthetic: the createNode billboard selection by factory, the CustomBillboardSceneNode state
// against RetailCustomBillboard for the same inputs, and the draw-list registration of a billboard.
// --assets: every retail .bdae through RetailActorScene with each factory; every particle scene's
// node against a particle system of its own (cityParticleSystem + RetailParticleSystem::renderData) over
// the same frames; every billboard-bearing library scene.
#include "retail_actor_scene_draw.h"
#include "retail_actor_deformation.h"
#include "retail_actor_resource.h"
#include "bres_animation.h"
#include "filesystem.h"
#include "retail_animation.h"
#include "retail_particles.h"
#include "retail_visibility.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {
void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
template<class F> std::string rejects(F action, const std::string& what) {
    try { action(); } catch (const std::exception& error) { return error.what(); }
    throw std::runtime_error("Expected explicit rejection: " + what);
}
// OG-663: a video driver that records what collada::CParticleSystemSceneNode::render 0x2ab179 calls.
struct ParticleDriver final : RetailActorMeshDriver {
    std::optional<RetailSceneMatrix> camera;
    std::vector<std::string> log;
    std::optional<RetailSceneMatrix> world;
    const RetailActorMaterial* material = nullptr;
    std::vector<RetailParticleVertex> vertices;
    std::vector<std::uint16_t> indices;
    void setTransform(const RetailSceneMatrix& matrix) override { log.push_back("setTransform"); world = matrix; }
    void setMaterial(const RetailActorMaterial& value) override { log.push_back("setMaterial"); material = &value; }
    void drawMeshBuffer(RetailActorSceneNode&, std::size_t) override { log.push_back("drawMeshBuffer"); }
    void drawSkinMeshBuffer(RetailActorSceneNode&, std::size_t, const RetailDeformationView&, std::uint32_t) override {
        log.push_back("drawSkinMeshBuffer");
    }
    const RetailActorDeformationPipeline& deformation(RetailActorSceneNode&) override {
        throw std::logic_error("no particle deformation");
    }
    std::optional<RetailSceneMatrix> activeCameraView(const RetailActorSceneNode&) override {
        log.push_back("activeCameraView");
        return camera;
    }
    void drawParticles(RetailActorSceneNode&, std::vector<RetailParticleVertex> v, std::vector<std::uint16_t> i) override {
        log.push_back("drawParticles");
        vertices = std::move(v);
        indices = std::move(i);
    }
};
// OG-663: a driver without the particle calls (the two defaults).
struct NoParticleDriver final : RetailActorMeshDriver {
    void setTransform(const RetailSceneMatrix&) override {}
    void setMaterial(const RetailActorMaterial&) override {}
    void drawMeshBuffer(RetailActorSceneNode&, std::size_t) override {}
    void drawSkinMeshBuffer(RetailActorSceneNode&, std::size_t, const RetailDeformationView&, std::uint32_t) override {}
    const RetailActorDeformationPipeline& deformation(RetailActorSceneNode&) override {
        throw std::logic_error("no particle deformation");
    }
};
std::uint32_t bits(float value) { std::uint32_t r; std::memcpy(&r, &value, 4); return r; }
template<std::size_t N> bool same(const std::array<float, N>& a, const std::array<float, N>& b) {
    for (std::size_t i = 0; i < N; ++i) if (bits(a[i]) != bits(b[i])) return false;
    return true;
}
RetailMaterialRendererRegistry builtIns() {
    RetailMaterialRendererRegistry registry;
    retailCreateMaterialRenderers(registry);
    return registry;
}
constexpr std::uint32_t meshType = retailSceneMeshType;

// ---- synthetic: billboard selection and the CustomBillboardSceneNode contract ----
std::shared_ptr<RetailActorSceneSource> billboardFixture() {
    auto source = std::make_shared<RetailActorSceneSource>(); auto& model = source->model;
    model.path = "./bb.bdae";
    CityMaterial material; material.mode = CityMaterialMode::solid; material.texture = "bb.tga";
    model.materialCatalog.push_back({"material", material});
    CityMesh mesh; mesh.name = "quad";
    for (unsigned i = 0; i < 4; ++i) { mesh.positions.push_back({float(i), 0, 0}); mesh.texCoords.push_back({0, 0}); }
    mesh.buffers.push_back({"", {0, 1, 2, 0, 2, 3}});
    mesh.rawBoundsCm = RetailSkinBoundingBox{{{0, 0, 0}, {3, 0, 0}}};
    model.meshes.push_back(std::move(mesh));
    CityNode billboard{}; billboard.name = "tree-node"; billboard.displayName = "tree"; billboard.parent = -1;
    billboard.translation = {10, 20, 30}; billboard.rotation = {0, 0, 0, 1}; billboard.scale = {1, 1, 1};
    billboard.userProperties = "lod=1;billboard=1;";
    billboard.geometry.push_back({{}, "quad", {{{}, "material", 0}}});
    billboard.instances.push_back({3, 0, {}, "quad", false});
    CityNode plain = billboard; plain.name = "plain-node"; plain.userProperties = "billboard=0";
    plain.translation = {0, 0, 0};
    model.nodes = {billboard, plain};
    model.visualScenes.push_back({"visual", "visual", 0, model.nodes.size()});
    return source;
}

void synthetic() {
    const auto source = billboardFixture();
    const auto registry = builtIns();
    // DefaultFactory: two ordinary containers.
    {
        RetailActorScene scene(source, RetailActorNodeFactory::colladaDefault);
        std::size_t containers = 0;
        for (const auto& node : scene.nodes()) {
            require(!node->customBillboard(), "DefaultFactory built a CustomBillboardSceneNode");
            containers += node->type() == retailActorContainerType && node->sourceIndex();
        }
        require(containers == 2, "DefaultFactory containers");
        require(retailActorSceneDrawList(scene, nullptr, registry).surfaces.size() == 2, "DefaultFactory draws both meshes");
    }
    for (const auto factory : {RetailActorNodeFactory::gameFactory, RetailActorNodeFactory::carFactory}) {
        RetailActorScene scene(source, factory);
        RetailActorSceneNode* billboard = nullptr;
        for (const auto& node : scene.nodes())
            if (node->customBillboard()) { require(!billboard, "one billboard"); billboard = node.get(); }
        require(billboard && billboard->type() == retailActorRootType, "billboard=1 selects CustomBillboardSceneNode");
        require(billboard->uid() == "./bb.bdae" && billboard->scope().empty() && billboard->name() == "tree",
                "CRootSceneNode::getUID is the database's; setName(SNode+4)");
        require(scene.root().findUid("tree-node") == nullptr, "the billboard SNode UID is not a node UID");
        require(!billboard->visible() && !billboard->locallyVisible(), "ctor setParent(NULL) hides the node");
        require(!billboard->children().at(0)->visible(), "billboard children inherit the hidden state");
        require(same(billboard->position(), std::array<float, 3>{10, 20, 30}), "constructNode TRS on the billboard");
        // Hidden mesh children do not register; the visible plain container's mesh does.
        auto list = retailActorSceneDrawList(scene, nullptr, registry);
        require(list.surfaces.size() == 1 && list.registrations.at(0).node->parent()->uid() == "plain-node",
                "only the plain container's mesh registers while the billboard is hidden");
        // OnAnimate of a hidden billboard needs no camera and only stores the time.
        RetailCustomBillboard reference;
        scene.root().onAnimate(100);
        reference.setVisible(false);
        reference.onAnimate({100, {}, {}, {}});
        require(billboard->customBillboard()->lastTime() == reference.lastTime(), "hidden OnAnimate stores the time");
        // setParent(non-NULL): shown, animation armed; then OnAnimate needs the CameraManager camera.
        RetailActorScene other(source, RetailActorNodeFactory::colladaDefault);
        auto* parent = other.nodes().at(2).get();
        parent->setPosition({1, 2, 3});
        billboard->setBillboardParent(parent);
        billboard->setBillboardParentOffsetZ(250);
        billboard->setBillboardLength(40);
        reference.setParent(reinterpret_cast<std::uintptr_t>(parent));
        reference.setParentOffsetZ(250);
        reference.setLength(40);
        require(billboard->visible() && billboard->children().at(0)->visible(), "setParent shows the subtree");
        require(retailActorSceneDrawList(scene, nullptr, registry).surfaces.size() == 2, "shown billboard mesh registers");
        rejects([&] { scene.root().onAnimate(116); }, "visible billboard without a camera");
        const RetailActorBillboardCamera camera{{100, -50, 70}, {-20, 300, 10}};
        scene.setBillboardCamera([&] { return camera; });
        for (std::uint32_t time : {132u, 150u, 171u, 199u, 230u}) {
            scene.root().onAnimate(time);
            const auto expected = reference.onAnimate({time, camera.position, camera.target, parent->position()});
            const auto& state = *billboard->customBillboard();
            require(expected.ran && state.time() == reference.time() && state.active() == reference.active() &&
                    state.lastTime() == reference.lastTime(), "billboard clock equals RetailCustomBillboard");
            require(same(billboard->rotation(), expected.rotation), "camera-facing rotation");
            require(expected.position && same(billboard->position(), *expected.position), "parent follow position");
        }
        require(same(billboard->rotation(), retailCustomBillboardRotation(camera.position, camera.target)),
                "rotation is retailCustomBillboardRotation");
        // The billboard's absolute matrix is ISceneNode::OnAnimate's update over the new TRS.
        CityNode trs{}; trs.translation = billboard->position(); trs.rotation = billboard->rotation(); trs.scale = {1, 1, 1};
        const auto expectedAbsolute = retailSceneMultiply(billboard->parent()->absolute(), retailSceneRelative(trs));
        require(same(billboard->absolute(), expectedAbsolute), "billboard absolute after OnAnimate");
        billboard->setBillboardParent(nullptr);
        require(!billboard->visible(), "setParent(NULL) hides");
    }
    std::cout << "synthetic billboard checks passed\n";
}

// ---- --assets ----
const char* factoryName(RetailActorNodeFactory factory) {
    switch (factory) {
    case RetailActorNodeFactory::colladaDefault: return "default";
    case RetailActorNodeFactory::gameFactory: return "game";
    case RetailActorNodeFactory::carFactory: return "car";
    }
    return "?";
}
bool particleEqual(const RetailParticle& a, const RetailParticle& b) {
    return same(a.position, b.position) && same(a.velocity, b.velocity) && a.color == b.color &&
           same(a.textureTransform, b.textureTransform) && bits(a.animOffset) == bits(b.animOffset) &&
           bits(a.animLength) == bits(b.animLength) && bits(a.age) == bits(b.age) && bits(a.life) == bits(b.life) &&
           bits(a.size) == bits(b.size) && bits(a.targetSize) == bits(b.targetSize);
}
bool vertexEqual(const CityVertex& a, const CityVertex& b) {
    return same(a.position, b.position) && same(a.uv, b.uv) && same(a.color, b.color) && same(a.normal, b.normal);
}

// The BirthRate the scene's animation library gives at `time`: SChannel+8 28 (constructAnimation 0x297495), read as
// RetailColladaAnimator::applyAnimationValues reads it. An emitter without that track keeps the authored setting.
float birthRateAt(const CityAnimationLibrary& library, float authored, std::int32_t time) {
    const auto track = std::find_if(library.tracks.begin(), library.tracks.end(), [](const auto& t) {
        return t.property == 28 && t.transform == CityAnimationTransform::emitterParameter;
    });
    if (track == library.tracks.end() || track->keys.empty()) return authored;
    return sampleRetailAnimationLibraryTrack(*track, time, track->interpolationSelector
        ? RetailAnimationInterpolation::linear : RetailAnimationInterpolation::step)[0];
}

// The four vertices and two triangles of each particle as the draw list must hold them: getRenderData
// 0x2aa7a1's quads (position, normal, UV, the A8R8G8B8 color as RGBA) in the order of its index list.
std::vector<CityVertex> expandedQuads(const RetailParticleSystem& system, const std::array<float, 16>& view,
                                      std::uint32_t diffuse) {
    std::vector<RetailParticleVertex> quads;
    std::vector<std::uint16_t> indices;
    system.renderData(view, diffuse, quads, indices);
    require(quads.size() == system.particles().size() * 4 && indices.size() == system.particles().size() * 6,
            "getRenderData: four vertices and two triangles for each particle");
    std::vector<CityVertex> result;
    for (const auto index : indices) {
        const auto& quad = quads.at(index);
        CityVertex vertex{quad.position, quad.uv, retailMaterialRgba(quad.color)};
        vertex.normal = quad.normal;
        result.push_back(vertex);
    }
    return result;
}

// The particle node against a second system for the same inputs: cityParticleSystem over the same decoded
// scene, driven with the node's AbsoluteTransformation and the same OnAnimate times, and its quads.
struct ParticleStats { std::size_t frames = 0, particleWords = 0, vertices = 0, draws = 0; };
void compareParticles(ResourceFileSystem& files, const RetailMaterialRendererRegistry& registry,
                      const std::string& path, ParticleStats& stats) {
    auto resource = RetailActorLoadedResource::load(files, path);
    RetailActorScene scene(resource, RetailActorNodeFactory::gameFactory);
    require(scene.particleSystems().size() == 1, path + ": one CParticleSystemSceneNode");
    auto* node = scene.particleSystems().front();
    const auto& state = *node->particleSystem();
    const auto& model = scene.source().model;
    require(node->type() == retailActorParticleType && node->uid() == model.particleEmitters.at(0).name &&
            state.emitterIndex() == 0 && node->renderingLayer() == 0, path + ": emitter node identity");
    require(node->parent() && node->parent()->type() == retailActorContainerType && node->parent()->sourceIndex(),
            path + ": the emitter is a child of its SNode container");
    const auto& emitters = model.nodes.at(*node->parent()->sourceIndex()).particleEmitters;
    require(std::find(emitters.begin(), emitters.end(), state.emitterName()) != emitters.end(),
            path + ": the container's SInstanceEmitter");
    require(node->materialCount() == 1, path + ": one bound material");
    const auto& material = node->materialOwner(0)->current();
    require(model.materials.size() == 1, path + ": one decoded material");
    const auto& decodedMaterial = model.materials.begin()->second;
    require(material.mode == cityParticleMaterialMode(decodedMaterial.mode), path + ": prepareMaterial type conversion");
    require(!(node->materialOwner(0)->state().flags & 2), path + ": prepareMaterial setFlag(2, false)");
    require(material.state.diffuse == decodedMaterial.state.diffuse, path + ": material color84");
    // One texture: the material's, or the scene's one image where the material names none.
    const auto sceneTexture = !decodedMaterial.texture.empty() ? decodedMaterial.texture
                              : model.images.size() == 1       ? model.images.front() : std::string();
    require(!sceneTexture.empty() && material.texture == sceneTexture, path + ": the particle's texture");
    std::cout << path << ": material type " << static_cast<uint32_t>(decodedMaterial.mode) << " -> "
              << static_cast<uint32_t>(material.mode) << " texture '" << material.texture << "' scene texture '"
              << sceneTexture << "' forces " << state.forceNames().size() << " bound " << state.boundForces().size() << '\n';

    const std::array<float, 16> view{0.8f, 0.1f, -0.59f, 0, -0.3f, 0.95f, -0.08f, 0, 0.52f, 0.29f, 0.8f, 0,
                                     -120, 35, -900, 1};
    if (!state.forceNames().empty()) {
        require(state.boundForces().size() == state.forceNames().size(), path + ": attach bound the force nodes");
        for (auto* force : state.boundForces())
            require(force->type() == retailActorForceType && force->force() && force->force()->type == 0,
                    path + ": a CGravityForceSceneNode");
        const auto error = rejects([&] { scene.root().onAnimate(16); }, path + ": PForce application");
        require(error.find("applyPForces") != std::string::npos, path + ": the force rejection names PForcesModel");
        // Nothing was generated: registration still happens (no visibility test), nothing is drawn.
        const auto list = retailActorSceneDrawList(scene, nullptr, registry, view);
        require(list.surfaces.empty(), path + ": an empty system draws nothing");
        return;
    }
    auto reference = cityParticleSystem(model);
    const auto library = loadCityAnimationLibrary(files, path);
    auto* container = node->parent();
    const auto origin = container->position();
    std::vector<std::uint32_t> times;
    for (std::uint32_t t = 0, i = 0; i < 90; ++i) { t += 12 + (i * 7) % 29; times.push_back(t); }
    times[70] = times[69] - 400; // A backwards time: IParticleSystem::update re-inits.
    for (std::size_t frame = 0; frame < times.size(); ++frame) {
        const auto f = static_cast<float>(frame);
        container->setPosition({origin[0] + f * 3.5f, origin[1] - f, origin[2] + 0.25f * f});
        container->setRotation({0, 0, std::sin(f * 0.05f), std::cos(f * 0.05f)});
        // The authored SEmitter BirthRate is the BirthRate track's; the scene animator that drives
        // it is unattached (PARTICLES.md), so the test sets the value that the animator would.
        const auto birthRate = birthRateAt(library, model.particleEmitters[0].birthRate,
                                           static_cast<std::int32_t>(times[frame] % 1000));
        node->particleSystem()->system().settings.birthRate = birthRate;
        reference.settings.birthRate = birthRate;
        scene.root().onAnimate(times[frame]);
        const auto world = node->absolute();
        reference.worldMatrix = &world;
        reference.onAnimate(times[frame]);
        require(state.lastAnimateTime() == times[frame], path + ": OnAnimate +0x15c");
        const auto& a = state.system().particles();
        const auto& b = reference.particles();
        require(a.size() == b.size() && state.system().seed() == reference.seed(), path + ": particle count/seed");
        for (std::size_t i = 0; i < a.size(); ++i) require(particleEqual(a[i], b[i]), path + ": particle words");
        stats.particleWords += a.size() * 19;
        ++stats.frames;
        if (frame % 5) continue;
        if (!a.empty())
            rejects([&] { retailActorSceneDrawList(scene, nullptr, registry); }, path + ": a particle draw without camera information");
        const auto list = retailActorSceneDrawList(scene, nullptr, registry, view);
        // OG-663: the one render 0x2ab179 into a driver's calls: the camera, setTransform(WORLD, identity),
        // setMaterial(getMaterial(0)), and the draw only with particles (0x2ab260).
        for (const bool camera : {true, false}) {
            ParticleDriver driver;
            if (camera) driver.camera = view;
            retailActorSceneNodeRender(*node, nullptr, driver);
            std::vector<std::string> calls{"activeCameraView", "setTransform", "setMaterial"};
            if (!a.empty()) calls.push_back("drawParticles");
            require(driver.log == calls && driver.world == retailSceneIdentity &&
                        driver.material == node->materialOwner(0).get(),
                    path + ": render 0x2ab179's driver calls");
            std::vector<RetailParticleVertex> quads;
            std::vector<std::uint16_t> quadIndices;
            reference.renderData(camera ? view : retailSceneIdentity, decodedMaterial.state.diffuse, quads, quadIndices);
            require(driver.vertices.size() == a.size() * 4 && driver.indices == quadIndices &&
                        driver.vertices.size() == quads.size(),
                    path + ": drawVertexPrimitiveList of 4N vertices and 6N indices");
            for (std::size_t i = 0; i < quads.size(); ++i)
                require(same(driver.vertices[i].position, quads[i].position) && same(driver.vertices[i].normal, quads[i].normal) &&
                            same(driver.vertices[i].uv, quads[i].uv) && driver.vertices[i].color == quads[i].color,
                        path + ": the drawn quads are getRenderData's over the camera's view");
            if (a.empty()) continue;
            // The conversion the switch-on frame uses is the switch-off list's.
            RetailActorDrawList converted;
            retailActorDrawListParticles(converted, registry, *node, driver.vertices, driver.indices, *driver.material);
            const auto expected = retailActorSceneDrawList(scene, nullptr, registry, driver.camera);
            require(converted.indices == expected.indices && converted.surfaces.size() == 1 &&
                        converted.vertices.size() == expected.vertices.size() &&
                        converted.surfaces[0].materialMode == expected.surfaces.at(0).materialMode &&
                        converted.surfaces[0].texture == expected.surfaces[0].texture,
                    path + ": retailActorDrawListParticles equals the switch-off list");
            for (std::size_t i = 0; i < converted.vertices.size(); ++i)
                require(vertexEqual(converted.vertices[i], expected.vertices[i]), path + ": converted particle vertex");
            // A second system in the same list (the frame's other emitters): its indices address its own vertices.
            retailActorDrawListParticles(converted, registry, *node, driver.vertices, driver.indices, *driver.material);
            require(converted.surfaces.size() == 2 && converted.surfaces[1].firstIndex == quadIndices.size() &&
                        converted.surfaces[1].indexCount == quadIndices.size() &&
                        converted.indices.size() == 2 * quadIndices.size() && converted.vertices.size() == 2 * quads.size(),
                    path + ": the second system's range");
            for (std::size_t i = 0; i < quadIndices.size(); ++i)
                require(converted.indices[quadIndices.size() + i] == quads.size() + quadIndices[i],
                        path + ": the second system's indices");
            NoParticleDriver none;
            require(rejects([&] { retailActorSceneNodeRender(*node, nullptr, none); }, path + ": no particle calls")
                            .find("0x2ab179") != std::string::npos &&
                        rejects([&] { none.RetailActorMeshDriver::drawParticles(*node, {}, {}); }, path + ": no particle draw")
                                .find("0x2ab2a0") != std::string::npos,
                    path + ": a driver without the particle calls stops");
        }
        const auto quads = expandedQuads(reference, view, decodedMaterial.state.diffuse);
        const auto written = quads.size();
        if (a.empty()) { require(list.surfaces.empty() && written == 0, path + ": empty"); continue; }
        require(list.surfaces.size() == 1 && list.registrations.at(0).node == node, path + ": one particle surface");
        const auto& surface = list.surfaces[0];
        require(surface.indexCount == written && list.registrations[0].worldIdentity &&
                list.registrations[0].sourceEnd == a.size() * 4, path + ": 2N triangles over 4N vertices");
        require(surface.materialMode == cityParticleMaterialMode(decodedMaterial.mode) && surface.material &&
                surface.primaryStreamPresent, path + ": particle surface material");
        for (uint32_t i = 0; i < surface.indexCount; ++i)
            require(vertexEqual(list.vertices.at(list.indices.at(surface.firstIndex + i)), quads[i]),
                    path + ": particle vertex equals the second system's quad");
        // No active camera: render 0x2ab2ea copies the identity matrix.
        const auto identity = retailActorSceneDrawList(scene, nullptr, registry, std::nullopt);
        const auto plain = expandedQuads(reference, retailSceneIdentity, decodedMaterial.state.diffuse);
        require(identity.surfaces.at(0).indexCount == plain.size(), path + ": identity view index count");
        for (uint32_t i = 0; i < identity.surfaces.at(0).indexCount; ++i)
            require(vertexEqual(identity.vertices.at(identity.indices.at(i)), plain[i]), path + ": identity view");
        stats.vertices += list.vertices.size();
        ++stats.draws;
    }
    // A hidden particle node still updates after its ISceneNode::OnAnimate returns early, and
    // still registers (no visibility test); below a hidden container its OnAnimate is not reached.
    node->setVisible(false);
    scene.root().onAnimate(times.back() + 40);
    const auto world = node->absolute();
    reference.worldMatrix = &world;
    reference.onAnimate(times.back() + 40);
    require(state.system().particles().size() == reference.particles().size() &&
            state.lastAnimateTime() == times.back() + 40, path + ": hidden node still updates");
    container->setVisible(false);
    scene.root().onAnimate(times.back() + 80);
    require(state.lastAnimateTime() == times.back() + 40, path + ": hidden container stops OnAnimate");
    const auto list = retailActorSceneDrawList(scene, nullptr, registry, view);
    require(list.surfaces.size() == (state.system().particles().empty() ? 0u : 1u), path + ": hidden node draws");
}

// The decoded SInstanceEmitter / SInstanceForce / SForce fields against independent raw reads of
// the BRES records (the OG-231 rev1 reader): SNode preorder from the active visual scenes.
struct RawBres {
    const std::vector<unsigned char>& bytes;
    std::uint32_t word(std::uint32_t offset) const {
        require(offset <= bytes.size() && bytes.size() - offset >= 4, "raw BRES word outside the image");
        std::uint32_t value;
        std::memcpy(&value, bytes.data() + offset, 4);
        return value;
    }
    std::string string(std::uint32_t offset) const {
        if (!offset) return {};
        require(offset < bytes.size(), "raw BRES string outside the image");
        const auto* begin = reinterpret_cast<const char*>(bytes.data()) + offset;
        const auto* end = static_cast<const char*>(std::memchr(begin, 0, bytes.size() - offset));
        require(end != nullptr, "unterminated raw BRES string");
        return std::string(begin, end);
    }
};
std::vector<std::uint32_t> rawNodeRecords(const CityScene& model) {
    const RawBres bres{model.bytes};
    std::vector<std::uint32_t> records;
    std::function<void(std::uint32_t, std::uint32_t)> walk = [&](std::uint32_t count, std::uint32_t table) {
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto node = table + i * 80;
            records.push_back(node);
            if (const auto children = bres.word(node + 56)) walk(children, bres.word(node + 60));
        }
    };
    const auto root = model.rootOffset;
    const auto sceneCount = bres.word(root + 108), sceneTable = bres.word(root + 112);
    const auto instanceCount = bres.word(root + 116), instanceTable = bres.word(root + 120);
    for (std::uint32_t i = 0; i < instanceCount; ++i) {
        if (bres.word(instanceTable + i * 8) != 6) continue;
        auto name = bres.string(bres.word(bres.word(instanceTable + i * 8 + 4) + 4));
        if (!name.empty() && name[0] == '#') name.erase(0, 1);
        for (std::uint32_t j = 0; j < sceneCount; ++j)
            if (bres.string(bres.word(sceneTable + j * 16)) == name) {
                walk(bres.word(sceneTable + j * 16 + 8), bres.word(sceneTable + j * 16 + 12));
                break;
            }
    }
    return records;
}
struct DecodeStats { std::size_t scenes = 0, emitters = 0, forceInstances = 0, forces = 0, channels = 0; };
void compareDecoded(const CityScene& model, DecodeStats& stats) {
    const RawBres bres{model.bytes};
    const auto records = rawNodeRecords(model);
    require(records.size() == model.nodes.size(), model.path + ": raw SNode count");
    for (std::size_t i = 0; i < records.size(); ++i) {
        require(bres.string(bres.word(records[i])) == model.nodes[i].name, model.path + ": raw SNode order");
        const auto& instances = model.nodes[i].instances;
        require(instances.size() == bres.word(records[i] + 64), model.path + ": instance count");
        for (std::size_t j = 0; j < instances.size(); ++j) {
            const auto row = bres.word(records[i] + 68) + static_cast<std::uint32_t>(j) * 8;
            const auto& decoded = instances[j];
            require(decoded.kind == bres.word(row), model.path + ": instance kind");
            const auto record = bres.word(row + 4);
            if (decoded.kind == 9) {
                require(decoded.target == bres.string(bres.word(record + 4)), model.path + ": emitter URL");
                require(decoded.materials.size() == bres.word(record + 0xc), model.path + ": bind count");
                for (std::size_t k = 0; k < decoded.materials.size(); ++k)
                    require(decoded.materials[k].sourceIndex ==
                                std::optional<uint32_t>(bres.word(bres.word(record + 0x10) + std::uint32_t(k) * 20 + 8)),
                            model.path + ": bind_material index");
                require(decoded.renderingLayer == static_cast<int32_t>(bres.word(record + 0x14)), model.path + ": layer");
                require(decoded.forceUrls.size() == bres.word(record + 0x18), model.path + ": force count");
                for (std::size_t k = 0; k < decoded.forceUrls.size(); ++k)
                    require(decoded.forceUrls[k] ==
                                bres.string(bres.word(bres.word(record + 0x1c) + std::uint32_t(k) * 4)),
                            model.path + ": force URL");
                ++stats.emitters;
            } else if (decoded.kind == 10) {
                require(decoded.target == bres.string(bres.word(record + 4)), model.path + ": force URL");
                ++stats.forceInstances;
            }
        }
    }
    const auto root = model.rootOffset;
    require(model.forces.size() == bres.word(root + 100), model.path + ": SForce count");
    for (std::size_t i = 0; i < model.forces.size(); ++i) {
        const auto row = bres.word(root + 104) + static_cast<std::uint32_t>(i) * 16;
        require(model.forces[i].name == bres.string(bres.word(row)) && model.forces[i].type == bres.word(row + 8),
                model.path + ": SForce row");
    }
    require(model.animationChannels.size() == bres.word(root + 16), model.path + ": SAnimation count");
    for (std::size_t i = 0; i < model.animationChannels.size(); ++i) {
        const auto channel = bres.word(bres.word(root + 20) + static_cast<std::uint32_t>(i) * 36 + 24);
        const auto& decoded = model.animationChannels[i];
        require(decoded.has_value() == (channel != 0), model.path + ": SAnimation channel presence");
        if (decoded)
            require(decoded->target == bres.string(bres.word(channel + 4)) && decoded->type == bres.word(channel + 8) &&
                        decoded->index == (bres.word(channel + 12) & 0xff),
                    model.path + ": SAnimation+0x18 channel");
        stats.channels += decoded.has_value();
    }
    stats.forces += model.forces.size();
    ++stats.scenes;
}

// F1 (review): pass 6 always appends to the transparent list. A non-transparent (type 0)
// particle material over p_smoke_00, with a solid mesh node after it in collectAllNodes order:
// the mesh draws first (solid list), the particle after it (transparent list).
void nonTransparentParticle(ResourceFileSystem& files, const RetailMaterialRendererRegistry& registry) {
    auto source = std::make_shared<RetailActorSceneSource>(*RetailActorLoadedResource::load(files, "./p_smoke_00.bdae")->source());
    auto& model = source->model;
    model.hasSceneAnimations = false; // The metadata-only constructor; the global library is unattached anyway.
    for (auto& entry : model.materialCatalog) entry.material.mode = CityMaterialMode::solid;
    CityMaterial solid; solid.mode = CityMaterialMode::solid; solid.texture = "solid.tga";
    model.materialCatalog.push_back({"solid-material", solid});
    CityMesh mesh; mesh.name = "solid-mesh";
    for (unsigned i = 0; i < 4; ++i) { mesh.positions.push_back({float(i), 1, 2}); mesh.texCoords.push_back({0, 0}); }
    mesh.buffers.push_back({"", {0, 1, 2, 0, 2, 3}});
    mesh.rawBoundsCm = RetailSkinBoundingBox{{{0, 1, 2}, {3, 1, 2}}};
    model.meshes.push_back(std::move(mesh));
    CityNode node{}; node.name = "solid-node"; node.parent = -1; node.rotation = {0, 0, 0, 1}; node.scale = {1, 1, 1};
    node.geometry.push_back({{}, "solid-mesh", {{{}, "solid-material", uint32_t(model.materialCatalog.size() - 1)}}});
    node.instances.push_back({3, 0, {}, "solid-mesh", false});
    model.nodes.push_back(std::move(node));
    model.visualScenes.back().nodeCount += 1;
    RetailActorScene scene(source, RetailActorNodeFactory::gameFactory);
    auto* particle = scene.particleSystems().at(0);
    const auto type = static_cast<uint32_t>(particle->materialOwner(0)->current().mode);
    require(type == 0 && !registry.getMaterialRenderer(type)->record().transparent, "a non-transparent particle material");
    particle->particleSystem()->system().settings.birthRate = 400;
    for (std::uint32_t t = 16; t <= 160; t += 16) scene.root().onAnimate(t);
    require(!particle->particleSystem()->system().particles().empty(), "particles generated");
    const auto list = retailActorSceneDrawList(scene, nullptr, registry, std::nullopt);
    require(list.registrations.size() == 2 && list.registrations[0].node->type() == retailSceneMeshType &&
                list.registrations[1].node == particle && list.surfaces[1].materialMode == CityMaterialMode::solid,
            "pass 6 puts the solid particle after the solid mesh (transparent list)");
    std::cout << "non-transparent particle material registers in the transparent list\n";
    // OG-390 oracle row 6 (og390_actor_registration.py): CParticleSystemSceneNode::OnRegisterSceneNode 0x2a6261 makes
    // registerNodeForRendering(this, getMaterial(0), 0, 6) with no visibility or driver test of its own; the
    // particle's +0x120 is the ISceneNode ctor's EAC_BOX.
    {
        struct Host final : RetailActorRegistrationHost {
            const RetailMaterialRendererRegistry& registry;
            std::vector<std::tuple<const RetailActorMaterial*, std::size_t, std::int32_t>> calls;
            std::size_t culledCalls = 0;
            explicit Host(const RetailMaterialRendererRegistry& r) : registry(r) {}
            bool hasVideoDriver() override { return false; }
            bool isCulled(RetailActorSceneNode&) override { ++culledCalls; return true; }
            const RetailMaterialRendererRegistry& materialRenderers() override { return registry; }
            std::uint32_t registerNodeForRendering(RetailActorSceneNode&, const RetailActorMaterial& material,
                                                   std::size_t data, std::int32_t pass, std::uint32_t) override {
                calls.emplace_back(&material, data, pass);
                return 1;
            }
            const RetailActorDeformationPipeline& deformation(RetailActorSceneNode&) override {
                throw std::logic_error("no particle deformation");
            }
        } host(registry);
        particle->setVisible(false);
        retailActorOnRegisterSceneNode(*particle, host);
        particle->setVisible(true);
        require(host.calls.size() == 1 && std::get<0>(host.calls[0]) == particle->materialOwner(0).get() &&
                    std::get<1>(host.calls[0]) == 0 && std::get<2>(host.calls[0]) == 6 && !host.culledCalls &&
                    particle->automaticCulling() == 1,
                "OG-390 oracle row 6: a hidden particle node with no driver registers getMaterial(0), 0, pass 6");
    }
    // F4: a channel-0x100 (TextureTransformTrack) animation is rejected at prepareMaterial.
    model.animationChannels.push_back(CityScene::AnimationChannel{"smoke", 0x100, 0});
    const auto error = rejects([&] { RetailActorScene textured(source, RetailActorNodeFactory::gameFactory); },
                               "TextureTransformTrack");
    require(error.find("TextureTransformTrack") != std::string::npos, "the rejection names TextureTransformTrack");
}

void actualAssets(const std::filesystem::path& directory) {
    ResourceFileSystem files(directory);
    const auto registry = builtIns();
    std::vector<std::string> paths;
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        if (entry.path().extension() == ".bdae") paths.push_back("./" + entry.path().filename().string());
    std::sort(paths.begin(), paths.end());
    const std::set<std::string> districts{"./beverly_hills.bdae", "./downtown.bdae", "./harbor.bdae", "./hollywood.bdae",
                                          "./prison.bdae", "./santa_monica.bdae", "./santa_monica_lite.bdae",
                                          "./suburbs.bdae"};
    std::map<std::string, std::size_t> loadedCount, failed;
    std::size_t particleScenes = 0, billboardScenes = 0, billboardNodes = 0, propertyNodes = 0, lightScenes = 0;
    std::vector<std::string> lit, forced; // OG-732 / OG-733: the scenes with a light, and those whose particles have a force
    for (const auto& path : paths) {
        std::shared_ptr<RetailActorLoadedResource> resource;
        try {
            resource = RetailActorLoadedResource::load(files, path);
        } catch (const std::exception& error) {
            std::cout << "resource-fail " << path << ": " << error.what() << '\n';
            ++failed["resource"];
            continue;
        }
        for (const auto factory : {RetailActorNodeFactory::colladaDefault, RetailActorNodeFactory::gameFactory,
                                   RetailActorNodeFactory::carFactory}) {
            std::shared_ptr<RetailActorScene> scene;
            try {
                scene = std::make_shared<RetailActorScene>(resource, factory);
            } catch (const std::exception& error) {
                std::cout << "load-fail " << factoryName(factory) << ' ' << path << ": " << error.what() << '\n';
                require(districts.count(path) != 0, path + ": only the district scenes fail to load");
                ++failed[factoryName(factory)];
                continue;
            }
            ++loadedCount[factoryName(factory)];
            std::size_t properties = 0, billboards = 0;
            for (const auto& node : scene->source().model.nodes)
                if (const auto value = retailVisibilityProperty(node.userProperties, "billboard"))
                    properties += retailBionicAtoi(*value) == 1;
            for (const auto& node : scene->nodes()) billboards += node->customBillboard() != nullptr;
            require(billboards == (factory == RetailActorNodeFactory::colladaDefault ? 0 : properties),
                    path + ": one CustomBillboardSceneNode per billboard=1 SNode");
            if (factory == RetailActorNodeFactory::gameFactory) {
                particleScenes += !scene->particleSystems().empty();
                billboardScenes += billboards != 0;
                billboardNodes += billboards;
                propertyNodes += properties;
                lightScenes += !scene->lights().empty();
                if (!scene->lights().empty()) lit.push_back(path);
                for (auto* node : scene->particleSystems())
                    if (!node->particleSystem()->boundForces().empty()) forced.push_back(path);
            }
            if (factory != RetailActorNodeFactory::gameFactory || !billboards) continue;
            // A billboard library: hidden billboard subtrees do not register; once shown they draw
            // exactly what the DefaultFactory construction draws.
            RetailActorScene plain(resource, RetailActorNodeFactory::colladaDefault);
            const auto reference = retailActorSceneDrawList(plain, nullptr, registry);
            const auto hidden = retailActorSceneDrawList(*scene, nullptr, registry).surfaces.size();
            for (const auto& node : scene->nodes())
                if (node->customBillboard()) node->setBillboardParent(&scene->root());
            const auto shown = retailActorSceneDrawList(*scene, nullptr, registry);
            const auto all = reference.surfaces.size();
            require(shown.surfaces.size() == all && hidden <= all, path + ": billboard subtree registration");
            for (std::size_t i = 0; i < all; ++i)
                require(shown.surfaces[i].texture == reference.surfaces[i].texture &&
                        shown.surfaces[i].indexCount == reference.surfaces[i].indexCount, path + ": same surfaces");
            std::cout << "billboard " << path << ": " << billboards << " node(s), surfaces hidden " << hidden << " shown "
                      << all << '\n';
        }
    }
    for (const auto& [name, count] : loadedCount) std::cout << "loaded " << name << ' ' << count << '\n';
    for (const auto& [name, count] : failed) std::cout << "failed " << name << ' ' << count << '\n';
    std::cout << "particle scenes " << particleScenes << ", billboard scenes " << billboardScenes << " ("
              << billboardNodes << " nodes of " << propertyNodes << " billboard=1 SNodes), light scenes " << lightScenes
              << '\n';
    require(lit == std::vector<std::string>{"./blood_puddle.bdae"}, "blood_puddle is the only actor scene with a light");
    require(forced == std::vector<std::string>{"./p_sand_00.bdae", "./p_sand_01.bdae"}, "only the sand scenes have a force");
    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory)) {
        if (!entry.is_regular_file() || entry.path().filename().string().rfind("p_sand_0", 0) == 0) continue;
        std::ifstream file(entry.path(), std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        require(bytes.find("p_sand") == std::string::npos, entry.path().string() + " names a scene with a force");
    }
    require(failed["resource"] == 0, "every retail .bdae resource loads");
    require(failed["default"] == districts.size() && failed["game"] == districts.size() &&
            failed["car"] == districts.size(), "exactly the district scenes fail");

    DecodeStats decode;
    for (const auto& path : paths) compareDecoded(loadCityScene(files, path), decode);
    std::cout << "decoded instance fields equal the raw records: " << decode.scenes << " scenes, " << decode.emitters
              << " SInstanceEmitters, " << decode.forceInstances << " SInstanceForces, " << decode.forces
              << " SForces, " << decode.channels << " SAnimation channels\n";
    nonTransparentParticle(files, registry);

    ParticleStats stats;
    for (const char* path : {"./p_smoke_00.bdae", "./p_fire_00.bdae", "./p_blood_00.bdae", "./p_explosion_00.bdae",
                             "./p_sand_00.bdae", "./p_sand_01.bdae"})
        compareParticles(files, registry, path, stats);
    std::cout << "particles: " << stats.frames << " frames, " << stats.particleWords << " particle words, "
              << stats.draws << " draws, " << stats.vertices << " vertices equal to the test's own quads\n";

    // blood_puddle: the collada::CLightSceneNode loads; its registration is unported.
    RetailActorScene puddle(RetailActorLoadedResource::load(files, "./blood_puddle.bdae"),
                            RetailActorNodeFactory::gameFactory);
    require(puddle.lights().size() == 1 && puddle.lights()[0]->light()->name == "ambient-environment-light" &&
            puddle.lights()[0]->uid() == "ambient-environment-light" &&
            puddle.lights()[0]->type() == retailActorLightType, "blood_puddle light node");
    const auto error = rejects([&] { retailActorSceneDrawList(puddle, nullptr, registry); }, "light registration");
    require(error.find("CLightSceneNode") != std::string::npos, "light rejection names CLightSceneNode");
}
} // namespace

int main(int argc, char** argv) {
    try {
        synthetic();
        if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
        std::cout << "RetailActorScene particle/billboard node checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
