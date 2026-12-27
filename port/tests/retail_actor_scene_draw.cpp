// OG-172: the RetailActorScene draw list (retail_actor_scene_draw.h) against its original
// render contract (synthetic) and against the retail models computed anew in the test (--assets).
#include "retail_actor_scene_draw.h"
#include "bres_mesh.h"
#include "retail_collada_animator.h"
#include "metatype_loader.h"
#include "retail_actor_deformation.h"
#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_resource.h"
#include "retail_deformation.h"
#include "filesystem.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>

namespace {
void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
template<class F> void rejects(F action, const char* what) {
    bool failed = false;
    try { action(); } catch (const std::exception&) { failed = true; }
    require(failed, std::string("Expected explicit rejection: ") + what);
}
CityNode node(const char* uid, const char* scope = "") {
    CityNode result{}; result.name = uid; result.jointName = scope; result.parent = -1;
    result.rotation = {0, 0, 0, 1}; result.scale = {1, 1, 1}; return result;
}
// The retail_actor_deformation fixture shape: a skin over a morph over an ordinary base, and an
// ordinary shadow child.
std::shared_ptr<RetailActorSceneSource> fixture(CityMaterialMode mode) {
    auto source = std::make_shared<RetailActorSceneSource>(); auto& model = source->model;
    model.path = "draw.bdae";
    CityMaterial material; material.mode = mode; material.texture = "skin.tga";
    model.materialCatalog.push_back({"material", material});
    for (const char* uid : {"base", "target0", "target1", "shadow"}) {
        CityMesh mesh; mesh.name = uid; mesh.floatNormals = true;
        for (unsigned i = 0; i < 16; ++i) {
            mesh.positions.push_back(uid == std::string("target0") || uid == std::string("target1")
                ? std::array<float, 3>{40, 50, 60} : std::array<float, 3>{float(i + 1), float(i + 2), float(i + 3)});
            mesh.normals.push_back({1, 0, 0});
            mesh.texCoords.push_back({float(i) / 16, 0.5f});
        }
        mesh.buffers.push_back({"", {2, 3, 4, 4, 5, 6}});
        mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -2, -3}, {4, 5, 6}}}; model.meshes.push_back(std::move(mesh));
    }
    model.morphControllers.push_back({"morph", "base", 0, {{1, .25f}, {2, 0}}});
    model.nodes = {node("body"), node("Bip01-node", "Bone"), node("shadow-node")};
    model.nodes[0].geometry.push_back({{}, "base", {{{}, "material", 0}}});
    model.nodes[0].instances.push_back({2, 0, {}, "skin", false});
    model.nodes[2].geometry.push_back({{}, "shadow", {{{}, "material", 0}}});
    model.nodes[2].instances.push_back({3, 0, {}, "shadow", false});
    model.visualScenes.push_back({"visual", "visual", 0, model.nodes.size()});
    CitySkin skin{}; skin.meshName = "base"; skin.controllerUid = "skin"; skin.sourceUid = "morph";
    skin.bindShape = retailSceneIdentity; skin.joints.push_back({1, retailSceneIdentity, "Bone"});
    skin.vertices.resize(16, {{0, 1}}); skin.jointBoundsCm = std::vector<RetailSkinBoundingBox>{};
    source->skins.push_back(std::move(skin)); return source;
}
RetailMaterialRendererRegistry builtIns() {
    RetailMaterialRendererRegistry registry;
    retailCreateMaterialRenderers(registry);
    return registry;
}

void contracts() {
    const auto registry = builtIns();
    auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(fixture(CityMaterialMode::solid)));
    rejects([&] { retailActorSceneDrawList(*scene, nullptr, registry); }, "skin node without deformation pipeline");
    auto pipeline = RetailActorDeformationPipeline::create(scene);
    auto list = retailActorSceneDrawList(*scene, pipeline.get(), registry);
    require(list.surfaces.size() == 2 && list.registrations.size() == 2, "One registration per visible mesh buffer");
    const auto& skin = list.registrations[0];
    require(skin.node->type() == retailSceneSkinnedMeshType && skin.worldIdentity && skin.prepareFlags == 4,
            "Skin render: WORLD identity after onPrepareBufferForRendering(1) flag 4");
    require(list.registrations[1].node->type() == retailSceneMeshType && !list.registrations[1].worldIdentity &&
            !list.registrations[1].prepareFlags, "Ordinary render: WORLD absolute, no preparation");
    require(!pipeline->process(*skin.node->mesh()).processBuffersPresent(),
            "releaseProcessBuffer after the flag-4 draw leaves no process buffers");
    // The skin stream is the deformation output: base*0.75 + target0*0.25 with the identity joint.
    const auto& first = list.surfaces[0];
    require(first.indexCount == 6 && first.firstIndex == 0 && first.materialMode == CityMaterialMode::solid &&
            first.texture == "skin.tga" && first.tintAndCutoff[3] == 0 && first.material && first.node,
            "Skin surface material fields");
    const auto v = list.vertices.at(list.indices.at(0));
    require(std::abs(v.position[0] - (3 * .75f + 40 * .25f)) < 1e-5f, "Skin position is the current morph/skin stream");
    // Ordinary shadow over its absolute matrix.
    auto& root = scene->root();
    root.setPosition({100, 200, 300});
    root.updateAbsolutePosition(true);
    list = retailActorSceneDrawList(*scene, pipeline.get(), registry);
    const auto& shadow = list.surfaces.at(1);
    const auto s = list.vertices.at(list.indices.at(shadow.firstIndex));
    require(s.position == std::array<float, 3>{103, 204, 305}, "Ordinary vertices use the node absolute matrix");
    require(shadow.node->origin == std::array<float, 3>{100, 200, 300}, "Transparent-sort origin is the node absolute position");
    // A hidden container: collectAllNodes still lists the shadow mesh, which then fails its own
    // hierarchical +0x12c test and neither registers nor sets byte9 = 1 (the hide wrote 0).
    {
        auto hidden = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(fixture(CityMaterialMode::solid)));
        auto hiddenPipeline = RetailActorDeformationPipeline::create(hidden);
        auto* container = hidden->root().findUid("shadow-node");
        require(container && container->type() == 0x6e656164, "Shadow source container");
        container->setVisible(false);
        const auto drawn = retailActorSceneDrawList(*hidden, hiddenPipeline.get(), registry);
        require(drawn.surfaces.size() == 1 && drawn.registrations[0].worldIdentity, "Hidden container's mesh not registered");
        const auto* mesh = container->children().front();
        require(mesh->type() == retailSceneMeshType && mesh->mesh()->bufferByte9().at(0) == std::optional<std::uint8_t>(0),
                "Unregistered mesh keeps its hide byte9");
    }
    // Hidden mesh nodes.
    for (const auto& live : scene->nodes())
        if (live->type() == retailSceneMeshType) live->setVisible(false);
    require(retailActorSceneDrawList(*scene, pipeline.get(), registry).surfaces.size() == 1, "Hidden mesh node is not registered");

    // Registry selection by material type: alpha reference's glAlphaFunc(GREATER, 0x3f000000).
    for (const auto mode : {CityMaterialMode::alphaReference, CityMaterialMode::additive}) {
        auto other = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(fixture(mode)));
        auto otherPipeline = RetailActorDeformationPipeline::create(other);
        const auto drawn = retailActorSceneDrawList(*other, otherPipeline.get(), registry);
        require(drawn.surfaces.at(0).materialMode == mode &&
                drawn.surfaces.at(0).tintAndCutoff[3] == (mode == CityMaterialMode::alphaReference ? 0.5f : 0.f),
                "Registry alpha reference");
    }
    // The second layer's image goes with the surface (no actor file of the game that is drawn here has one).
    {
        auto source = fixture(CityMaterialMode::solid);
        source->model.materialCatalog[0].material.additionalTextures = {"second.tga"};
        auto two = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(source));
        auto twoPipeline = RetailActorDeformationPipeline::create(two);
        const auto drawn = retailActorSceneDrawList(*two, twoPipeline.get(), registry);
        require(drawn.surfaces.size() == 2, "OG-746: both meshes are drawn");
        for (const auto& surface : drawn.surfaces)
            require(surface.texture == "skin.tga" && surface.additionalTextures == std::vector<std::string>{"second.tga"},
                    "OG-746: the second texture is the material's");
    }
    // A type with no city Vulkan path (CCommonGLMaterialRenderer_UNSUPPORTED, id 18) throws.
    auto unsupported = std::make_shared<RetailActorScene>(
        RetailActorLoadedResource::create(fixture(static_cast<CityMaterialMode>(18))));
    auto unsupportedPipeline = RetailActorDeformationPipeline::create(unsupported);
    rejects([&] { retailActorSceneDrawList(*unsupported, unsupportedPipeline.get(), registry); }, "material type without a Vulkan path");
    // An unregistered id throws through the registry.
    RetailMaterialRendererRegistry empty;
    rejects([&] { retailActorSceneDrawList(*scene, pipeline.get(), empty); }, "unregistered material type");
    std::cout << "contracts passed\n";
}

// ---- --assets: the retail models, computed anew from their files ----

using SurfaceKey = std::tuple<std::string, uint32_t, uint32_t>;
using Double3 = std::array<double, 3>;

SurfaceKey key(const CitySurface& surface) {
    return {surface.texture, static_cast<uint32_t>(surface.materialMode), surface.indexCount};
}

// The placement of a node in double precision, written here independently of retail_scene: `linear` maps a
// column vector. The game's node quaternion turns the opposite way to the usual q v q* (ACTOR_POSE.md): the
// matrix is that of the conjugate.
struct Place {
    std::array<Double3, 3> linear{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}; // rows
    Double3 origin{};
    Double3 turn(const Double3& v) const {
        Double3 r{};
        for (size_t row = 0; row < 3; ++row)
            for (size_t column = 0; column < 3; ++column) r[row] += linear[row][column] * v[column];
        return r;
    }
    Double3 point(const Double3& v) const {
        auto r = turn(v);
        for (size_t i = 0; i < 3; ++i) r[i] += origin[i];
        return r;
    }
    Place operator*(const Place& child) const {
        Place r;
        for (size_t row = 0; row < 3; ++row)
            for (size_t column = 0; column < 3; ++column) {
                r.linear[row][column] = 0;
                for (size_t i = 0; i < 3; ++i) r.linear[row][column] += linear[row][i] * child.linear[i][column];
            }
        r.origin = point(child.origin);
        return r;
    }
};
Place placeOf(const CityNode& node) {
    const double x = -node.rotation[0], y = -node.rotation[1], z = -node.rotation[2], w = node.rotation[3];
    const double s = 2 / (x * x + y * y + z * z + w * w);
    Place r;
    r.linear = {{{1 - s * (y * y + z * z), s * (x * y - z * w), s * (x * z + y * w)},
                 {s * (x * y + z * w), 1 - s * (x * x + z * z), s * (y * z - x * w)},
                 {s * (x * z - y * w), s * (y * z + x * w), 1 - s * (x * x + y * y)}}};
    for (auto& row : r.linear)
        for (size_t column = 0; column < 3; ++column) row[column] *= node.scale[column];
    for (size_t i = 0; i < 3; ++i) r.origin[i] = node.translation[i];
    return r;
}
Place placeOf(const std::array<float, 16>& m) { // The file's column-major matrix.
    Place r;
    for (size_t row = 0; row < 3; ++row) {
        for (size_t column = 0; column < 3; ++column) r.linear[row][column] = m[column * 4 + row];
        r.origin[row] = m[12 + row];
    }
    return r;
}

// What the file says the actor draws at rest: each node's geometry under the product of its parents' placements,
// a skinned mesh as the weighted mean of joint * inverse bind * bind shape, and one surface for each mesh buffer.
struct FileModel {
    std::vector<CityVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<CitySurface> surfaces;
};
FileModel fileModel(ResourceFileSystem& files, const std::string& path) {
    const auto model = loadCityScene(files, path);
    const auto skins = loadCityActorSkins(model);
    const auto wide = [](const std::array<float, 3>& v) { return Double3{v[0], v[1], v[2]}; };
    const auto narrow = [](const Double3& v) {
        return std::array<float, 3>{static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])};
    };
    std::vector<Place> places;
    for (const auto& node : model.nodes)
        places.push_back(node.parent < 0 ? placeOf(node) : places.at(static_cast<size_t>(node.parent)) * placeOf(node));
    FileModel result;
    for (size_t n = 0; n < model.nodes.size(); ++n) {
        const auto& node = model.nodes[n];
        for (size_t g = 0; g < node.geometry.size(); ++g) {
            const auto& reference = node.geometry[g];
            require(reference.sourcePath.empty(), path + ": geometry of another file");
            const auto mesh = std::find_if(model.meshes.begin(), model.meshes.end(),
                                           [&](const CityMesh& m) { return m.name == reference.meshName; });
            require(mesh != model.meshes.end(), path + ": mesh " + reference.meshName);
            const auto skin = std::find_if(skins.begin(), skins.end(),
                                           [&](const CitySkin& s) { return s.meshName == mesh->name; });
            const auto base = static_cast<uint32_t>(result.vertices.size());
            for (size_t i = 0; i < mesh->positions.size(); ++i) {
                CityVertex vertex{};
                if (!mesh->texCoords.empty()) vertex.uv = mesh->texCoords[i];
                if (!mesh->colors.empty()) vertex.color = mesh->colors[i];
                if (!mesh->auxiliaryTexCoords.empty()) vertex.auxiliaryUv = mesh->auxiliaryTexCoords[i];
                const auto position = wide(mesh->positions[i]);
                const auto normal = mesh->normals.empty() ? Double3{} : wide(mesh->normals[i]);
                Double3 drawn{}, turned{};
                if (skin == skins.end()) {
                    drawn = places[n].point(position);
                    turned = places[n].turn(normal);
                } else {
                    double total = 0;
                    for (const auto& influence : skin->vertices.at(i)) {
                        const auto& joint = skin->joints.at(influence.joint);
                        const auto matrix = places.at(joint.node) * placeOf(joint.inverseBind) * placeOf(skin->bindShape);
                        const auto p = matrix.point(position), q = matrix.turn(normal);
                        for (size_t c = 0; c < 3; ++c) {
                            drawn[c] += influence.weight * p[c];
                            turned[c] += influence.weight * q[c];
                        }
                        total += influence.weight;
                    }
                    for (size_t c = 0; c < 3; ++c) { drawn[c] /= total; turned[c] /= total; }
                }
                vertex.position = narrow(drawn);
                const auto raw = narrow(turned);
                if (!mesh->normals.empty()) {
                    vertex.reflectionNormal = {raw[0], raw[1], raw[2], mesh->floatNormals ? 1.f : 0.f};
                    if (skin == skins.end()) {
                        // The inverse transpose of the placement: the cofactors over the determinant.
                        const auto& m = places[n].linear;
                        Double3 cofactors{};
                        double determinant = 0;
                        for (size_t r = 0; r < 3; ++r)
                            for (size_t c = 0; c < 3; ++c) {
                                const auto r1 = (r + 1) % 3, r2 = (r + 2) % 3, c1 = (c + 1) % 3, c2 = (c + 2) % 3;
                                const auto cofactor = m[r1][c1] * m[r2][c2] - m[r1][c2] * m[r2][c1];
                                cofactors[r] += cofactor * normal[c];
                                if (r == 0) determinant += m[0][c] * cofactor;
                            }
                        for (auto& value : cofactors) value /= determinant;
                        vertex.normal = narrow(cofactors);
                    } else {
                        vertex.normal = raw;
                    }
                }
                result.vertices.push_back(vertex);
            }
            const auto surfaceNode = std::make_shared<CitySurfaceNode>(CitySurfaceNode{narrow(places[n].origin)});
            surfaceNode->renderingLayer = node.name == "shadow-node" && g == 0 ? 1 : 0;
            for (size_t b = 0; b < mesh->buffers.size(); ++b) {
                const auto& buffer = mesh->buffers[b];
                const auto firstIndex = static_cast<uint32_t>(result.indices.size());
                require(buffer.indices.size() % 3 == 0, path + ": triangle list");
                for (size_t t = 0; t < buffer.indices.size(); t += 3) {
                    bool finite = true;
                    for (size_t corner = t; corner < t + 3; ++corner)
                        for (const float value : result.vertices.at(base + buffer.indices[corner]).position)
                            finite = finite && std::isfinite(value);
                    if (!finite) continue;
                    for (size_t corner = t; corner < t + 3; ++corner) result.indices.push_back(base + buffer.indices[corner]);
                }
                const bool bound = b < reference.materials.size();
                require(!bound || reference.materials[b].sourcePath.empty(), path + ": material of another file");
                const auto& material = model.materials.at(bound ? reference.materials[b].name : buffer.material);
                CitySurface surface{firstIndex, static_cast<uint32_t>(result.indices.size()) - firstIndex, material.texture,
                    {1, 1, 1, material.mode == CityMaterialMode::alphaReference ? 0.5f : 0.f}, 0, UINT32_MAX, false};
                surface.materialMode = material.mode;
                surface.material = material.state;
                surface.primaryStreamPresent = !mesh->colors.empty();
                surface.node = surfaceNode;
                surface.additionalTextures = material.additionalTextures;
                surface.textureTransforms = material.textureTransforms;
                result.surfaces.push_back(surface);
            }
        }
    }
    return result;
}

struct Stats {
    double position = 0, normal = 0, reflection = 0;
    size_t surfaces = 0, triangles = 0, fileNonfinite = 0, actorNonfinite = 0; // index references
};

void compareSurface(const FileModel& file, const CitySurface& a, const RetailActorDrawList& actor,
                    const CitySurface& b, Stats& stats, const std::string& label) {
    require(a.texture == b.texture && a.materialMode == b.materialMode && a.indexCount == b.indexCount,
            label + ": surface identity");
    require(a.additionalTextures == b.additionalTextures && a.textureTransforms == b.textureTransforms,
            label + ": texture binding");
    require(a.tintAndCutoff == b.tintAndCutoff && a.primaryStreamPresent == b.primaryStreamPresent,
            label + ": fragment inputs");
    require(a.material && b.material, label + ": resolved material state");
    const auto& x = *a.material; const auto& y = *b.material;
    require(x.vertexColorControl == y.vertexColorControl && x.flags == y.flags && x.ambient == y.ambient &&
            x.emissive == y.emissive && x.specular == y.specular && x.diffuse == y.diffuse && x.dirtyFlags == y.dirtyFlags,
            label + ": material state words");
    const bool reflection = a.materialMode == CityMaterialMode::reflection ||
                            a.materialMode == CityMaterialMode::transparentReflection;
    for (uint32_t i = 0; i < a.indexCount; ++i) {
        const auto& p = file.vertices.at(file.indices.at(a.firstIndex + i));
        const auto& q = actor.vertices.at(actor.indices.at(b.firstIndex + i));
        require(p.uv == q.uv && p.color == q.color && p.auxiliaryUv == q.auxiliaryUv, label + ": exact vertex attributes");
        const auto finite = [](const std::array<float, 3>& v) {
            return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
        };
        if (!finite(p.position) || !finite(q.position)) {
            stats.fileNonfinite += !finite(p.position);
            stats.actorNonfinite += !finite(q.position);
            continue;
        }
        for (size_t c = 0; c < 3; ++c) {
            stats.position = std::max(stats.position, double(std::abs(p.position[c] - q.position[c])));
            stats.normal = std::max(stats.normal, double(std::abs(p.normal[c] - q.normal[c])));
            if (reflection) stats.reflection = std::max(stats.reflection, double(std::abs(p.reflectionNormal[c] - q.reflectionNormal[c])));
        }
        if (reflection) require(p.reflectionNormal[3] == q.reflectionNormal[3], label + ": texgen availability");
    }
    ++stats.surfaces;
    stats.triangles += a.indexCount / 3;
}

// OG-746 (from the city's OG-691): Vehicle::Update steers and rolls the four wheel nodes that Vehicle::setupSceneNode finds.
// Each wheel mesh is modelled around its axle, and the front ones around the point that they steer about, so a wheel that
// turns stays where it is on the car. And the damage that a
// collision stores (CCarMorphingMesh's two weights) draws the same triangles as the whole car, all of them finite.
void wheelsTurnInPlace(RetailActorScene& scene, RetailActorDeformationPipeline& pipeline,
                       const RetailMaterialRendererRegistry& registry, const std::string& path) {
    const auto centres = [&] { // of the drawn wheels' boxes, by the wheel's node
        const auto list = retailActorSceneDrawList(scene, &pipeline, registry);
        std::map<const RetailActorSceneNode*, std::array<std::array<float, 3>, 2>> boxes;
        for (const auto& r : list.registrations) {
            const auto* wheel = r.node; // the outermost node of the wheel: "wheel_front_left-node" holds "wheel_front_left-node1"
            const auto isWheel = [](const RetailActorSceneNode* n) {
                return n && n->uid().rfind("wheel_", 0) == 0 && n->uid().size() > 5 &&
                       n->uid().compare(n->uid().size() - 5, 5, "-node") == 0;
            };
            while (wheel && !isWheel(wheel)) wheel = wheel->parent();
            if (!wheel) continue;
            for (size_t v = r.vertexBase; v < r.vertexBase + (r.sourceEnd - r.sourceFirst); ++v) {
                const auto& p = list.vertices.at(v).position;
                auto& box = boxes.try_emplace(wheel, std::array<std::array<float, 3>, 2>{p, p}).first->second;
                for (size_t c = 0; c < 3; ++c) box[0][c] = std::min(box[0][c], p[c]), box[1][c] = std::max(box[1][c], p[c]);
            }
        }
        return boxes;
    };
    const auto rest = centres();
    // In car_plymouth_flames.bdae the node of the left back wheel holds the meshes of both back wheels, and the right one's none.
    const size_t holders = path == "./car_plymouth_flames.bdae" ? 3 : 4;
    require(rest.size() == holders, path + ": the nodes of the drawn wheels");
    for (const float steer : {-30.f, 0.f, 30.f})
        for (const float roll : {0.f, 90.f, 180.f}) {
            for (const auto* uid : {"wheel_front_left-node", "wheel_front_right-node", "wheel_back_left-node", "wheel_back_right-node"}) {
                auto* wheel = scene.root().findUid(uid);
                require(wheel && (rest.count(wheel) || holders == 3), path + ": " + uid);
                const bool front = std::string(uid).find("front") != std::string::npos;
                const float z = front ? steer * 0.0087266463f : 0.f, x = roll * 0.0087266463f; // half angles
                // The wheel's roll about X first, then the steering about Z.
                wheel->setRotation({std::cos(z) * std::sin(x), std::sin(z) * std::sin(x), std::sin(z) * std::cos(x),
                                    std::cos(z) * std::cos(x)});
            }
            scene.root().updateAbsolutePosition(true);
            for (const auto& [wheel, box] : centres())
                for (size_t c = 0; c < 3; ++c)
                    require(std::abs((box[0][c] + box[1][c]) - (rest.at(wheel)[0][c] + rest.at(wheel)[1][c])) < 2.f,
                            path + ": a turned wheel leaves its place by more than 1 cm: " + wheel->uid());
        }
    const auto whole = retailActorSceneDrawList(scene, &pipeline, registry);
    auto& morph = retailRootSceneNodeRecord(pipeline);
    for (const size_t target : {0u, 1u}) morph.storeCarDamageWeight(target, 1.f);
    const auto damaged = retailActorSceneDrawList(scene, &pipeline, registry);
    require(damaged.indices == whole.indices, path + ": the damaged car draws the same triangles");
    bool moved = false;
    for (const auto index : damaged.indices) {
        const auto& p = damaged.vertices.at(index).position;
        require(std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]), path + ": a damaged car's drawn vertex");
        moved = moved || p != whole.vertices.at(index).position;
    }
    require(moved, path + ": the damage changes the body");
}

void compareModel(ResourceFileSystem& files, const RetailMaterialRendererRegistry& registry,
                  const std::string& path, bool vehicle) {
    const auto draw = fileModel(files, path);

    auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(files, path));
    auto pipeline = RetailActorDeformationPipeline::create(
        scene, vehicle ? RetailColladaFactory::carFactory : RetailColladaFactory::defaultFactory);
    // Only the shadow's first render child has a layer, 1; in the original it is the shadow owner's setRenderingLayer(1) (Character via
    // RetailActorGraph::registerShadow, Vehicle::setupSceneNode's first-child vt+0xec), not
    // RetailActorScene construction. Prove that no node has one before, then apply that owner's write.
    auto list = retailActorSceneDrawList(*scene, pipeline.get(), registry);
    RetailActorSceneNode* shadow = nullptr;
    for (size_t i = 0; i < list.surfaces.size(); ++i) {
        const auto* node = list.registrations[i].node;
        if (node->parent() && node->parent()->uid() == "shadow-node" && node == node->parent()->children().front())
            shadow = const_cast<RetailActorSceneNode*>(node);
        else require(list.surfaces[i].node->renderingLayer == 0, path + ": only the shadow render child has a layer");
    }
    require(shadow && shadow->renderingLayer() == 0, path + ": shadow render child before its owner's write");
    shadow->setRenderingLayer(1);
    list = retailActorSceneDrawList(*scene, pipeline.get(), registry);

    // Registration order differs only by construction order (DefaultFactory builds generated
    // instances before authored children); pair surfaces by identity in each order.
    std::map<SurfaceKey, std::vector<size_t>> fileByKey, actorByKey;
    for (size_t i = 0; i < draw.surfaces.size(); ++i) fileByKey[key(draw.surfaces[i])].push_back(i);
    for (size_t i = 0; i < list.surfaces.size(); ++i) actorByKey[key(list.surfaces[i])].push_back(i);
    require(draw.surfaces.size() == list.surfaces.size(), path + ": surface count " +
            std::to_string(draw.surfaces.size()) + " vs " + std::to_string(list.surfaces.size()));
    require(fileByKey.size() == actorByKey.size(), path + ": surface identities");
    Stats stats;
    size_t layerDifferences = 0;
    std::map<std::string, std::array<double, 3>> actorCentroids;
    std::vector<std::string> divergent;
    // Equal-identity surfaces (the four wheels) pair greedily by least position error.
    for (const auto& [k, indices] : fileByKey) {
        const auto found = actorByKey.find(k);
        require(found != actorByKey.end() && found->second.size() == indices.size(), path + ": surface pairing");
        auto remaining = found->second;
        for (size_t j = 0; j < indices.size(); ++j) {
            const auto& a = draw.surfaces[indices[j]];
            // Pairing metric only (no checks): attribute mismatches rank last.
            const auto errorOf = [&](const FileModel& source, size_t actorIndex) {
                const auto& s = source.surfaces.at(indices[j]);
                const auto& t = list.surfaces[actorIndex];
                double worst = 0;
                for (uint32_t i = 0; i < s.indexCount; ++i) {
                    const auto& p = source.vertices.at(source.indices.at(s.firstIndex + i));
                    const auto& q = list.vertices.at(list.indices.at(t.firstIndex + i));
                    if (p.uv != q.uv || p.color != q.color || p.auxiliaryUv != q.auxiliaryUv) return 1e30;
                    for (size_t c = 0; c < 3; ++c) worst = std::max(worst, double(std::abs(p.position[c] - q.position[c])));
                }
                return worst;
            };
            const auto best = std::min_element(remaining.begin(), remaining.end(), [&](size_t x, size_t y) {
                return errorOf(draw, x) < errorOf(draw, y);
            });
            const auto actorIndex = *best;
            remaining.erase(best);
            const auto& b = list.surfaces[actorIndex];
            const auto before = stats.position;
            stats.position = 0;
            compareSurface(draw, a, list, b, stats, path + " " + std::get<0>(k));
            const auto error = stats.position;
            const auto& registration = list.registrations[actorIndex];
            const auto centroid = [](const std::vector<CityVertex>& vertices, const std::vector<uint32_t>& indices,
                                     const CitySurface& surface) {
                std::array<double, 3> sum{};
                for (uint32_t i = 0; i < surface.indexCount; ++i)
                    for (size_t c = 0; c < 3; ++c) sum[c] += vertices.at(indices.at(surface.firstIndex + i)).position[c];
                for (auto& value : sum) value /= surface.indexCount;
                return sum;
            };
            actorCentroids[registration.node->uid()] = centroid(list.vertices, list.indices, b);
            if (error >= 0.01) {
                const auto p = centroid(draw.vertices, draw.indices, a);
                const auto& q = actorCentroids[registration.node->uid()];
                divergent.push_back(registration.node->uid());
                std::cout << "divergent {\"node\":" << std::quoted(registration.node->uid()) << ",\"fileCentroid\":["
                          << p[0] << ',' << p[1] << ',' << p[2] << "],\"actorCentroid\":[" << q[0] << ',' << q[1] << ','
                          << q[2] << "]}\n";
            }
            std::cout << "surface {\"texture\":" << std::quoted(a.texture) << ",\"mode\":" << uint32_t(a.materialMode)
                      << ",\"indices\":" << a.indexCount << ",\"node\":" << std::quoted(registration.node->uid())
                      << ",\"skin\":" << (registration.worldIdentity ? "true" : "false")
                      << ",\"fileLayer\":" << a.node->renderingLayer << ",\"actorLayer\":" << b.node->renderingLayer
                      << ",\"maxPositionError\":" << error << "}\n";
            stats.position = std::max(before, error);
            if (a.node->renderingLayer != b.node->renderingLayer) ++layerDifferences;
        }
    }
    size_t worldIdentity = 0, prepared = 0;
    for (const auto& registration : list.registrations) {
        worldIdentity += registration.worldIdentity;
        prepared += (registration.prepareFlags & 4) != 0;
    }
    std::cout << "model {\"path\":" << std::quoted(path) << ",\"vehicle\":" << (vehicle ? "true" : "false")
              << ",\"surfaces\":" << stats.surfaces << ",\"triangles\":" << stats.triangles
              << ",\"vertices\":" << list.vertices.size() << ",\"skinRegistrations\":" << worldIdentity
              << ",\"prepared\":" << prepared << std::setprecision(9)
              << ",\"maxPositionError\":" << stats.position << ",\"maxNormalError\":" << stats.normal
              << ",\"maxReflectionError\":" << stats.reflection << ",\"layerDifferences\":" << layerDifferences
              << ",\"fileNonfinite\":" << stats.fileNonfinite << ",\"actorNonfinite\":" << stats.actorNonfinite
              << ",\"divergentSurfaces\":" << divergent.size();
    // CColladaSkinnedMesh::skin keeps the original nonfinite arithmetic for a vertex whose
    // influences total zero (SKINNING.md). Every drawn vertex is nonfinite exactly when it is a
    // skin vertex with zero total weight; ordinary vertices are all finite.
    const auto finite = [](const std::array<float, 3>& v) {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    };
    std::map<std::string, std::vector<std::pair<size_t, size_t>>> nonfiniteRanges; // [first, end)
    size_t nonfiniteVertices = 0;
    for (const auto& registration : list.registrations) {
        const auto* skin = registration.node->mesh()->skin();
        require(registration.worldIdentity == (skin != nullptr), path + ": skin registration");
        auto& ranges = nonfiniteRanges[registration.node->uid()];
        for (size_t source = registration.sourceFirst; source < registration.sourceEnd; ++source) {
            const auto& position = list.vertices.at(registration.vertexBase + (source - registration.sourceFirst)).position;
            bool zero = false;
            if (skin) {
                float total = 0;
                for (const auto& influence : skin->vertices.at(source)) total += influence.weight;
                zero = total == 0;
            }
            require(finite(position) != zero, path + ": nonfinite output differs from the zero-weight vertices of " +
                    registration.node->uid() + " at " + std::to_string(source));
            if (!zero) continue;
            ++nonfiniteVertices;
            if (!ranges.empty() && ranges.back().second == source) ++ranges.back().second;
            else ranges.push_back({source, source + 1});
        }
    }
    std::cout << ",\"nonfiniteVertices\":" << nonfiniteVertices << ",\"nonfiniteRanges\":{";
    bool comma = false;
    for (const auto& [uid, ranges] : nonfiniteRanges) {
        if (ranges.empty()) continue;
        std::cout << (comma ? "," : "") << std::quoted(uid) << ":[";
        for (size_t i = 0; i < ranges.size(); ++i)
            std::cout << (i ? "," : "") << '[' << ranges[i].first << ',' << ranges[i].second << ']';
        std::cout << ']';
        comma = true;
    }
    std::cout << "}}\n";
    if (path == "./car_limo.bdae") {
        const std::vector<std::pair<size_t, size_t>> expected{{408, 456}, {495, 543}};
        require(nonfiniteRanges["car_body-mesh-morpher-skin"] == expected && nonfiniteVertices == 96,
                path + ": nonfinite body vertices are exactly [408,456) and [495,543)");
    } else {
        require(nonfiniteVertices == 0, path + ": unexpected nonfinite skin output");
    }
    // OG-185: a triangle with a nonfinite vertex is left out (cityAppendDrawnTriangles), so no drawn index
    // reaches a nonfinite position: 32 triangles on the limo body, else none.
    require(stats.fileNonfinite == 0 && stats.actorNonfinite == 0, path + ": a drawn index reaches a nonfinite position");
    const auto sourceTriangles = [&] {
        size_t total = 0;
        for (const auto& registration : list.registrations)
            total += registration.node->mesh()->geometry().buffers.at(registration.buffer).indices.size() / 3;
        return total;
    }();
    const auto actorDropped = sourceTriangles - list.indices.size() / 3;
    const auto fileDropped = sourceTriangles - draw.indices.size() / 3;
    std::cout << "dropped {\"path\":" << std::quoted(path) << ",\"file\":" << fileDropped << ",\"actor\":" << actorDropped << "}\n";
    require(fileDropped == actorDropped && actorDropped == (path == "./car_limo.bdae" ? 32u : 0u),
            path + ": nonfinite triangles left out");
    // Every surface, the limo's wheel_front_right included, is where the file's own transforms put it.
    require(divergent.empty(), path + ": surface differs from the model file");
    require(stats.normal < 1e-3 && stats.reflection < 1e-3, path + ": normals differ from the model file: " +
            std::to_string(stats.normal) + " " + std::to_string(stats.reflection));
    require(layerDifferences == 0, path + ": only the shadow render child has layer 1 after the shadow owner's write");
    if (vehicle) wheelsTurnInPlace(*scene, *pipeline, registry, path);
}

// OG-234: a retail vehicle drawn after the GS3DStuff::SetMaterialType 0x2dc0a5 calls Vehicle makes
// (grabSceneNode / explode: 25; repair: 0). The surfaces take the stored type (the one SMaterial +4
// word); the drawAll list follows each mesh node's +0x174 cache, which setChildrenMaterialType 0x2f7c71
// (no notifyMaterialChanged) leaves stale until a notifying call.
void vehicleMaterialTypes(ResourceFileSystem& files, const RetailMaterialRendererRegistry& registry,
                          const std::string& path) {
    auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(files, path));
    auto pipeline = RetailActorDeformationPipeline::create(scene, RetailColladaFactory::carFactory);
    const auto check = [&](const char* step, std::optional<CityMaterialMode> mode, bool transparent) {
        const auto list = retailActorSceneDrawList(*scene, pipeline.get(), registry);
        require(!list.surfaces.empty(), path + " " + step + ": surfaces");
        size_t transparentCount = 0;
        for (size_t i = 0; i < list.surfaces.size(); ++i) {
            const auto& surface = list.surfaces[i];
            const auto& registration = list.registrations[i];
            if (mode) {
                require(surface.materialMode == *mode, path + " " + step + ": surface material type");
                require(registration.transparentList == transparent, path + " " + step + ": drawAll list");
            } else {
                require(registration.transparentList == cityMaterialTransparent(surface.materialMode),
                        path + " " + step + ": the constructed pass cache equals the decoded type's");
            }
            transparentCount += registration.transparentList;
        }
        std::cout << "vehicle-material-type {\"path\":" << std::quoted(path) << ",\"step\":\"" << step
                  << "\",\"surfaces\":" << list.surfaces.size() << ",\"transparentList\":" << transparentCount << "}\n";
    };
    check("constructed", std::nullopt, false);
    setRetailActorMaterialType(scene->root(), 25);
    check("SetMaterialType(25)", CityMaterialMode::textureVertexAlpha, true);
    setRetailActorChildrenMaterialType(scene->root(), 0);
    check("setChildrenMaterialType(0) without notification", CityMaterialMode::solid, true);
    setRetailActorMaterialType(scene->root(), 0);
    check("SetMaterialType(0)", CityMaterialMode::solid, false);
}

void actualAssets(const std::filesystem::path& directory) {
    ResourceFileSystem files(directory);
    const auto registry = builtIns();
    // Both Player models (PlayerTest::switchContext, DefaultFactory) and every CarFactory model of
    // the vehicle metatype records (Vehicle::Load).
    compareModel(files, registry, "./char_pthug.bdae", false);
    compareModel(files, registry, "./char_pthug_jail.bdae", false);
    std::set<std::string> vehicles;
    for (const auto& vehicle : loadCityVehicleMetatypes(files)) vehicles.insert(vehicle.model);
    for (const auto& model : vehicles) compareModel(files, registry, model, true);
    std::cout << "compared 2 Player models and " << vehicles.size() << " vehicle models\n";
    require(vehicles.size() == 21, "the 21 vehicle models of the metatype records");
    vehicleMaterialTypes(files, registry, *vehicles.begin());
}
} // namespace

// ---- OG-390: retailActorOnRegisterSceneNode against the original (og390_actor_registration.py) ----

// The scene manager side as the oracle's recording stubs: isCulled (with the node's +0x120 at the call),
// registerNodeForRendering (material index, data, pass, +0x120 at the call).
struct RecordingHost final : RetailActorRegistrationHost {
    const RetailMaterialRendererRegistry& registry;
    const RetailActorDeformationPipeline* pipeline = nullptr;
    bool driver = true, culled = false;
    std::vector<std::string> log;
    explicit RecordingHost(const RetailMaterialRendererRegistry& r) : registry(r) {}
    static std::string culling(const RetailActorSceneNode& node) {
        return node.automaticCulling() ? std::to_string(*node.automaticCulling()) : "unset";
    }
    bool hasVideoDriver() override { return driver; }
    bool isCulled(RetailActorSceneNode& node) override {
        log.push_back("isCulled " + culling(node));
        return culled;
    }
    const RetailMaterialRendererRegistry& materialRenderers() override { return registry; }
    std::uint32_t registerNodeForRendering(RetailActorSceneNode& node, const RetailActorMaterial& material,
                                           std::size_t data, std::int32_t pass, std::uint32_t) override {
        std::size_t index = 0;
        while (index < node.materialCount() && node.materialOwner(index).get() != &material) ++index;
        log.push_back("register m" + std::to_string(index) + " " + std::to_string(data) + " " + std::to_string(pass) +
                      " " + culling(node));
        return 1;
    }
    const RetailActorDeformationPipeline& deformation(RetailActorSceneNode&) override {
        if (!pipeline) throw std::runtime_error("no pipeline");
        return *pipeline;
    }
};

// OG-397: an actor mesh node's video driver as the oracle's recording stubs (setTransform, setMaterial with the
// CMaterial index, drawMeshBuffer with the buffer).
struct RecordingMeshDriver final : RetailActorMeshDriver, RetailActorSceneRenderNode::Renderer {
    std::vector<std::string> log;
    std::optional<RetailSceneMatrix> world;
    const RetailActorMaterial* material = nullptr;
    const RetailActorSceneNode* node = nullptr;
    void render(RetailActorSceneNode& n, void* data) override { retailActorSceneNodeRender(n, data, *this); }
    void setTransform(const RetailSceneMatrix& matrix) override {
        log.push_back("setTransform");
        world = matrix;
    }
    void setMaterial(const RetailActorMaterial& value) override {
        material = &value;
        log.push_back("setMaterial");
    }
    void drawMeshBuffer(RetailActorSceneNode& n, std::size_t buffer) override {
        std::size_t index = 0;
        while (index < n.materialCount() && n.materialOwner(index).get() != material) ++index;
        if (!log.empty() && log.back() == "setMaterial") log.back() += " m" + std::to_string(index);
        log.push_back("drawMeshBuffer " + std::to_string(buffer));
        node = &n;
    }
    // OG-402: the skin node's drawMeshBuffer of its proxy buffer and its scene's composition.
    const RetailActorDeformationPipeline* pipeline = nullptr;
    std::optional<RetailDeformationView> view;
    void drawSkinMeshBuffer(RetailActorSceneNode& n, std::size_t buffer, const RetailDeformationView& v,
                            std::uint32_t prepared) override {
        std::size_t index = 0;
        while (index < n.materialCount() && n.materialOwner(index).get() != material) ++index;
        if (!log.empty() && log.back() == "setMaterial") log.back() += " m" + std::to_string(index);
        log.push_back("drawSkinMeshBuffer " + std::to_string(buffer) + " prepared " + std::to_string(prepared));
        node = &n;
        view = v;
    }
    const RetailActorDeformationPipeline& deformation(RetailActorSceneNode&) override {
        if (!pipeline) throw std::logic_error("no deformation pipeline bound to the recording driver");
        return *pipeline;
    }
};

void actorRegistrationOracle() {
    const auto registry = builtIns();
    // One geometry mesh node over three buffers with materials solid / additive (transparent) / solid: the +0x174
    // pass bytes onMaterialChanged computes are 0 / 1 / 0, as the oracle's scripted bytes.
    auto source = std::make_shared<RetailActorSceneSource>();
    auto& model = source->model;
    model.path = "registration.bdae";
    for (const auto mode : {CityMaterialMode::solid, CityMaterialMode::additive, CityMaterialMode::solid}) {
        CityMaterial material; material.mode = mode; material.texture = "t.tga";
        model.materialCatalog.push_back({"material" + std::to_string(model.materialCatalog.size()), material});
    }
    CityMesh mesh; mesh.name = "mesh"; mesh.floatNormals = true;
    for (unsigned i = 0; i < 4; ++i) { mesh.positions.push_back({float(i), 0, 0}); mesh.texCoords.push_back({0, 0}); }
    for (int b = 0; b < 3; ++b) mesh.buffers.push_back({"", {0, 1, 2}});
    mesh.rawBoundsCm = RetailSkinBoundingBox{{{0, 0, 0}, {3, 0, 0}}};
    model.meshes.push_back(std::move(mesh));
    model.nodes = {node("mesh-node")};
    model.nodes[0].geometry.push_back({{}, "mesh", {{{}, "material0", 0}, {{}, "material1", 1}, {{}, "material2", 2}}});
    model.nodes[0].instances.push_back({3, 0, {}, "mesh", false});
    model.visualScenes.push_back({"visual", "visual", 0, model.nodes.size()});
    auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(source));
    auto* meshNode = scene->root().findUid("mesh");
    require(meshNode && meshNode->type() == retailSceneMeshType && meshNode->automaticCulling() == 1,
            "OG-390: a geometry mesh node's +0x120 is the ISceneNode ctor's EAC_BOX");
    auto& meshes = *meshNode->mesh();
    const auto byte9 = [&] {
        std::vector<int> out;
        for (const auto& b : meshes.bufferByte9()) out.push_back(b ? int(*b) : -1);
        return out;
    };
    const auto mark = [&] { for (std::size_t b = 0; b < 3; ++b) meshes.setBufferByte9(b, 7); };
    RecordingHost host(registry);
    // Row 1: +0x155 set, not culled: buffers 0..2 in order, pass 4 / 6 / 4 from the pass bytes, data i + 1, +0x120 0
    // at each registration and restored after.
    mark();
    require(meshNode->materialPasses().changed, "a new node's +0x155 is set");
    retailActorOnRegisterSceneNode(*meshNode, host);
    require(host.log == std::vector<std::string>{"isCulled 1", "register m0 1 4 0", "register m1 2 6 0",
                                                 "register m2 3 4 0"} &&
                byte9() == std::vector<int>{1, 1, 1} && !meshNode->materialPasses().changed &&
                meshNode->automaticCulling() == 1,
            "OG-390 oracle row 1: registration order and pass assignment");
    // Row 3: culled: no registration; byte9 = 0 on buffers 1 and 2 only.
    host.log.clear(); host.culled = true; mark();
    retailActorOnRegisterSceneNode(*meshNode, host);
    require(host.log == std::vector<std::string>{"isCulled 1"} && byte9() == std::vector<int>{7, 0, 0} &&
                meshNode->automaticCulling() == 1,
            "OG-390 oracle row 3: a culled node clears byte9 from buffer 1");
    host.culled = false;
    // Row 4: invisible: nothing, +0x155 kept.
    host.log.clear(); mark();
    notifyRetailActorMaterialChanged(*meshNode);
    meshNode->setVisible(false);
    retailActorOnRegisterSceneNode(*meshNode, host);
    require(host.log.empty() && meshNode->materialPasses().changed, "OG-390 oracle row 4: an invisible node returns");
    meshNode->setVisible(true);
    // Row 5: no video driver: +0x155's refresh, then return.
    host.log.clear(); host.driver = false; mark();
    retailActorOnRegisterSceneNode(*meshNode, host);
    require(host.log.empty() && !meshNode->materialPasses().changed && byte9() == std::vector<int>{7, 7, 7},
            "OG-390 oracle row 5: no driver returns after the material refresh");
    host.driver = true;
    // Row 7: the root ('daer', +0x1d8 == 1) and the container register nothing and do not recurse.
    host.log.clear();
    retailActorOnRegisterSceneNode(scene->root(), host);
    retailActorOnRegisterSceneNode(*meshNode->parent(), host);
    require(host.log.empty(), "OG-390 oracle row 7: CRootSceneNode (+0x1d8 == 1) / collada::CSceneNode register nothing");
    // Row 2 (skin): the controller node's +0x120 is constructNode's 2; the deformation's step-0 result 4 registers
    // pass 4 with +0x120 0 at the call.
    auto skinned = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(fixture(CityMaterialMode::solid)));
    auto pipeline = RetailActorDeformationPipeline::create(skinned);
    RetailActorSceneNode* skin = nullptr;
    for (const auto& live : skinned->nodes())
        if (live->type() == retailSceneSkinnedMeshType) skin = live.get();
    require(skin && skin->automaticCulling() == 2, "OG-390: a controller node's +0x120 is constructNode's 2 (0x296c60)");
    host.log.clear();
    rejects([&] { retailActorOnRegisterSceneNode(*skin, host); }, "a skin registration without its pipeline");
    host.pipeline = pipeline.get(); host.log.clear();
    retailActorOnRegisterSceneNode(*skin, host);
    require(host.log == std::vector<std::string>{"isCulled 2", "register m0 1 4 0"} && skin->automaticCulling() == 2,
            "OG-390 oracle row 2: the skin's step-0 result 4 registers pass 4");
    // The switch-off draw list is the same registration onto its own scene manager: three surfaces, the transparent
    // one (buffer 1) in the transparent list after the solid ones.
    const auto list = retailActorSceneDrawList(*scene, nullptr, registry);
    require(list.registrations.size() == 3 && list.registrations[0].buffer == 0 && list.registrations[1].buffer == 2 &&
                list.registrations[2].buffer == 1 && !list.registrations[0].transparentList &&
                !list.registrations[1].transparentList && list.registrations[2].transparentList &&
                list.registrations[0].registerFlags == 16,
            "OG-390: the switch-off list renders the scene manager's solid list, then its transparent list");
    std::cout << "OG-390 actor registration matches the original rows\n";
}

// ---- OG-399: retailColladaMeshOnRegisterSceneNode (the one 0x2a2a09) for a city-shaped node, against the original
// rows of og399_city_mesh_registration.py (the real 0x2a2a09 with the real onMaterialChanged 0x2a2dd9 and the plain
// IColladaMesh::onPrepareBufferForRendering 0x2b2e11). The node is what the session's city mesh nodes present
// (world_host_boundary.cpp CityMeshRegistration): a plain mesh (step 0 answers 16), +0x120 2, one CMaterial per
// buffer. "get i" stands for the original's CMaterial::get(+0x160[i]) + getMaterialRenderer(type) pair in
// onMaterialChanged; "register i data pass culling" for vt+0xbc with the node's +0x120 at the call.
struct CityShapedNode final : RetailColladaMeshRegistration {
    const RetailMaterialRendererRegistry& registry;
    std::vector<std::uint32_t> types;
    RetailActorMaterialPasses passes;
    bool visible = true, mesh = true, driver = true, culled = false;
    std::int32_t culling = 2; // loadCityPart 0x2df1f5: SetCulling 0x2dc079(part, EAC_FRUSTUM_BOX)
    std::size_t buffers;
    std::vector<int> byte9;
    std::vector<std::string> log;
    CityShapedNode(const RetailMaterialRendererRegistry& r, std::vector<std::uint32_t> t)
        : registry(r), types(std::move(t)), buffers(types.size()), byte9(types.size(), 7) {
        // The oracle's setup writes +0x158 / +0x15c = 0xdead / 0xbeef: onMaterialChanged resets them (0x2a2df8..0x2a2e04).
        passes.transparentCount = 0xdead;
        passes.solidCount = 0xbeef;
    }
    bool isVisible() override { return visible; }
    bool hasMesh() override { return mesh; }
    RetailActorMaterialPasses& materialPasses() override { return passes; }
    std::size_t materialCount() override { return types.size(); }
    std::uint32_t materialType(std::size_t i) override {
        log.push_back("get " + std::to_string(i) + " type " + std::to_string(types.at(i)));
        return types.at(i);
    }
    bool hasVideoDriver() override { return driver; }
    const RetailMaterialRendererRegistry& materialRenderers() override { return registry; }
    bool isCulled() override {
        log.push_back("isCulled " + std::to_string(culling));
        return culled;
    }
    std::size_t meshBufferCount() override { return buffers; }
    void setMeshBufferByte9(std::size_t buffer, std::uint8_t value) override { byte9.at(buffer) = value; }
    std::optional<std::int32_t> automaticCulling() override { return culling; }
    void setAutomaticCulling(std::int32_t value) override { culling = value; }
    std::uint32_t prepareBuffer(std::size_t) override { return 16; } // IColladaMesh 0x2b2e11
    std::uint32_t registerBuffer(std::size_t buffer, std::int32_t pass, std::uint32_t prepared) override {
        require(prepared == 16, "a plain mesh's step-0 result is 16");
        log.push_back("register " + std::to_string(buffer) + " " + std::to_string(buffer + 1) + " " +
                      std::to_string(pass) + " " + std::to_string(culling));
        return 1;
    }
};

void cityMeshRegistrationOracle() {
    const auto registry = builtIns();
    using Log = std::vector<std::string>;
    // Row 1: types solid / additive, +0x155 set (the ctor's).
    CityShapedNode one(registry, {0, 13});
    retailColladaMeshOnRegisterSceneNode(one);
    require(one.log == Log{"get 0 type 0", "get 1 type 13", "isCulled 2", "register 0 1 4 0", "register 1 2 6 0"} &&
                one.passes.transparent == std::vector<std::uint8_t>{0, 1} && one.passes.transparentCount == 1 &&
                one.passes.solidCount == 1 && one.byte9 == std::vector<int>{1, 1} && !one.passes.changed &&
                one.culling == 2,
            "OG-399 oracle row 1: a city mesh's onMaterialChanged bytes 0 / 1 and its registrations pass 4 / 6");
    // Row 2: a type with no renderer (40): byte 0, counted solid.
    CityShapedNode two(registry, {13, 40, 0});
    retailColladaMeshOnRegisterSceneNode(two);
    require(two.log == Log{"get 0 type 13", "get 1 type 40", "get 2 type 0", "isCulled 2", "register 0 1 6 0",
                           "register 1 2 4 0", "register 2 3 4 0"} &&
                two.passes.transparent == std::vector<std::uint8_t>{1, 0, 0} && two.passes.transparentCount == 1 &&
                two.passes.solidCount == 2 && two.byte9 == std::vector<int>{1, 1, 1} && two.culling == 2,
            "OG-399 oracle row 2: getMaterialRenderer NULL leaves the pass byte 0");
    // Row 3: +0x155 clear: the stored bytes (1, 0) decide; the counts are untouched.
    CityShapedNode three(registry, {0, 13});
    three.passes = {false, {1, 0}, 0xdead, 0xbeef};
    retailColladaMeshOnRegisterSceneNode(three);
    require(three.log == Log{"isCulled 2", "register 0 1 6 0", "register 1 2 4 0"} &&
                three.passes.transparentCount == 0xdead && three.passes.solidCount == 0xbeef,
            "OG-399 oracle row 3: with +0x155 clear the stale pass bytes decide");
    // Row 4: culled: the refresh first, then byte9 = 0 from buffer 1 only.
    CityShapedNode four(registry, {0, 13, 0});
    four.culled = true;
    retailColladaMeshOnRegisterSceneNode(four);
    require(four.log == Log{"get 0 type 0", "get 1 type 13", "get 2 type 0", "isCulled 2"} &&
                four.byte9 == std::vector<int>{7, 0, 0} && four.passes.transparent == std::vector<std::uint8_t>{0, 1, 0} &&
                !four.passes.changed && four.culling == 2,
            "OG-399 oracle row 4: a culled city mesh clears byte9 from buffer 1");
    // Row 5: one buffer, culled: byte9 untouched.
    CityShapedNode five(registry, {13});
    five.culled = true;
    retailColladaMeshOnRegisterSceneNode(five);
    require(five.log == Log{"get 0 type 13", "isCulled 2"} && five.byte9 == std::vector<int>{7},
            "OG-399 oracle row 5: a one-buffer culled node writes no byte9");
    // Row 6: hidden, and no mesh: nothing, +0x155 kept.
    CityShapedNode six(registry, {0, 13});
    six.visible = false;
    retailColladaMeshOnRegisterSceneNode(six);
    CityShapedNode seven(registry, {0, 13});
    seven.mesh = false;
    retailColladaMeshOnRegisterSceneNode(seven);
    require(six.log.empty() && six.passes.changed && seven.log.empty() && seven.passes.changed,
            "OG-399 oracle row 6: a hidden or mesh-less node does nothing");
    // Row 8 (OG-399 review): three mesh buffers, two CMaterials, culled, stale bytes (5, 5, 5): +0x174 is reallocated
    // to the buffer count, the loop over the CMaterials writes bytes 0 / 1 and byte 2 keeps its 5.
    CityShapedNode eight(registry, {0, 13});
    eight.buffers = 3;
    eight.byte9.assign(3, 7);
    eight.culled = true;
    eight.passes.transparent = {5, 5, 5};
    retailColladaMeshOnRegisterSceneNode(eight);
    require(eight.log == Log{"get 0 type 0", "get 1 type 13", "isCulled 2"} &&
                eight.passes.transparent == std::vector<std::uint8_t>{0, 1, 5} && eight.passes.transparentCount == 1 &&
                eight.passes.solidCount == 1 && eight.byte9 == std::vector<int>{7, 0, 0},
            "OG-399 oracle row 8: +0x174 takes the mesh buffer count; bytes past the CMaterials keep their value");
    // A node with fewer CMaterials than buffers stops at 0x2a2b18 (the original reads +0x160 past +0x168).
    CityShapedNode short_(registry, {0, 13});
    short_.passes.changed = false;
    short_.passes.transparent = {0, 0};
    short_.types.resize(1);
    rejects([&] { retailColladaMeshOnRegisterSceneNode(short_); }, "a buffer past the CMaterial count");

    // OG-399 (OG-390 review): an actor 'emty' mesh node (getType 0x2a27b1's database-path filter: car_light) keeps
    // CColladaMeshSceneNode's vt+0x10 / vt+0x9c / vt+0xf4: it refreshes +0x174 (onMaterialChanged) and registers; its
    // render 0x2a2f5d returns at the same filter. The switch-off list draws nothing for it: collectAllNodes 0x219535
    // skips 'emty' nodes, so it never reaches the list's registration.
    auto source = fixture(CityMaterialMode::additive);
    source->model.path = "car_light_front.bdae";
    auto filtered = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(source));
    RetailActorSceneNode* light = nullptr;
    for (const auto& live : filtered->nodes())
        if (live->type() == retailSceneEmptyType && live->mesh()) light = live.get();
    require(light && light->materialPasses().changed, "OG-399: the car_light database's mesh node is typed 'emty'");
    RecordingHost host(registry);
    retailActorOnRegisterSceneNode(*light, host);
    require(host.log == std::vector<std::string>{"isCulled 1", "register m0 1 6 0"} && !light->materialPasses().changed &&
                light->materialPasses().transparent == std::vector<std::uint8_t>{1},
            "OG-399: an 'emty' mesh node registers through 0x2a2a09 with its onMaterialChanged pass byte");
    notifyRetailActorMaterialChanged(*light);
    require(light->materialPasses().changed, "OG-399: an 'emty' mesh node's notifyMaterialChanged is 0x2a26c1");
    std::size_t drawn = 0;
    const auto filteredPipeline = RetailActorDeformationPipeline::create(filtered);
    for (const auto& r : retailActorSceneDrawList(*filtered, filteredPipeline.get(), registry).registrations)
        drawn += r.node == light;
    require(drawn == 0, "OG-399: collectAllNodes skips the 'emty' mesh node, so the switch-off list draws nothing for it");
    // OG-397: its render 0x2a2f5d (retailActorSceneNodeRender) returns at the filter: no driver call.
    RecordingMeshDriver driver;
    RetailActorSceneRenderNode session(*light, &driver);
    session.render(reinterpret_cast<void*>(std::size_t{1}));
    require(driver.log.empty(), "OG-399 / OG-397: an 'emty' actor mesh node's render makes no driver call");
    std::cout << "OG-399 city mesh registration matches the original rows\n";
}

// ---- OG-397: retailColladaMeshRender (the one CColladaMeshSceneNode::render 0x2a2f5d) against the original rows of
// og397_collada_mesh_render.py (the real 0x2a2f5d under unicorn, recording its strstr / driver / mesh calls). The fake
// node answers what the original reads; each interface call is logged under the original call it stands for.
struct OracleMeshNode final : RetailColladaMeshRender {
    std::string path = "./data/city/santa_monica_block_12.bdae";
    bool driver = true, readOnly = false, mesh = true;
    std::set<std::size_t> nullBuffers;
    std::vector<std::string> log;
    bool hasMesh() override { return mesh; }
    bool databasePathFiltered() override {
        for (const char* s : {"car_light", "light_park", "light_street", "stage_light", "sign"}) {
            log.push_back(std::string("strstr ") + s);
            if (path.find(s) != std::string::npos) return true;
        }
        return false;
    }
    bool hasVideoDriver() override {
        log.push_back("getVideoDriver");
        return driver;
    }
    void setWorldTransform() override { log.push_back("setTransform 1 node+0x24"); }
    bool hasMeshBuffer(std::size_t buffer) override {
        log.push_back("getMeshBuffer " + std::to_string(buffer));
        return !nullBuffers.count(buffer);
    }
    bool readOnlyMaterials() override { return readOnly; }
    void setMaterial(std::size_t buffer, bool bufferMaterial) override {
        const auto i = std::to_string(buffer);
        log.push_back(bufferMaterial ? "getMaterial " + i : "CMaterial::get " + i);
        log.push_back((bufferMaterial ? "setMaterial buffer " : "setMaterial node ") + i);
    }
    void drawMeshBuffer(std::size_t buffer) override { log.push_back("drawMeshBuffer " + std::to_string(buffer)); }
};

void colladaMeshRenderOracle() {
    using Log = std::vector<std::string>;
    const Log misses{"strstr car_light", "strstr light_park", "strstr light_street", "strstr stage_light", "strstr sign"};
    const auto with = [&](Log tail) {
        Log out = misses;
        out.insert(out.end(), tail.begin(), tail.end());
        return out;
    };
    const auto data = [](std::size_t value) { return reinterpret_cast<void*>(value); };
    // Rows 1 / 2: a plain mesh, data 1 and 3.
    OracleMeshNode one;
    retailColladaMeshRender(one, data(1));
    require(one.log == with({"getVideoDriver", "setTransform 1 node+0x24", "getMeshBuffer 0", "CMaterial::get 0",
                             "setMaterial node 0", "drawMeshBuffer 0"}),
            "OG-397 oracle row 1: setTransform(WORLD, +0x24), CMaterial::get(+0x160[0]), setMaterial, drawMeshBuffer");
    OracleMeshNode two;
    retailColladaMeshRender(two, data(3));
    require(two.log == with({"getVideoDriver", "setTransform 1 node+0x24", "getMeshBuffer 2", "CMaterial::get 2",
                             "setMaterial node 2", "drawMeshBuffer 2"}),
            "OG-397 oracle row 2: data 3 draws mesh buffer 2 with +0x160[2]");
    // Rows 3..7: each filter string stops the strstr chain and returns before getVideoDriver.
    std::size_t k = 0;
    for (const char* s : {"car_light", "light_park", "light_street", "stage_light", "sign"}) {
        OracleMeshNode filtered;
        filtered.path = std::string("./data/props/") + s + "_01.bdae";
        retailColladaMeshRender(filtered, data(1));
        require(filtered.log == Log(misses.begin(), misses.begin() + static_cast<std::ptrdiff_t>(++k)),
                std::string("OG-397 oracle: the database-path filter returns on ") + s);
    }
    // Row 8: no video driver.
    OracleMeshNode noDriver;
    noDriver.driver = false;
    retailColladaMeshRender(noDriver, data(1));
    require(noDriver.log == with({"getVideoDriver"}), "OG-397 oracle row 8: a NULL driver returns before setTransform");
    // Row 9: getMeshBuffer NULL after setTransform.
    OracleMeshNode nullBuffer;
    nullBuffer.nullBuffers = {1};
    retailColladaMeshRender(nullBuffer, data(2));
    require(nullBuffer.log == with({"getVideoDriver", "setTransform 1 node+0x24", "getMeshBuffer 1"}),
            "OG-397 oracle row 9: a NULL mesh buffer returns after setTransform");
    // Row 10: ReadOnlyMaterials: the buffer's getMaterial.
    OracleMeshNode readOnly;
    readOnly.readOnly = true;
    retailColladaMeshRender(readOnly, data(2));
    require(readOnly.log == with({"getVideoDriver", "setTransform 1 node+0x24", "getMeshBuffer 1", "getMaterial 1",
                                  "setMaterial buffer 1", "drawMeshBuffer 1"}),
            "OG-397 oracle row 10: ReadOnlyMaterials draws with the buffer's material");
    // Row 11 (the original faults: strstr(NULL) on a NULL mesh database) and a NULL mesh (+0x14c read through NULL)
    // are undefined in the original; the port stops on a mesh-less node.
    OracleMeshNode meshless;
    meshless.mesh = false;
    rejects([&] { retailColladaMeshRender(meshless, data(1)); }, "render 0x2a2f6e on a node without a mesh");
    require(meshless.log.empty(), "OG-397: a mesh-less render makes no call");

    // The actor adapter (retailActorSceneNodeRender): an ordinary 'daem' node of a fixture scene draws mesh buffer 0
    // under its +0x24 with its CMaterial 0; a skin / particle node and an out-of-range buffer stop.
    const auto registry = builtIns();
    auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(fixture(CityMaterialMode::solid)));
    RetailActorSceneNode* ordinary = nullptr;
    for (const auto& live : scene->nodes())
        if (live->type() == retailSceneMeshType && live->mesh()) ordinary = live.get();
    require(ordinary != nullptr, "OG-397: the fixture has an ordinary mesh node");
    scene->root().setPosition({100, 200, 300});
    scene->root().updateAbsolutePosition(true);
    require(ordinary->absolute() != retailSceneIdentity, "OG-397: the ordinary node's +0x24 is not the identity");
    RecordingMeshDriver driver;
    retailActorSceneNodeRender(*ordinary, data(1), driver);
    require(driver.log == Log{"setTransform", "setMaterial m0", "drawMeshBuffer 0"} &&
                driver.world == ordinary->absolute() && driver.material == ordinary->materialOwner(0).get(),
            "OG-397: an actor mesh node's render 0x2a2f5d sets WORLD = +0x24 and CMaterial::get(+0x160[0])");
    const auto buffers = ordinary->mesh()->geometry().buffers.size();
    // OG-397 review: the stop is the getMeshBuffer bound itself (buffer == the array's size), not a later lookup.
    const auto stopText = [](auto action) {
        try { action(); } catch (const std::logic_error& error) { return std::string(error.what()); }
        return std::string();
    };
    require(stopText([&] { retailActorSceneNodeRender(*ordinary, data(buffers + 1), driver); })
                    .find("CColladaMesh::getMeshBuffer 0x2a0e81") != std::string::npos,
            "OG-397: getMeshBuffer past the mesh buffer array stops at 0x2a0e81");
    // OG-402: a skin node's render runs the one 0x2b26c9 (skinnedMeshRenderOracle); without its scene's composition
    // it stops; a render node with no driver stops.
    for (const auto& live : scene->nodes())
        if (live->type() == retailSceneSkinnedMeshType)
            require(stopText([&] { retailActorSceneNodeRender(*live, data(1), driver); })
                            .find("no deformation pipeline") != std::string::npos,
                    "OG-402: a skin node's render reads its scene's deformation composition");
    {
        RetailActorSceneRenderNode unbound(*ordinary);
        rejects([&] { unbound.render(data(1)); }, "an actor render node with no video driver");
    }
    // OG-397 review: a three-buffer node (solid / additive / solid): data 3 draws buffer 2 with CMaterial::get(+0x160[2]),
    // and the switch-off list's buffer 1 surface is its additive CMaterial 1 (setMaterial's, not material 0).
    {
        auto source = std::make_shared<RetailActorSceneSource>();
        auto& model = source->model;
        model.path = "render.bdae";
        for (const auto mode : {CityMaterialMode::solid, CityMaterialMode::additive, CityMaterialMode::solid}) {
            CityMaterial material; material.mode = mode; material.texture = "t.tga";
            model.materialCatalog.push_back({"material" + std::to_string(model.materialCatalog.size()), material});
        }
        CityMesh mesh; mesh.name = "mesh"; mesh.floatNormals = true;
        for (unsigned i = 0; i < 4; ++i) { mesh.positions.push_back({float(i), 0, 0}); mesh.texCoords.push_back({0, 0}); }
        for (int b = 0; b < 3; ++b) mesh.buffers.push_back({"", {0, 1, 2}});
        mesh.rawBoundsCm = RetailSkinBoundingBox{{{0, 0, 0}, {3, 0, 0}}};
        model.meshes.push_back(std::move(mesh));
        model.nodes = {node("mesh-node")};
        model.nodes[0].geometry.push_back({{}, "mesh", {{{}, "material0", 0}, {{}, "material1", 1}, {{}, "material2", 2}}});
        model.nodes[0].instances.push_back({3, 0, {}, "mesh", false});
        model.visualScenes.push_back({"visual", "visual", 0, model.nodes.size()});
        auto multi = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(source));
        auto* meshNode = multi->root().findUid("mesh");
        require(meshNode && meshNode->type() == retailSceneMeshType && meshNode->materialCount() == 3,
                "OG-397: the three-buffer fixture node");
        RecordingMeshDriver three;
        retailActorSceneNodeRender(*meshNode, data(3), three);
        require(three.log == Log{"setTransform", "setMaterial m2", "drawMeshBuffer 2"} &&
                    three.material == meshNode->materialOwner(2).get(),
                "OG-397: data 3 draws mesh buffer 2 with CMaterial::get(+0x160[2])");
        const auto multiPipeline = RetailActorDeformationPipeline::create(multi);
        const auto multiList = retailActorSceneDrawList(*multi, multiPipeline.get(), registry);
        bool additive = false;
        for (std::size_t i = 0; i < multiList.registrations.size(); ++i)
            if (multiList.registrations[i].node == meshNode && multiList.registrations[i].buffer == 1)
                additive = multiList.surfaces.at(i).materialMode == CityMaterialMode::additive;
        require(additive, "OG-397: the switch-off list draws buffer 1 with its setMaterial (CMaterial 1, additive)");
    }
    // The switch-off list draws the same node through the same function: its registration's surface uses that
    // CMaterial, its vertices are the node's +0x24 over the mesh positions.
    const auto pipeline = RetailActorDeformationPipeline::create(scene);
    const auto list = retailActorSceneDrawList(*scene, pipeline.get(), registry);
    bool listed = false;
    for (std::size_t i = 0; i < list.registrations.size(); ++i)
        if (list.registrations[i].node == ordinary && list.registrations[i].buffer == 0) {
            const auto& r = list.registrations[i];
            const auto& p = ordinary->mesh()->geometry().positions.at(0);
            const auto& m = ordinary->absolute();
            const auto& v = list.vertices.at(r.vertexBase);
            listed = !r.worldIdentity && v.position[0] == m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12] &&
                     list.surfaces[i].materialMode == ordinary->materialOwner(0)->current().mode;
        }
    require(listed, "OG-397: the switch-off draw list draws the ordinary node through render 0x2a2f5d");
    // The input of the software reflection texgen: the source normal under WORLD's 3x3, neither normalized nor through the
    // inverse transpose, and whether the source stream is float32 (the original generates coordinates only from that).
    for (const bool floats : {true, false}) {
        auto source = fixture(CityMaterialMode::solid);
        for (auto& mesh : source->model.meshes) {
            mesh.floatNormals = floats || mesh.name != "shadow"; // the skin's morph takes only float normals
            for (auto& normal : mesh.normals) normal = {0.25f, -0.5f, 2};
        }
        auto scaled = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(std::move(source)));
        scaled->root().setPosition({100, 200, 300});
        scaled->root().setScale({2, 3, 4});
        scaled->root().updateAbsolutePosition(true);
        const auto scaledPipeline = RetailActorDeformationPipeline::create(scaled);
        const auto drawn = retailActorSceneDrawList(*scaled, scaledPipeline.get(), registry);
        std::size_t vertices = 0;
        for (const auto& r : drawn.registrations) {
            if (r.node->type() != retailSceneMeshType || !r.node->mesh()) continue;
            for (std::size_t i = r.sourceFirst; i < r.sourceEnd; ++i, ++vertices)
                require(drawn.vertices.at(r.vertexBase + i - r.sourceFirst).reflectionNormal ==
                            std::array<float, 4>{0.5f, -1.5f, 8, floats ? 1.f : 0.f},
                        "an ordinary node's raw normal for the reflection coordinates");
        }
        require(vertices == 16, "the ordinary node's vertices: " + std::to_string(vertices));
    }
    std::cout << "OG-397 CColladaMeshSceneNode::render matches the original rows\n";
}

// ---- OG-402: retailSkinnedMeshRender (the one CSkinnedMeshSceneNode::render 0x2b26c9) against the original rows of
// og402_skinned_mesh_render.py (the real 0x2b26c9, operator* 0x2b12e9 and rowMatrixProduct34 0x2b0e15 under unicorn,
// recording its driver / mesh calls). The fake node answers what the original reads; each interface call is logged under
// the original call it stands for.
struct OracleSkinNode final : RetailSkinnedMeshRender {
    bool driver = true, mesh = true, enabled = true, present = false, bindIdentity = false, readOnly = false;
    std::int32_t type = 2;
    std::uint32_t prepared = 4;
    std::set<std::size_t> nullBuffers;
    std::vector<std::string> log;
    bool hasVideoDriver() override {
        log.push_back("getVideoDriver");
        return driver;
    }
    bool hasMesh() override { return mesh; }
    bool skinningEnabled() override { return enabled; }
    bool processBuffersPresent() override { return present; }
    std::int32_t meshType() override {
        log.push_back("getType");
        return type;
    }
    bool bindShapeIdentity() override { return bindIdentity; }
    void setIdentityWorldTransform() override { log.push_back("setTransform 1 IdentityMatrix"); }
    void setNodeWorldTransform() override { log.push_back("setTransform 1 node+0x24"); }
    void setBindShapeWorldTransform() override { log.push_back("setTransform 1 product"); }
    bool hasMeshBuffer(std::size_t buffer) override {
        log.push_back("getMeshBuffer " + std::to_string(buffer));
        return !nullBuffers.count(buffer);
    }
    std::uint32_t prepareBuffer(std::size_t buffer) override {
        log.push_back("onPrepareBufferForRendering 1 " + std::to_string(buffer));
        return prepared;
    }
    bool readOnlyMaterials() override { return readOnly; }
    void setMaterial(std::size_t buffer, bool bufferMaterial) override {
        const auto i = std::to_string(buffer);
        log.push_back(bufferMaterial ? "getMaterial " + i : "CMaterial::get " + i);
        log.push_back((bufferMaterial ? "setMaterial buffer " : "setMaterial node ") + i);
    }
    void drawMeshBuffer(std::size_t buffer) override { log.push_back("drawMeshBuffer " + std::to_string(buffer)); }
    void releaseProcessBuffer(std::size_t buffer) override { log.push_back("releaseProcessBuffer " + std::to_string(buffer)); }
};

RetailSceneMatrix matrixWords(const std::array<std::uint32_t, 16>& words) {
    RetailSceneMatrix m{};
    std::memcpy(m.data(), words.data(), sizeof m);
    return m;
}

void skinnedMeshRenderOracle() {
    using Log = std::vector<std::string>;
    const auto data = [](std::size_t value) { return reinterpret_cast<void*>(value); };
    const Log identity{"getVideoDriver", "setTransform 1 IdentityMatrix"};
    const auto with = [](Log head, Log tail) {
        head.insert(head.end(), tail.begin(), tail.end());
        return head;
    };
    // Row 1: enabled, absent: identity, prepare(1), flag 4: release after the draw.
    OracleSkinNode one;
    retailSkinnedMeshRender(one, data(1));
    require(one.log == with(identity, {"getMeshBuffer 0", "onPrepareBufferForRendering 1 0", "CMaterial::get 0",
                                       "setMaterial node 0", "drawMeshBuffer 0", "releaseProcessBuffer 0"}),
            "OG-402 oracle row 1: identity WORLD, prepare(1), draw, release after flag 4");
    // Row 2: prepare 16, data 3: no release.
    OracleSkinNode two;
    two.prepared = 16;
    retailSkinnedMeshRender(two, data(3));
    require(two.log == with(identity, {"getMeshBuffer 2", "onPrepareBufferForRendering 1 2", "CMaterial::get 2",
                                       "setMaterial node 2", "drawMeshBuffer 2"}),
            "OG-402 oracle row 2: no release without flag 4");
    // Row 3: prepare 5 has flag 4.
    OracleSkinNode five;
    five.prepared = 5;
    retailSkinnedMeshRender(five, data(2));
    require(five.log.back() == "releaseProcessBuffer 1", "OG-402 oracle row 3: prepare result 5 releases");
    // Rows 4 / 5: process buffers present (enabled or disabled): identity, no prepare.
    for (const bool enabled : {true, false}) {
        OracleSkinNode present;
        present.enabled = enabled;
        present.present = true;
        retailSkinnedMeshRender(present, data(1));
        require(present.log == with(identity, {"getMeshBuffer 0", "CMaterial::get 0", "setMaterial node 0",
                                               "drawMeshBuffer 0"}),
                "OG-402 oracle rows 4 / 5: present process buffers draw under the identity with no prepare");
    }
    // Rows 6 / 7: disabled, absent: getType; 2 with +0x26 set, or not 2: WORLD = +0x24.
    for (const std::int32_t type : {2, 0}) {
        OracleSkinNode disabled;
        disabled.enabled = false;
        disabled.bindIdentity = type == 2;
        disabled.type = type;
        retailSkinnedMeshRender(disabled, data(1));
        require(disabled.log == Log{"getVideoDriver", "getType", "setTransform 1 node+0x24", "getMeshBuffer 0",
                                    "CMaterial::get 0", "setMaterial node 0", "drawMeshBuffer 0"},
                "OG-402 oracle rows 6 / 7: a disabled skin with no process buffers draws under +0x24");
    }
    // Rows 8 / 9: getType 2, bind shape not identity: WORLD = +0x24 * bind shape.
    OracleSkinNode product;
    product.enabled = false;
    retailSkinnedMeshRender(product, data(1));
    require(product.log == Log{"getVideoDriver", "getType", "setTransform 1 product", "getMeshBuffer 0",
                               "CMaterial::get 0", "setMaterial node 0", "drawMeshBuffer 0"},
            "OG-402 oracle row 8: the bind-shape product WORLD");
    // The product's words: operator* 0x2b12e9 / rowMatrixProduct34 0x2b0e15 over the oracle's matrices, bit for bit.
    const auto absolute = matrixWords({0x3f60a941, 0x3ef57744, 0x00000000, 0x00000000, 0xbef57744, 0x3f60a941,
                                       0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x3fa00000, 0x00000000,
                                       0xc746409a, 0xc6ff8fcd, 0x447a80a4, 0x3f800000});
    const auto bind = matrixWords({0x3f7d70a4, 0x3c6703b0, 0xbdcccccd, 0x00000000, 0xbc4985f0, 0x3f8147ae, 0x3cf5c28f,
                                   0x00000000, 0x3dcccccd, 0xbced9168, 0x3f7ae148, 0x00000000, 0x3fc00000, 0xc0100000,
                                   0x42c24000, 0x3f800000});
    const auto expected = matrixWords({0x3f5caf1b, 0x3ef958c0, 0xbe000000, 0x00000000, 0xbefd727b, 0x3f6165ed,
                                       0x3d199999, 0x00000000, 0x3dd033f6, 0x3cb84288, 0x3f9ccccd, 0x00000000,
                                       0xc7463e35, 0xc6ff9250, 0x448c6d52, 0x3f800000});
    const auto multiplied = retailSceneMultiply(absolute, bind);
    require(std::memcmp(multiplied.data(), expected.data(), sizeof expected) == 0,
            "OG-402 oracle row 8: retailSceneMultiply(+0x24, bind shape) is rowMatrixProduct34's words");
    // Rows 10 / 11: no driver or no mesh: getVideoDriver, return.
    OracleSkinNode noDriver;
    noDriver.driver = false;
    retailSkinnedMeshRender(noDriver, data(1));
    OracleSkinNode noMesh;
    noMesh.mesh = false;
    retailSkinnedMeshRender(noMesh, data(1));
    require(noDriver.log == Log{"getVideoDriver"} && noMesh.log == Log{"getVideoDriver"},
            "OG-402 oracle rows 10 / 11: getVideoDriver first, then a NULL driver or mesh returns");
    // Row 12: getMeshBuffer NULL after setTransform, before any prepare.
    OracleSkinNode nullBuffer;
    nullBuffer.nullBuffers = {1};
    retailSkinnedMeshRender(nullBuffer, data(2));
    require(nullBuffer.log == with(identity, {"getMeshBuffer 1"}),
            "OG-402 oracle row 12: a NULL mesh buffer returns after setTransform, before onPrepareBufferForRendering");
    // Row 13: ReadOnlyMaterials: the buffer's getMaterial.
    OracleSkinNode readOnly;
    readOnly.present = true;
    readOnly.readOnly = true;
    retailSkinnedMeshRender(readOnly, data(2));
    require(readOnly.log == with(identity, {"getMeshBuffer 1", "getMaterial 1", "setMaterial buffer 1",
                                            "drawMeshBuffer 1"}),
            "OG-402 oracle row 13: ReadOnlyMaterials draws with the buffer's material");

    // The actor adapter (retailActorSceneNodeRender): the fixture's skin node over its scene's composition.
    const auto registry = builtIns();
    auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(fixture(CityMaterialMode::solid)));
    const auto pipeline = RetailActorDeformationPipeline::create(scene);
    RetailActorSceneNode* skinNode = nullptr;
    for (const auto& live : scene->nodes())
        if (live->type() == retailSceneSkinnedMeshType) skinNode = live.get();
    require(skinNode && retailActorNodeDeformation(*skinNode) == pipeline,
            "OG-402: the skin node's scene composition is found through its root (rootScene() of the nearest root)");
    scene->root().setPosition({100, 200, 300});
    scene->root().updateAbsolutePosition(true);
    auto& process = pipeline->process(*skinNode->mesh());
    RecordingMeshDriver driver;
    driver.pipeline = pipeline.get();
    retailActorSceneNodeRender(*skinNode, data(1), driver);
    require(driver.log == Log{"setTransform", "setMaterial m0", "drawSkinMeshBuffer 0 prepared 4"} &&
                driver.world == retailSceneIdentity && driver.material == skinNode->materialOwner(0).get() &&
                driver.view && driver.view->positionsPresent() && !process.processBuffersPresent(),
            "OG-402: an enabled skin draws its prepared proxy buffer under the identity, then releases it (flag 4)");
    // The view outlives the release: it is the stream drawMeshBuffer received (base*0.75 + target0*0.25).
    const auto streams = driver.view->streams();
    // The root moved by (100, 200, 300): the palette carries the joint's absolute translation (WORLD stays identity).
    require(std::abs(streams.currentPositions.at(2)[0] - (3 * .75f + 40 * .25f + 100)) < 1e-3f,
            "OG-402: the drawn proxy buffer is the skin's current process stream");
    // Disabled with no process buffers (0x2b27ca): the fixture's bind shape is the identity (+0x26 set): WORLD = +0x24.
    process.setSkinningEnabled(false);
    require(!process.processBuffersPresent() && skinNode->mesh()->bindShapeIdentity(), "OG-402: disabled, absent fixture");
    RecordingMeshDriver disabled;
    disabled.pipeline = pipeline.get();
    retailActorSceneNodeRender(*skinNode, data(1), disabled);
    require(disabled.log == Log{"setTransform", "setMaterial m0", "drawSkinMeshBuffer 0 prepared 0"} &&
                disabled.world == skinNode->absolute(),
            "OG-402: a disabled skin with no process buffers and an identity bind shape draws under +0x24, no prepare");
    // A non-identity bind shape: WORLD = +0x24 * bind shape (the node's +0x24 identity hint is clear).
    {
        auto source = fixture(CityMaterialMode::solid);
        source->skins[0].bindShape = bind;
        // OG-402 review: over the ordinary base (not the deferred morph), so the disabled skin's proxy borrows a current
        // source stream (RetailDeformationMesh::setSkinningEnabled(false)).
        source->skins[0].sourceUid = "base";
        auto bound = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(source));
        const auto boundPipeline = RetailActorDeformationPipeline::create(bound);
        RetailActorSceneNode* boundSkin = nullptr;
        for (const auto& live : bound->nodes())
            if (live->type() == retailSceneSkinnedMeshType) boundSkin = live.get();
        bound->root().setPosition({100, 200, 300});
        bound->root().updateAbsolutePosition(true);
        boundPipeline->process(*boundSkin->mesh()).setSkinningEnabled(false);
        require(!boundSkin->mesh()->bindShapeIdentity() && !boundSkin->absoluteIdentityHint(),
                "OG-402: the bound fixture's +0x26 and +0x24 identity hint are clear");
        RecordingMeshDriver product;
        product.pipeline = boundPipeline.get();
        retailActorSceneNodeRender(*boundSkin, data(1), product);
        require(product.world == retailSceneMultiply(boundSkin->absolute(), bind),
                "OG-402: a disabled skin with no process buffers draws under +0x24 * bind shape");
        // OG-402 review: the switch-off list's drawMeshBuffer of the same branch transforms the drawn proxy stream by
        // that WORLD as an ordinary node's (point / normal basis / raw linear reflection normal), with no preparation.
        require(product.world && product.view, "OG-402 review: the product render recorded its WORLD and view");
        const auto world = *product.world;
        const auto drawnStreams = product.view->streams();
        const auto offList = retailActorSceneDrawList(*bound, boundPipeline.get(), registry);
        const RetailActorDrawList::Registration* off = nullptr;
        for (const auto& r : offList.registrations)
            if (r.node == boundSkin) off = &r;
        require(off && !off->worldIdentity && off->prepareFlags == 0 && off->sourceEnd > off->sourceFirst &&
                    !drawnStreams.currentNormals.empty(),
                "OG-402 review: the switch-off disabled skin registers under its non-identity WORLD, unprepared");
        const auto close3 = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
            for (std::size_t c = 0; c < 3; ++c)
                if (!(std::abs(a[c] - b[c]) <= 1e-3f * std::max(1.f, std::abs(b[c])))) return false;
            return true;
        };
        const auto lin = [](const RetailSceneMatrix& m, const std::array<float, 3>& v) {
            return std::array<float, 3>{m[0] * v[0] + m[4] * v[1] + m[8] * v[2], m[1] * v[0] + m[5] * v[1] + m[9] * v[2],
                                        m[2] * v[0] + m[6] * v[1] + m[10] * v[2]};
        };
        // The inverse-transpose of WORLD's 3x3 (the ordinary path's normal basis), as a reference.
        const std::array<float, 3> c0{world[0], world[1], world[2]}, c1{world[4], world[5], world[6]},
            c2{world[8], world[9], world[10]};
        const auto cross = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
            return std::array<float, 3>{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        };
        const auto x0 = cross(c1, c2), x1 = cross(c2, c0), x2 = cross(c0, c1);
        const float det = c0[0] * x0[0] + c0[1] * x0[1] + c0[2] * x0[2];
        bool transformed = true;
        for (std::size_t i = off->sourceFirst; i < off->sourceEnd; ++i) {
            const auto& v = offList.vertices.at(off->vertexBase + (i - off->sourceFirst));
            const auto& p = drawnStreams.currentPositions.at(i);
            const auto& n = drawnStreams.currentNormals.at(i);
            auto expectedPosition = lin(world, p);
            for (std::size_t c = 0; c < 3; ++c) expectedPosition[c] += world[12 + c];
            std::array<float, 3> expectedNormal{};
            for (std::size_t c = 0; c < 3; ++c) expectedNormal[c] = (x0[c] * n[0] + x1[c] * n[1] + x2[c] * n[2]) / det;
            const auto raw = lin(world, n);
            transformed = transformed && close3(v.position, expectedPosition) && close3(v.normal, expectedNormal) &&
                          close3({v.reflectionNormal[0], v.reflectionNormal[1], v.reflectionNormal[2]}, raw) &&
                          v.reflectionNormal[3] == (drawnStreams.floatNormals ? 1.f : 0.f) &&
                          !close3(v.position, p);
        }
        require(transformed, "OG-402 review: the switch-off disabled skin's vertices are its proxy stream under WORLD");
    }
    // OG-402 review: byte +0x26 is the ctor's tolerant isIdentity of the bind shape, so a near-identity bind shape keeps
    // WORLD = +0x24 bit for bit (0x2b27d8), never +0x24 * bind; and a second mesh buffer (data 2) draws with its own
    // CMaterial::get(+0x160[1]) and getMeshBuffer(1).
    {
        auto source = fixture(CityMaterialMode::solid);
        CityMaterial second;
        second.mode = CityMaterialMode::solid;
        second.texture = "other.tga";
        source->model.materialCatalog.push_back({"material2", second});
        source->model.meshes[0].buffers.push_back({"", {6, 7, 8}});
        source->model.nodes[0].geometry[0].materials.push_back({{}, "material2", 1});
        source->skins[0].sourceUid = "base";
        auto nearIdentity = retailSceneIdentity;
        nearIdentity[0] = 1.0000005f;
        source->skins[0].bindShape = nearIdentity;
        auto nearScene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(source));
        const auto nearPipeline = RetailActorDeformationPipeline::create(nearScene);
        RetailActorSceneNode* nearSkin = nullptr;
        for (const auto& live : nearScene->nodes())
            if (live->type() == retailSceneSkinnedMeshType) nearSkin = live.get();
        require(nearSkin && nearSkin->mesh()->bindShapeIdentity() && nearSkin->materialCount() == 2 &&
                    nearSkin->materialOwner(0) != nearSkin->materialOwner(1),
                "OG-402 review: the near-identity bind fixture sets +0x26 and has two buffers' materials");
        nearScene->root().setPosition({100, 200, 300});
        nearScene->root().updateAbsolutePosition(true);
        auto& nearProcess = nearPipeline->process(*nearSkin->mesh());
        nearProcess.setSkinningEnabled(false);
        RecordingMeshDriver nearDriver;
        nearDriver.pipeline = nearPipeline.get();
        retailActorSceneNodeRender(*nearSkin, data(1), nearDriver);
        require(nearDriver.world && std::memcmp(nearDriver.world->data(), nearSkin->absolute().data(),
                                                sizeof(RetailSceneMatrix)) == 0,
                "OG-402 review: +0x26 set: WORLD is +0x24 bit for bit, not +0x24 * the near-identity bind shape");
        nearProcess.setSkinningEnabled(true);
        RecordingMeshDriver secondBuffer;
        secondBuffer.pipeline = nearPipeline.get();
        retailActorSceneNodeRender(*nearSkin, data(2), secondBuffer);
        require(secondBuffer.log == Log{"setTransform", "setMaterial m1", "drawSkinMeshBuffer 1 prepared 4"} &&
                    secondBuffer.material == nearSkin->materialOwner(1).get() && secondBuffer.view &&
                    &secondBuffer.view->topology() == &secondBuffer.view->geometry().buffers.at(1),
                "OG-402 review: data 2 draws mesh buffer 1 with CMaterial::get(+0x160[1])");
    }
    // OG-402 review: operator*(CMatrix4, SMatrix) 0x2b12e9 copies the SSkin bind shape's 16 words when +0x24's
    // definitelyIdentity byte (+0x40) is set (oracle row "disabled, absent, absolute identity hint"). The byte reaches a
    // skin node's absolute through setRelativeTransformation(m, true) (OG-282) on an unparented root whose update runs
    // on flag 0x80 alone (setParent 0x273415, no recomposition) and a flagged relative on the skin node.
    {
        auto source = fixture(CityMaterialMode::solid);
        source->skins[0].bindShape = bind;
        source->skins[0].sourceUid = "base";
        auto hinted = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(source));
        const auto hintedPipeline = RetailActorDeformationPipeline::create(hinted);
        RetailActorSceneNode* hintedSkin = nullptr;
        for (const auto& live : hinted->nodes())
            if (live->type() == retailSceneSkinnedMeshType) hintedSkin = live.get();
        auto translated = retailSceneIdentity;
        translated[12] = 7;
        translated[13] = -3;
        hinted->root().setRelativeTransformation(retailSceneIdentity, true);
        for (auto* at = hintedSkin->parent(); at && at != &hinted->root(); at = at->parent())
            at->setRelativeTransformation(at->relative(), true);
        hintedSkin->setRelativeTransformation(translated, true);
        RetailActorGraph graph;
        graph.setParent(RetailActorGraph::reference(hinted), nullptr);
        hinted->root().updateAbsolutePosition(true);
        require(hintedSkin->absoluteIdentityHint() && hintedSkin->absolute() == translated &&
                    !hintedSkin->mesh()->bindShapeIdentity(),
                "OG-402 review: the skin node's absolute carries the definitelyIdentity byte over a translation");
        hintedPipeline->process(*hintedSkin->mesh()).setSkinningEnabled(false);
        RecordingMeshDriver hintedDriver;
        hintedDriver.pipeline = hintedPipeline.get();
        retailActorSceneNodeRender(*hintedSkin, data(1), hintedDriver);
        require(hintedDriver.world && std::memcmp(hintedDriver.world->data(), bind.data(), sizeof bind) == 0,
                "OG-402 review: a flagged +0x24 draws under the SSkin bind shape's words (operator* 0x2b12fe copy)");
    }
    // The switch-off list draws the skin through the same function: identity WORLD and the flag-4 release.
    process.setSkinningEnabled(true);
    const auto list = retailActorSceneDrawList(*scene, pipeline.get(), registry);
    bool listed = false;
    for (const auto& r : list.registrations)
        listed = listed || (r.node == skinNode && r.worldIdentity && r.prepareFlags == 4);
    require(listed && !process.processBuffersPresent(),
            "OG-402: the switch-off draw list draws the skin through render 0x2b26c9");
    std::cout << "OG-402 CSkinnedMeshSceneNode::render matches the original rows\n";
}

// OG-515: CColladaMeshSceneNode::getRenderVertexCount 0x2a26cd on an actor node (SDefaultNodeEntry::operator< 0x29f205's
// tie): getMeshBuffer(data - 1)'s getVertexCount, the mesh's shared source stream (its positions), for every buffer.
void og515RenderVertexCount() {
    const auto data = [](std::size_t value) { return reinterpret_cast<void*>(value); };
    auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(fixture(CityMaterialMode::solid)));
    std::size_t checked = 0;
    for (const auto& live : scene->nodes()) {
        RetailActorSceneRenderNode render(*live);
        const auto type = live->type();
        if ((type == retailSceneMeshType || type == retailSceneSkinnedMeshType) && live->mesh()) {
            const auto& geometry = live->mesh()->geometry();
            require(!geometry.buffers.empty() && !geometry.positions.empty(), "OG-515 fixture: a mesh with buffers");
            for (std::size_t b = 1; b <= geometry.buffers.size(); ++b)
                require(render.renderVertexCount(data(b)) == static_cast<std::int32_t>(geometry.positions.size()),
                        "OG-515: getRenderVertexCount is the mesh's source stream vertex count for every buffer");
            rejects([&] { render.renderVertexCount(data(0)); }, "getRenderVertexCount(data 0): getMeshBuffer(-1)");
            rejects([&] { render.renderVertexCount(data(geometry.buffers.size() + 1)); },
                    "getRenderVertexCount past the mesh's buffers");
            ++checked;
        } else if (type != retailSceneEmptyType && type != retailSceneMeshType && type != retailSceneSkinnedMeshType) {
            rejects([&] { render.renderVertexCount(data(1)); }, "getRenderVertexCount on a class with no solid entry");
        }
    }
    require(checked >= 2, "OG-515: the fixture's mesh and skin nodes were checked");
}

int main(int argc, char** argv) {
    try {
        contracts();
        actorRegistrationOracle();
        cityMeshRegistrationOracle();
        colladaMeshRenderOracle();
        skinnedMeshRenderOracle();
        og515RenderVertexCount();
        if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
        std::cout << "RetailActorScene draw-list checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
