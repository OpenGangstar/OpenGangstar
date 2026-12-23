// OG-185: city_view's actor draw inputs (node transforms, skinned streams, zero-weight skin
// triangles) against the canonical RetailActorScene + RetailActorDeformationPipeline path.
// Synthetic contracts always run; --assets <dir> compares both Player models and every vehicle
// model of the metatype records.
#include "city_view.h"
#include "filesystem.h"
#include "retail_actor_deformation.h"
#include "retail_actor_resource.h"
#include "retail_scene.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

namespace {
using Vec3 = std::array<float, 3>;

void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

bool finite(const Vec3& v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

double distance(const Vec3& a, const Vec3& b)
{
    double sum = 0;
    for (size_t i = 0; i < 3; ++i) sum += (double(a[i]) - b[i]) * (double(a[i]) - b[i]);
    return std::sqrt(sum);
}

Vec3 point(const RetailSceneMatrix& m, const Vec3& v)
{
    Vec3 result{};
    for (size_t row = 0; row < 3; ++row)
        result[row] = ((m[row] * v[0] + m[4 + row] * v[1]) + m[8 + row] * v[2]) + m[12 + row];
    return result;
}

// The pre-OG-185 city_view node formula (Hamilton sense for non-skeleton nodes), kept here only
// to report which derived positions the fix moves.
struct Legacy { std::array<Vec3, 4> m; };
Legacy legacyNode(const CityNode& node)
{
    const Vec3 axis{node.rotation[0], node.rotation[1], node.rotation[2]};
    const float w = node.rotation[3];
    const float magnitude = axis[0]*axis[0] + axis[1]*axis[1] + axis[2]*axis[2] + w*w;
    const auto cross = [](const Vec3& a, const Vec3& b) -> Vec3 {
        return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
    };
    Legacy result{};
    for (size_t i = 0; i < 3; ++i) {
        Vec3 basis{};
        basis[i] = node.scale[i];
        const auto c = cross(axis, basis);
        const auto cc = cross(axis, c);
        for (size_t k = 0; k < 3; ++k) result.m[i][k] = basis[k] + (c[k] * w + cc[k]) * (2 / magnitude);
    }
    result.m[3] = node.translation;
    return result;
}
Vec3 legacyPoint(const Legacy& t, const Vec3& v)
{
    Vec3 r{};
    for (size_t k = 0; k < 3; ++k) r[k] = t.m[0][k] * v[0] + t.m[1][k] * v[1] + t.m[2][k] * v[2] + t.m[3][k];
    return r;
}
Legacy legacyCompose(const Legacy& p, const Legacy& c)
{
    Legacy r{};
    for (size_t i = 0; i < 3; ++i)
        for (size_t k = 0; k < 3; ++k) r.m[i][k] = p.m[0][k] * c.m[i][0] + p.m[1][k] * c.m[i][1] + p.m[2][k] * c.m[i][2];
    r.m[3] = legacyPoint(p, c.m[3]);
    return r;
}
Legacy legacyAbsolute(const CityScene& scene, size_t index)
{
    auto result = legacyNode(scene.nodes.at(index));
    for (auto parent = scene.nodes[index].parent; parent >= 0; parent = scene.nodes.at(parent).parent)
        result = legacyCompose(legacyNode(scene.nodes.at(parent)), result);
    return result;
}

CityParticleFrame cityFrame(const CityScene& scene, size_t node)
{
    const CityAnimationClip rest{};
    return cityParticleFrame(scene, node, rest, 0, CityParticleFrame{});
}

CityNode sceneNode(const char* name, int32_t parent)
{
    CityNode node{};
    node.name = name;
    node.parent = parent;
    node.rotation = {0, 0, 0, 1};
    node.scale = {1, 1, 1};
    return node;
}

// ---- synthetic contracts ----

void transformSense()
{
    CityScene scene;
    auto root = sceneNode("root-node", -1);
    // A +90 degree authored quaternion about Z, as the dummy_door_* nodes carry.
    root.rotation = {0, 0, 0.70710678f, 0.70710678f};
    root.translation = {10, 20, 30};
    auto child = sceneNode("child-node", 0);
    child.translation = {1, 0, 0};
    scene.nodes = {root, child};
    const auto frame = cityFrame(scene, 1);
    const auto expected = retailSceneMultiply(retailSceneRelative(scene.nodes[0]), retailSceneRelative(scene.nodes[1]));
    require(distance(frame.origin, {expected[12], expected[13], expected[14]}) < 1e-5,
            "city node chain differs from retailSceneRelative");
    // Irrlicht sense: the child's +X offset lands on -Y of the parent (Hamilton would give +Y).
    require(distance(frame.origin, {10, 19, 30}) < 1e-5, "city node rotation is not the original sense");
    for (size_t axis = 0; axis < 3; ++axis)
        require(distance(frame.axes[axis], {expected[axis * 4], expected[axis * 4 + 1], expected[axis * 4 + 2]}) < 1e-6,
                "city node axes differ from retailSceneRelative");
    std::cout << "node transform sense matches retailSceneRelative\n";
}

void zeroWeightTriangles()
{
    CityActor actor{};
    actor.name = "fixture";
    actor.scale = {1, 1, 1};
    auto& model = actor.model;
    model.path = "fixture.bdae";
    CityMesh mesh;
    mesh.name = "skin-mesh";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {2, 2, 0}};
    mesh.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    mesh.texCoords = {{0, 0}, {1, 0}, {0, 1}, {1, 1}, {0.5f, 0.5f}};
    // Triangle 0 uses only weighted vertices; triangles 1 and 2 use vertex 4, whose weights total zero.
    mesh.buffers.push_back({"", {0, 1, 2, 1, 3, 4, 4, 2, 3}});
    model.meshes.push_back(mesh);
    auto bone = sceneNode("Bip01-node", -1);
    bone.translation = {0, 0, 5};
    auto body = sceneNode("body-node", -1);
    body.geometry.push_back({{}, "skin-mesh", {}});
    model.nodes = {bone, body};
    CitySkin skin;
    skin.meshName = "skin-mesh";
    skin.bindShape = retailSceneIdentity;
    CitySkinJoint joint{};
    joint.node = 0;
    joint.inverseBind = retailSceneIdentity;
    skin.joints = {joint};
    skin.vertices = {{{0, 1.f}}, {{0, 1.f}}, {{0, 1.f}}, {{0, 0.5f}}, {{0, 0.f}}};
    actor.skins = {skin};
    const CityAssets city{};
    const auto draw = prepareCityActorModel(city, actor, false);
    require(draw.surfaces.size() == 1 && draw.surfaces[0].indexCount == 3, "zero-weight triangles were drawn");
    require(draw.indices == std::vector<uint32_t>{0, 1, 2}, "the weighted triangle changed");
    require(!finite(draw.vertices[4].position), "the zero-weight vertex is not the original nonfinite result");
    // The skinned stream (bone at z=5), not the static node transform.
    require(distance(draw.vertices[1].position, {1, 0, 5}) < 1e-6, "skin mesh not drawn skinned");
    // A total of 0.5 divides by the total, as CColladaSkinnedMesh::skin does.
    require(distance(draw.vertices[3].position, {1, 1, 5}) < 1e-6, "skin weight total not divided");
    require(draw.skins.size() == 1 && draw.skins[0].firstVertex == 0, "skin range");
    std::cout << "zero-weight skin triangles left out of the index stream\n";
}

// ---- --assets ----

struct Canonical {
    std::vector<Vec3> positions, normals;
    std::vector<bool> covered;
};

// Canonical per-vertex streams of one RetailActorScene mesh node: an ordinary node is its
// resource's current stream under the node absolute (CColladaMeshSceneNode::render); a skin node
// is the deformation pipeline's software-skinned stream (CSkinnedMeshSceneNode::render, WORLD = I).
Canonical canonicalStreams(RetailActorSceneNode& node, RetailActorDeformationPipeline& pipeline)
{
    auto& mesh = *node.mesh();
    const auto& geometry = mesh.geometry();
    Canonical result;
    result.positions.resize(geometry.positions.size());
    result.normals.resize(geometry.positions.size());
    result.covered.resize(geometry.positions.size());
    if (mesh.skin()) {
        auto& process = pipeline.process(mesh);
        for (size_t buffer = 0; buffer < process.bufferCount(); ++buffer) {
            const auto prepared = process.prepare(0, buffer);
            require(prepared == 4 || prepared == 16, "unexpected skin registration result");
            uint32_t flags = 0;
            require(process.skinningEnabled(), "canonical skin disabled");
            if (!process.processBuffersPresent()) flags = process.prepare(1, buffer);
            const auto view = process.view(buffer);
            const auto streams = view.streams();
            for (size_t i = view.firstVertex(); i < view.endVertex(); ++i) {
                result.positions[i] = streams.currentPositions.at(i);
                if (!streams.currentNormals.empty()) result.normals[i] = streams.currentNormals.at(i);
                result.covered[i] = true;
            }
            if (flags & 4) process.release(buffer);
        }
        return result;
    }
    const auto& streams = mesh.loadedSourceStreams();
    const auto& positions = streams ? streams->positions : geometry.positions;
    const auto& absolute = node.absolute();
    for (size_t i = 0; i < positions.size(); ++i) {
        result.positions[i] = point(absolute, positions[i]);
        result.covered[i] = true;
    }
    return result;
}

struct Totals { size_t models = 0, vertices = 0, nonfinite = 0, droppedTriangles = 0; double worst = 0; };

void compareModel(ResourceFileSystem& files, const std::string& path, bool vehicle, Totals& totals)
{
    CityActor actor{};
    actor.name = path;
    actor.scale = {1, 1, 1};
    actor.model = loadCityScene(files, path);
    actor.skins = loadCityActorSkins(actor.model);
    const CityAssets city{};
    const auto draw = prepareCityActorModel(city, actor, vehicle);

    auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(files, path));
    auto pipeline = RetailActorDeformationPipeline::create(
        scene, vehicle ? RetailColladaFactory::carFactory : RetailColladaFactory::defaultFactory);
    std::map<size_t, std::vector<RetailActorSceneNode*>> meshChildren; // authored node -> mesh nodes
    for (const auto& node : scene->nodes())
        if (node->mesh() && node->parent() && node->parent()->sourceIndex())
            meshChildren[*node->parent()->sourceIndex()].push_back(node.get());

    // city_view appends each authored node's geometry, in order, as one vertex block.
    const auto& model = actor.model;
    size_t cursor = 0, nonfinite = 0, skinBlocks = 0;
    double worst = 0;
    std::set<const RetailActorSceneNode*> used;
    std::string worstNode;
    for (size_t index = 0; index < model.nodes.size(); ++index) {
        for (const auto& ref : model.nodes[index].geometry) {
            require(ref.sourcePath.empty(), path + ": external actor geometry");
            const auto mesh = std::find_if(model.meshes.begin(), model.meshes.end(),
                [&](const CityMesh& m) { return m.name == ref.meshName; });
            require(mesh != model.meshes.end(), path + ": mesh " + ref.meshName);
            auto& children = meshChildren[index];
            const auto found = std::find_if(children.begin(), children.end(), [&](RetailActorSceneNode* n) {
                return !used.count(n) && n->mesh()->geometry().name == ref.meshName;
            });
            require(found != children.end(), path + ": canonical node for " + ref.meshName);
            used.insert(*found);
            const bool skin = (*found)->mesh()->skin() != nullptr;
            skinBlocks += skin;
            const auto canonical = canonicalStreams(**found, *pipeline);
            for (size_t i = 0; i < mesh->positions.size(); ++i) {
                if (!canonical.covered[i]) continue;
                const auto& p = draw.vertices.at(cursor + i).position;
                const auto& q = canonical.positions[i];
                require(finite(p) == finite(q), path + ": nonfinite mismatch at " + (*found)->uid() + " " + std::to_string(i));
                if (!finite(q)) { ++nonfinite; continue; }
                const auto error = distance(p, q);
                if (error > worst) { worst = error; worstNode = (*found)->uid(); }
                if (skin && !canonical.normals.empty() && !mesh->normals.empty())
                    require(distance(draw.vertices[cursor + i].normal, canonical.normals[i]) < 1e-3,
                            path + ": skinned normal at " + (*found)->uid());
            }
            cursor += mesh->positions.size();
        }
    }
    require(cursor == draw.vertices.size(), path + ": city vertex blocks");
    // No drawn index reaches a nonfinite vertex; count the triangles left out.
    size_t sourceTriangles = 0;
    for (const auto& node : model.nodes)
        for (const auto& ref : node.geometry)
            for (const auto& mesh : model.meshes)
                if (mesh.name == ref.meshName) {
                    for (const auto& buffer : mesh.buffers) sourceTriangles += buffer.indices.size() / 3;
                    break;
                }
    for (const auto index : draw.indices)
        require(finite(draw.vertices.at(index).position), path + ": a drawn triangle uses a nonfinite vertex");
    const auto dropped = sourceTriangles - draw.indices.size() / 3;
    require(worst < 0.01, path + ": city position differs from canonical by " + std::to_string(worst) + " at " + worstNode);
    if (path == "./car_limo.bdae") require(nonfinite == 96 && dropped == 32, path + ": the 96 zero-weight body vertices");
    else require(nonfinite == 0 && dropped == 0, path + ": unexpected nonfinite skin output");

    if (vehicle) {
        // poseCityVehicle (the per-frame vehicle path) at the actor's own rest placement and no
        // damage keeps the same skinned streams: the body morph range is re-skinned, not
        // replaced by its unskinned node transform.
        size_t skinnedMorphs = 0;
        for (const auto& range : draw.vehicleMorphs) skinnedMorphs += range.skin.has_value();
        require(skinnedMorphs == 1, path + ": the body morph is its skin's source");
        CityVehiclePose rest{};
        rest.position = actor.position;
        rest.yaw = authoredPoseYaw(actor.rotationDegrees[2]);
        std::vector<CityVertex> posed(draw.vertices.size());
        poseCityVehicle(actor, rest, draw.vertices, draw.wheels, draw.vehicleMorphs, posed.data());
        for (size_t i = 0; i < posed.size(); ++i) {
            const auto& p = posed[i].position;
            const auto& q = draw.vertices[i].position;
            require(finite(p) == finite(q) && (!finite(q) || distance(p, q) < 1e-3),
                    path + ": poseCityVehicle rest stream differs at " + std::to_string(i));
        }
        // Full damage deforms the skinned body through the same skin and stays finite where the
        // rest stream is finite.
        rest.rearDeformation = rest.frontDeformation = 1;
        poseCityVehicle(actor, rest, draw.vertices, draw.wheels, draw.vehicleMorphs, posed.data());
        for (size_t i = 0; i < posed.size(); ++i)
            require(finite(posed[i].position) == finite(draw.vertices[i].position), path + ": damaged body nonfinite pattern");
    }

    // Derived positions: wheel pivots, door dummies, lights and smoke, against the canonical node
    // absolutes, with the pre-OG-185 values for the report.
    std::cout << "model {\"path\":" << std::quoted(path) << ",\"vertices\":" << draw.vertices.size()
              << ",\"skinBlocks\":" << skinBlocks << std::setprecision(9) << ",\"maxPositionError\":" << worst
              << ",\"nonfiniteVertices\":" << nonfinite << ",\"droppedTriangles\":" << dropped << "}\n";
    for (size_t index = 0; index < model.nodes.size(); ++index) {
        const auto& name = model.nodes[index].name;
        const bool derived = name.compare(0, 6, "dummy_") == 0 || name.compare(0, 6, "wheel_") == 0;
        if (!vehicle || !derived) continue;
        const auto current = cityFrame(model, index);
        const RetailActorSceneNode* canonicalNode = nullptr;
        for (const auto& node : scene->nodes())
            if (node->sourceIndex() == index) canonicalNode = node.get();
        require(canonicalNode, path + ": canonical node " + name);
        const auto& a = canonicalNode->absolute();
        double axisError = 0;
        for (size_t axis = 0; axis < 3; ++axis)
            axisError = std::max(axisError, distance(current.axes[axis], {a[axis * 4], a[axis * 4 + 1], a[axis * 4 + 2]}));
        const auto originError = distance(current.origin, {a[12], a[13], a[14]});
        require(originError < 0.01 && axisError < 1e-4, path + ": derived frame " + name);
        const auto legacy = legacyAbsolute(model, index);
        double legacyAxis = 0;
        for (size_t axis = 0; axis < 3; ++axis) legacyAxis = std::max(legacyAxis, distance(legacy.m[axis], current.axes[axis]));
        const auto legacyOrigin = distance(legacy.m[3], current.origin);
        if (legacyOrigin > 1e-3 || legacyAxis > 1e-4)
            std::cout << "derived {\"model\":" << std::quoted(path) << ",\"node\":" << std::quoted(name)
                      << ",\"originMoved\":" << legacyOrigin << ",\"axisMoved\":" << legacyAxis
                      << ",\"origin\":[" << current.origin[0] << ',' << current.origin[1] << ',' << current.origin[2]
                      << "],\"legacyOrigin\":[" << legacy.m[3][0] << ',' << legacy.m[3][1] << ',' << legacy.m[3][2] << "]}\n";
    }
    for (const auto& wheel : draw.wheels) {
        // The wheel pivot is its node absolute translation (or its parent's for a "...1" child).
        bool matched = false;
        for (const auto& node : scene->nodes())
            if (node->sourceIndex() && distance(wheel.pivot, {node->absolute()[12], node->absolute()[13], node->absolute()[14]}) < 0.01)
                matched = true;
        require(matched, path + ": wheel pivot is no canonical node origin");
    }
    ++totals.models;
    totals.vertices += draw.vertices.size();
    totals.nonfinite += nonfinite;
    totals.droppedTriangles += dropped;
    totals.worst = std::max(totals.worst, worst);
}

void actualAssets(const std::filesystem::path& directory)
{
    ResourceFileSystem files(directory);
    Totals totals;
    compareModel(files, "./char_pthug.bdae", false, totals);
    compareModel(files, "./char_pthug_jail.bdae", false, totals);
    std::set<std::string> vehicles;
    for (const auto& vehicle : loadCityVehicleMetatypes(files)) vehicles.insert(vehicle.model);
    require(vehicles.size() == 21, "vehicle model count");
    for (const auto& model : vehicles) compareModel(files, model, true, totals);
    require(totals.nonfinite == 96, "zero-weight vertex total");
    std::cout << "compared " << totals.models << " models (2 Player, " << vehicles.size() << " vehicle), "
              << totals.vertices << " vertices, max position error " << totals.worst << " cm, "
              << totals.nonfinite << " nonfinite vertices, " << totals.droppedTriangles << " triangles left out\n";
}
// Diagnostic (not a ctest): every other scene that city_view's nodeTransform places, with the
// nodes whose absolute transform the rotation-sense fix moves.
void auditScene(const std::string& label, const CityScene& scene)
{
    size_t moved = 0, movedGeometry = 0;
    double origin = 0, axes = 0;
    for (size_t index = 0; index < scene.nodes.size(); ++index) {
        const auto current = cityFrame(scene, index);
        const auto legacy = legacyAbsolute(scene, index);
        double axis = 0;
        for (size_t a = 0; a < 3; ++a) axis = std::max(axis, distance(legacy.m[a], current.axes[a]));
        const auto o = distance(legacy.m[3], current.origin);
        if (o <= 1e-3 && axis <= 1e-4) continue;
        ++moved;
        movedGeometry += !scene.nodes[index].geometry.empty();
        origin = std::max(origin, o);
        axes = std::max(axes, axis);
    }
    std::cout << "audit {\"scene\":" << std::quoted(label) << ",\"nodes\":" << scene.nodes.size() << ",\"moved\":" << moved
              << ",\"movedWithGeometry\":" << movedGeometry << ",\"maxOriginMoved\":" << origin << ",\"maxAxisMoved\":" << axes << "}\n";
}

void audit(const std::filesystem::path& directory)
{
    ResourceFileSystem files(directory);
    const auto city = loadCityAssets(files);
    for (size_t i = 0; i < city.districts.size(); ++i) auditScene("district " + std::to_string(i), city.districts[i].scene);
    for (const auto& [path, scene] : city.geometryLibraries) auditScene("library " + path, scene);
    CityAnimationLibraries libraries(files);
    const auto opening = loadCityOpening(files, city, RetailLanguage::english, libraries);
    auditScene("heightMap", opening.heightMap);
    for (const auto& actor : opening.actors) auditScene("actor " + actor.name, actor.model);
    if (opening.checkpoint) auditScene("checkpoint", opening.checkpoint->model);
}
} // namespace

int main(int argc, char** argv)
{
    try {
        transformSense();
        zeroWeightTriangles();
        if (argc == 3 && std::string(argv[1]) == "--audit") { audit(argv[2]); return 0; }
        if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
        std::cout << "city_view actor inputs match the canonical path.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
