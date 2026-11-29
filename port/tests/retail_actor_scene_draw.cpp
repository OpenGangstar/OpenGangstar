// OG-172: the RetailActorScene draw list (retail_actor_scene_draw.h) against its original
// render contract (synthetic) and against the existing city_view actor draw inputs (--assets).
#include "retail_actor_scene_draw.h"
#include "retail_actor_deformation.h"
#include "retail_actor_resource.h"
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

// ---- --assets: equivalence with the existing city_view actor draw inputs ----

using SurfaceKey = std::tuple<std::string, uint32_t, uint32_t>;

SurfaceKey key(const CitySurface& surface) {
    return {surface.texture, static_cast<uint32_t>(surface.materialMode), surface.indexCount};
}

struct Stats {
    double position = 0, normal = 0, reflection = 0;
    size_t surfaces = 0, triangles = 0, cityNonfinite = 0, actorNonfinite = 0; // index references
};

void compareSurface(const CityDrawData& city, const CitySurface& a, const RetailActorDrawList& actor,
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
        const auto& p = city.vertices.at(city.indices.at(a.firstIndex + i));
        const auto& q = actor.vertices.at(actor.indices.at(b.firstIndex + i));
        require(p.uv == q.uv && p.color == q.color && p.auxiliaryUv == q.auxiliaryUv, label + ": exact vertex attributes");
        const auto finite = [](const std::array<float, 3>& v) {
            return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
        };
        if (!finite(p.position) || !finite(q.position)) {
            stats.cityNonfinite += !finite(p.position);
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

void compareModel(ResourceFileSystem& files, const RetailMaterialRendererRegistry& registry,
                  const std::string& path, bool vehicle) {
    CityActor actor{};
    actor.name = path;
    actor.model = loadCityScene(files, path);
    actor.skins = loadCityActorSkins(actor.model);
    const CityAssets city{};
    const auto draw = prepareCityActorModel(city, actor, vehicle);

    auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(files, path));
    auto pipeline = RetailActorDeformationPipeline::create(
        scene, vehicle ? RetailColladaFactory::carFactory : RetailColladaFactory::defaultFactory);
    // The one layer difference is the shadow's first render child: the city path sets it in
    // appendScene; in the original it is the shadow owner's setRenderingLayer(1) (Character via
    // RetailActorGraph::registerShadow, Vehicle::setupSceneNode's first-child vt+0xec), not
    // RetailActorScene construction. Prove it is the only one, then apply that owner's write.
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
    std::map<SurfaceKey, std::vector<size_t>> cityByKey, actorByKey;
    for (size_t i = 0; i < draw.surfaces.size(); ++i) cityByKey[key(draw.surfaces[i])].push_back(i);
    for (size_t i = 0; i < list.surfaces.size(); ++i) actorByKey[key(list.surfaces[i])].push_back(i);
    require(draw.surfaces.size() == list.surfaces.size(), path + ": surface count " +
            std::to_string(draw.surfaces.size()) + " vs " + std::to_string(list.surfaces.size()));
    require(cityByKey.size() == actorByKey.size(), path + ": surface identities");
    // A vehicle's city path draws its skins unskinned (static node transforms) outside door
    // animations, and through poseCityActors' skinning at the rest pose during them; compare
    // each surface against both and report the static deviation separately.
    std::optional<CityDrawData> skinnedVehicle;
    if (vehicle) skinnedVehicle = prepareCityActorModel(city, actor, false);
    Stats stats;
    double staticDeviation = 0;
    size_t layerDifferences = 0, skinnedMatches = 0;
    std::map<std::string, std::array<double, 3>> actorCentroids;
    std::vector<std::string> divergent;
    // Equal-identity surfaces (the four wheels) pair greedily by least position error; both
    // city variants come from the same appendScene, so they share surface indices.
    require(!skinnedVehicle || skinnedVehicle->surfaces.size() == draw.surfaces.size(), path + ": city variants");
    for (const auto& [k, indices] : cityByKey) {
        const auto found = actorByKey.find(k);
        require(found != actorByKey.end() && found->second.size() == indices.size(), path + ": surface pairing");
        auto remaining = found->second;
        for (size_t j = 0; j < indices.size(); ++j) {
            const auto& a = draw.surfaces[indices[j]];
            // Pairing metric only (no checks): attribute mismatches rank last.
            const auto errorOf = [&](const CityDrawData& source, size_t actorIndex) {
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
                return std::min(errorOf(draw, x), skinnedVehicle ? errorOf(*skinnedVehicle, x) : 1e30) <
                       std::min(errorOf(draw, y), skinnedVehicle ? errorOf(*skinnedVehicle, y) : 1e30);
            });
            const auto actorIndex = *best;
            remaining.erase(best);
            const auto& b = list.surfaces[actorIndex];
            const auto before = stats.position;
            stats.position = 0;
            compareSurface(draw, a, list, b, stats, path + " " + std::get<0>(k));
            const auto staticError = stats.position;
            auto error = staticError;
            if (skinnedVehicle) {
                const auto skinned = errorOf(*skinnedVehicle, actorIndex);
                if (skinned < error) { error = skinned; ++skinnedMatches; }
                staticDeviation = std::max(staticDeviation, staticError);
            }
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
                std::cout << "divergent {\"node\":" << std::quoted(registration.node->uid()) << ",\"cityCentroid\":["
                          << p[0] << ',' << p[1] << ',' << p[2] << "],\"actorCentroid\":[" << q[0] << ',' << q[1] << ','
                          << q[2] << "]}\n";
            }
            std::cout << "surface {\"texture\":" << std::quoted(a.texture) << ",\"mode\":" << uint32_t(a.materialMode)
                      << ",\"indices\":" << a.indexCount << ",\"node\":" << std::quoted(registration.node->uid())
                      << ",\"skin\":" << (registration.worldIdentity ? "true" : "false")
                      << ",\"cityLayer\":" << a.node->renderingLayer << ",\"actorLayer\":" << b.node->renderingLayer
                      << ",\"maxPositionError\":" << error << ",\"staticPathError\":" << staticError << "}\n";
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
              << ",\"staticPathDeviation\":" << staticDeviation << ",\"skinnedPathMatches\":" << skinnedMatches
              << ",\"cityNonfinite\":" << stats.cityNonfinite << ",\"actorNonfinite\":" << stats.actorNonfinite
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
    require(stats.cityNonfinite == 0, path + ": city path nonfinite position");
    // Positions: the city path composes its own node transforms and skeleton (nodeTransform,
    // animatedSkeleton, poseSkinnedMesh); the actor path uses the original cached absolute
    // matrices and CColladaSkinnedMesh::skin. Both are float32 over centimetre scenes. A surface
    // beyond 0.01 cm must be a wheel whose actor-path placement is the exact X mirror of its
    // opposite wheel (the city path's own nodeTransform places it elsewhere).
    for (const auto& uid : divergent) {
        const bool left = uid.find("_left") != std::string::npos, right = uid.find("_right") != std::string::npos;
        require(uid.compare(0, 6, "wheel_") == 0 && left != right, path + ": divergent non-wheel surface " + uid);
        auto mirror = uid;
        mirror.replace(mirror.find(left ? "_left" : "_right"), left ? 5 : 6, left ? "_right" : "_left");
        require(std::find(divergent.begin(), divergent.end(), mirror) == divergent.end(), path + ": both wheels diverge");
        const auto& q = actorCentroids.at(uid);
        const auto& m = actorCentroids.at(mirror);
        require(std::abs(q[0] + m[0]) < 0.01 && std::abs(q[1] - m[1]) < 0.01 && std::abs(q[2] - m[2]) < 0.01,
                path + ": actor-path wheel " + uid + " mirrors " + mirror);
    }
    require(layerDifferences == 0, path + ": transparent-sort layers agree after the shadow owner's write");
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
}
} // namespace

int main(int argc, char** argv) {
    try {
        contracts();
        if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
        std::cout << "RetailActorScene draw-list checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
