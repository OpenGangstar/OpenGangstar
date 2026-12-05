// OG-172: the RetailActorScene draw list (retail_actor_scene_draw.h) against its original
// render contract (synthetic) and against the existing city_view actor draw inputs (--assets).
#include "retail_actor_scene_draw.h"
#include "retail_actor_deformation.h"
#include "retail_actor_material.h"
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
    // OG-185: city_view draws every skin (vehicle interiors and bodies included) through the
    // rest-pose software-skinned stream, with the original node rotation sense, so there is one
    // city variant and its static deviation from the actor path is 0.
    Stats stats;
    double staticDeviation = 0;
    size_t layerDifferences = 0;
    std::map<std::string, std::array<double, 3>> actorCentroids;
    std::vector<std::string> divergent;
    // Equal-identity surfaces (the four wheels) pair greedily by least position error.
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
                return errorOf(draw, x) < errorOf(draw, y);
            });
            const auto actorIndex = *best;
            remaining.erase(best);
            const auto& b = list.surfaces[actorIndex];
            const auto before = stats.position;
            stats.position = 0;
            compareSurface(draw, a, list, b, stats, path + " " + std::get<0>(k));
            const auto staticError = stats.position;
            const auto error = staticError;
            staticDeviation = std::max(staticDeviation, staticError);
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
              << ",\"staticPathDeviation\":" << staticDeviation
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
    // OG-185: both paths leave out every triangle with a nonfinite vertex through the one shared
    // rule (cityAppendDrawnTriangles), so no drawn index on either side reaches a nonfinite
    // position, and both drop the same number of triangles (32 on the limo body, else none).
    require(stats.cityNonfinite == 0 && stats.actorNonfinite == 0, path + ": a drawn index reaches a nonfinite position");
    const auto sourceTriangles = [&] {
        size_t total = 0;
        for (const auto& registration : list.registrations)
            total += registration.node->mesh()->geometry().buffers.at(registration.buffer).indices.size() / 3;
        return total;
    }();
    const auto actorDropped = sourceTriangles - list.indices.size() / 3;
    const auto cityDropped = sourceTriangles - draw.indices.size() / 3;
    std::cout << "dropped {\"path\":" << std::quoted(path) << ",\"city\":" << cityDropped << ",\"actor\":" << actorDropped << "}\n";
    require(cityDropped == actorDropped && actorDropped == (path == "./car_limo.bdae" ? 32u : 0u),
            path + ": nonfinite triangles dropped equally on both paths");
    // Positions: the city path composes its node transforms with retailSceneRelative and skins
    // through retailSkinVertexRange; the actor path uses the cached absolute matrices and the
    // deformation pipeline. Every surface, the limo's wheel_front_right included, is equal.
    require(divergent.empty(), path + ": city surface differs from the actor path");
    require(staticDeviation < 0.01, path + ": city path static deviation");
    require(layerDifferences == 0, path + ": transparent-sort layers agree after the shadow owner's write");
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
    require(!vehicles.empty(), "retail vehicle models");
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

int main(int argc, char** argv) {
    try {
        contracts();
        actorRegistrationOracle();
        if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
        std::cout << "RetailActorScene draw-list checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
