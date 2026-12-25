#include "bres_scene.h"
#include "asset_reader.h"
#include "bres_reader.h"
#include "bres_texture.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <set>
#include <utility>

namespace {
void readNodes(const BresReader& bres, CityScene& scene, uint32_t count, uint32_t table,
               int32_t parent, unsigned depth, const std::map<std::string, std::string>& controllers,
               const std::set<std::string>& splines)
{
    constexpr uint32_t nodeSize = 80;
    constexpr size_t maxNodes = 65536;
    if (depth > 64 || count > maxNodes - scene.nodes.size()) bres.fail();
    bres.checkSpan(table, count, nodeSize);
    for (uint32_t i = 0; i < count; ++i) {
        const auto node = table + i * nodeSize;
        CityNode result{};
        result.name = bres.string(bres.word(node));
        if (!controllers.empty()) {
            if (const auto joint = bres.word(node + 8)) result.jointName = bres.string(joint);
        }
        result.parent = parent;
        result.factorySelector = bres.word(node + 76);
        if (const auto display = bres.word(node + 4)) result.displayName = bres.string(display);
        // SNode points to a user-property record whose first field is the text pointer.
        if (const auto properties = bres.word(node + 72)) {
            if (const auto text = bres.word(properties)) result.userProperties = bres.string(text);
        }
        for (uint32_t j = 0; j < 3; ++j) {
            result.translation[j] = bres.scalar(node + 12 + j * 4);
            result.scale[j] = bres.scalar(node + 40 + j * 4);
        }
        for (uint32_t j = 0; j < 4; ++j)
            result.rotation[j] = bres.scalar(node + 24 + j * 4);

        const auto instanceCount = bres.word(node + 64);
        const auto instances = bres.word(node + 68);
        bres.checkSpan(instances, instanceCount, 8);
        for (uint32_t j = 0; j < instanceCount; ++j) {
            const auto instance = instances + j * 8;
            const auto kind = bres.word(instance);
            result.instances.push_back(CityNodeInstance{kind, std::nullopt, {}, {}, false});
            auto& authoredInstance = result.instances.back();
            if (kind == 4) { // Original constructNode resolves SInstanceLight's fragment locally.
                const auto reference = bres.word(instance + 4);
                bres.checkSpan(reference, 1, 8);
                if (const auto path = bres.word(reference)) authoredInstance.sourcePath = bres.string(path);
                authoredInstance.target = readFragment(bres, bres.word(reference + 4));
            }
            if (kind == 9) { // SInstanceEmitter
                const auto reference = bres.word(instance + 4);
                bres.checkSpan(reference, 1, 0x20);
                result.particleEmitters.push_back(readFragment(bres, bres.word(reference + 4)));
                // OG-231: the record fields constructEmitter 0x29634d and the CParticleSystemSceneNode
                // ctor read; the URLs stay raw (the original passes url + 1).
                if (const auto url = bres.word(reference + 4)) authoredInstance.target = bres.string(url);
                const auto materialCount = bres.word(reference + 0xc);
                const auto materialTable = bres.word(reference + 0x10);
                bres.checkSpan(materialTable, materialCount, 20);
                for (uint32_t k = 0; k < materialCount; ++k) {
                    const auto material = materialTable + k * 20;
                    const auto source = bres.word(material);
                    const auto url = bres.word(material + 4);
                    authoredInstance.materials.push_back({source ? bres.string(source) : std::string{},
                        url ? readFragment(bres, url) : std::string{}, bres.word(material + 8)});
                }
                authoredInstance.renderingLayer = static_cast<int32_t>(bres.word(reference + 0x14));
                const auto forceCount = bres.word(reference + 0x18);
                const auto forceTable = bres.word(reference + 0x1c);
                bres.checkSpan(forceTable, forceCount, 4);
                for (uint32_t k = 0; k < forceCount; ++k)
                    authoredInstance.forceUrls.push_back(bres.string(bres.word(forceTable + k * 4)));
                continue;
            }
            if (kind == 10) { // SInstanceForce (OG-231): constructForce 0x296445 reads only +4.
                const auto reference = bres.word(instance + 4);
                bres.checkSpan(reference, 1, 8);
                if (const auto url = bres.word(reference + 4)) authoredInstance.target = bres.string(url);
                continue;
            }
            if (kind != 3 && (kind != 2 || controllers.empty())) continue;
            const auto reference = bres.word(instance + 4);
            bres.checkSpan(reference, 1, 20);
            CityGeometryRef geometry;
            if (const auto library = bres.word(reference)) geometry.sourcePath = bres.string(library);
            geometry.meshName = readFragment(bres, bres.word(reference + 4));
            authoredInstance.sourcePath = geometry.sourcePath;
            authoredInstance.target = geometry.meshName;
            if (kind == 3 && geometry.sourcePath.empty() && splines.count(geometry.meshName)) {
                authoredInstance.localSpline = true;
                continue;
            }
            if (kind == 2) {  // SInstanceController
                // Follow skin and morph sources to the bind-pose mesh.
                size_t remaining = controllers.size();
                auto source = controllers.find(geometry.meshName);
                while (source != controllers.end()) {
                    if (!remaining--) bres.fail();
                    geometry.meshName = source->second;
                    source = controllers.find(geometry.meshName);
                }
            }
            const auto materialCount = bres.word(reference + 12);
            const auto materialTable = bres.word(reference + 16);
            bres.checkSpan(materialTable, materialCount, 20);
            for (uint32_t k = 0; k < materialCount; ++k) {
                const auto material = materialTable + k * 20;
                const auto source = bres.word(material);
                const auto url = bres.word(material + 4);
                geometry.materials.push_back({source ? bres.string(source) : std::string{},
                    url ? readFragment(bres, url) : std::string{}, bres.word(material + 8)});
            }
            if (geometry.sourcePath.empty() &&
                std::none_of(scene.meshes.begin(), scene.meshes.end(), [&](const CityMesh& mesh) {
                    return mesh.name == geometry.meshName;
                }))
                bres.fail();
            authoredInstance.geometry = result.geometry.size();
            result.geometry.push_back(std::move(geometry));
        }
        if (scene.nodes.size() == maxNodes) bres.fail();
        const auto index = static_cast<int32_t>(scene.nodes.size());
        scene.nodes.push_back(std::move(result));
        const auto children = bres.word(node + 56);
        if (children) readNodes(bres, scene, children, bres.word(node + 60), index, depth + 1, controllers, splines);
    }
}

void readMorphController(const BresReader& bres, CityScene& scene, uint32_t data,
                         const std::string& name, const std::string& source)
{
    bres.checkSpan(data, 1, 32);
    const auto count = bres.word(data + 8);
    const auto names = bres.word(data + 12);
    const auto indices = bres.word(data + 20);
    const auto weights = bres.word(data + 28);
    if (count != bres.word(data + 16) || count != bres.word(data + 24)) bres.fail();
    bres.checkSpan(names, count, 4);
    bres.checkSpan(indices, count, 4);
    bres.checkSpan(weights, count, 4);
    const auto geometryCount = bres.word(scene.rootOffset + 76);
    const auto geometryTable = bres.word(scene.rootOffset + 80);
    CityMorphController morph{name, source, bres.word(data + 4), {}};
    for (uint32_t i = 0; i < count; ++i) {
        const auto index = bres.word(indices + i * 4);
        if (index >= geometryCount) bres.fail();
        const auto geometry = geometryTable + index * 16;
        const auto targetName = bres.string(bres.word(names + i * 4));
        if (bres.word(geometry + 8) != 0 || bres.string(bres.word(geometry)) != targetName) bres.fail();
        const auto mesh = std::find_if(scene.meshes.begin(), scene.meshes.end(),
            [&](const CityMesh& candidate) { return candidate.name == targetName; });
        if (mesh == scene.meshes.end()) bres.fail();
        morph.targets.push_back({static_cast<size_t>(mesh - scene.meshes.begin()), bres.scalar(weights + i * 4)});
    }
    scene.morphControllers.push_back(std::move(morph));
}

void readVisualScenes(const BresReader& bres, CityScene& scene, bool includeControllers,
                      const std::set<std::string>& splines)
{
    const auto root = scene.rootOffset;
    bres.checkSpan(root, 1, 124);
    std::map<std::string, std::string> controllers;
    if (includeControllers) {
        const auto count = bres.word(root + 84);
        const auto table = bres.word(root + 88);
        bres.checkSpan(table, count, 12);
        for (uint32_t i = 0; i < count; ++i) {
            const auto record = table + i * 12;
            const auto type = bres.word(record);
            if (type > 1) bres.fail();
            const auto name = bres.string(bres.word(record + 4));
            const auto data = bres.word(record + 8);
            const auto source = readFragment(bres, bres.word(data));
            controllers.emplace(name, source);
            if (type == 1) readMorphController(bres, scene, data, name, source);
        }
    }
    const auto sceneCount = bres.word(root + 108);
    const auto sceneTable = bres.word(root + 112);
    const auto instanceCount = bres.word(root + 116);
    const auto instanceTable = bres.word(root + 120);
    bres.checkSpan(sceneTable, sceneCount, 16);
    bres.checkSpan(instanceTable, instanceCount, 8);
    for (uint32_t j = 0; j < sceneCount; ++j)
        scene.visualSceneLibrary.push_back(bres.string(bres.word(sceneTable + j * 16)));
    for (uint32_t i = 0; i < instanceCount; ++i) {
        const auto instance = instanceTable + i * 8;
        if (bres.word(instance) != 6) continue;  // SInstanceVisualScene
        const auto reference = bres.word(instance + 4);
        bres.checkSpan(reference, 1, 8);
        const auto name = readFragment(bres, bres.word(reference + 4));
        uint32_t j = 0;
        for (; j < sceneCount; ++j) {
            const auto record = sceneTable + j * 16;
            if (bres.string(bres.word(record)) != name) continue;
            const auto firstNode = scene.nodes.size();
            readNodes(bres, scene, bres.word(record + 8), bres.word(record + 12), -1, 0, controllers, splines);
            const auto display = bres.word(record + 4);
            scene.visualScenes.push_back({name, display ? bres.string(display) : std::string{},
                                          firstNode, scene.nodes.size() - firstNode});
            break;
        }
        if (j == sceneCount) bres.fail();
    }
}
} // namespace

CityScene loadBres(FileSystemBase& assets, const std::string& path)
{
    CityScene scene{path, readAsset(assets, path, 64 * 1024 * 1024)};
    const auto& bytes = scene.bytes;
    const BresReader bres(scene);
    if (bytes.size() < 32 || std::memcmp(bytes.data(), "BRES", 4) != 0)
        bres.fail();
    if (bres.word(4) != 0xfffe || bres.word(8) != 32 || bres.word(12) != bytes.size()) bres.fail();
    const auto relocationCount = bres.word(16);
    const auto relocationOffset = bres.word(20);
    const auto dataOffset = bres.word(24);
    scene.rootOffset = bres.word(28);
    if (relocationOffset != 32 || relocationCount > (bytes.size() - relocationOffset) / 4 ||
        dataOffset != relocationOffset + relocationCount * 4 ||
        scene.rootOffset < dataOffset || scene.rootOffset >= bytes.size())
        bres.fail();
    for (uint32_t i = 0; i < relocationCount; ++i) {
        const auto field = bres.word(relocationOffset + i * 4);
        if ((field < dataOffset && field != 20 && field != 24 && field != 28) ||
            bres.word(field) >= bytes.size())
            bres.fail();
    }
    return scene;
}

CityScene loadScene(FileSystemBase& assets, const std::string& path, bool includeNodes, bool includeControllers)
{
    if (path.empty()) return {};
    auto scene = loadBres(assets, path);
    const BresReader bres(scene);
    // SCollada stores an irr::res::vector<SGeometry> at offset 76.
    bres.checkSpan(scene.rootOffset, 1, 84);
    const auto geometryCount = bres.word(scene.rootOffset + 76);
    const auto geometryTable = bres.word(scene.rootOffset + 80);
    bres.checkSpan(geometryTable, geometryCount, 16);
    scene.meshes.reserve(geometryCount);
    std::set<std::string> splines;
    for (uint32_t i = 0; i < geometryCount; ++i) {
        const auto geometry = geometryTable + i * 16;
        const auto type = bres.word(geometry + 8);
        if (type == 0) scene.meshes.push_back(readMesh(bres, geometry));
        else if (type == 1) splines.insert(bres.string(bres.word(geometry)));
        else bres.fail();
    }
    scene.hasSceneAnimations = bres.word(scene.rootOffset + 16) != 0;
    const auto lightCount = bres.word(scene.rootOffset + 44), lights = bres.word(scene.rootOffset + 48);
    bres.checkSpan(lights, lightCount, 24);
    // OG-396: the SLight rows field by field (CityLight; collada::CLightSceneNode ctor 0x2a00f1's reads).
    for (uint32_t i = 0; i < lightCount; ++i) {
        const auto row = lights + i * 24;
        CityLight light;
        light.uid = bres.string(bres.word(row));
        light.name = bres.string(bres.word(row + 4));
        light.kind = static_cast<std::int32_t>(bres.word(row + 8));
        for (uint32_t k = 0; k < 4; ++k) light.colour[k] = bres.byte(row + 12 + k);
        light.intensityBits = bres.word(row + 16);
        if (const auto parameters = bres.word(row + 20)) {
            const uint32_t count = light.kind == 1 ? 3 : light.kind == 2 ? 5 : 0;
            bres.checkSpan(parameters, count, 4);
            std::vector<uint32_t> words;
            for (uint32_t k = 0; k < count; ++k) words.push_back(bres.word(parameters + k * 4));
            light.parameterBits = std::move(words);
        }
        scene.lights.push_back(std::move(light));
    }
    // OG-231: SCollada+100/104, the SForce table getForce 0x296405 searches (16-byte rows).
    bres.checkSpan(scene.rootOffset, 1, 108);
    const auto forceCount = bres.word(scene.rootOffset + 100), forces = bres.word(scene.rootOffset + 104);
    bres.checkSpan(forces, forceCount, 16);
    for (uint32_t i = 0; i < forceCount; ++i)
        scene.forces.push_back({bres.string(bres.word(forces + i * 16)), bres.word(forces + i * 16 + 8)});
    // OG-231: the SAnimation+0x18 channel getAnimation 0x2973a9 compares (prepareMaterial's lookups).
    const auto animationCount = bres.word(scene.rootOffset + 16), animations = bres.word(scene.rootOffset + 20);
    bres.checkSpan(animations, animationCount, 36);
    for (uint32_t i = 0; i < animationCount; ++i) {
        const auto channel = bres.word(animations + i * 36 + 24);
        if (!channel) { scene.animationChannels.push_back(std::nullopt); continue; }
        bres.checkSpan(channel, 1, 16);
        const auto target = bres.word(channel + 4);
        scene.animationChannels.push_back(CityScene::AnimationChannel{
            target ? bres.string(target) : std::string{}, bres.word(channel + 8),
            static_cast<uint8_t>(bres.word(channel + 12) & 0xff)});
    }
    readMaterials(bres, scene);
    readParticleEmitters(bres, scene);
    if (includeNodes) readVisualScenes(bres, scene, includeControllers, splines);
    registerCityImageOwners(assets, scene);
    return scene;
}

void validateBresContainer(FileSystemBase& assets, const std::string& path)
{
    loadBres(assets, path);
}

CityScene loadCityScene(FileSystemBase& assets, const std::string& path)
{
    return loadScene(assets, path, true, true);
}

std::optional<std::string_view> CityNode::property(std::string_view key) const
{
    const auto trim = [](std::string_view value) {
        constexpr std::string_view whitespace = " \t\r";
        const auto first = value.find_first_not_of(whitespace);
        if (first == std::string_view::npos) return std::string_view{};
        return value.substr(first, value.find_last_not_of(whitespace) - first + 1);
    };
    constexpr std::string_view whitespace = " \t\r";
    std::string_view remaining = userProperties;
    while (!remaining.empty()) {
        const auto end = remaining.find_first_of(";\n");
        auto entry = trim(remaining.substr(0, end));
        while (!entry.empty()) {
            const auto separator = entry.find('=');
            if (separator == std::string_view::npos) break;
            const auto name = trim(entry.substr(0, separator));
            const auto value = entry.substr(separator + 1);
            size_t next = value.size();
            const auto nextSeparator = value.find('=');
            if (nextSeparator != std::string_view::npos) {
                const auto nameEnd = value.find_last_not_of(whitespace, nextSeparator - 1);
                if (nextSeparator > 0 && nameEnd != std::string_view::npos) {
                    const auto gap = value.find_last_of(whitespace, nameEnd);
                    if (gap != std::string_view::npos && !trim(value.substr(0, gap)).empty()) next = gap;
                }
            }
            if (name == key) return trim(value.substr(0, next));
            entry = trim(value.substr(next));
        }
        if (end == std::string_view::npos) break;
        remaining.remove_prefix(end + 1);
    }
    return std::nullopt;
}

CityLodGroup readCityLodGroup(const CityScene& scene)
{
    const auto squaredDistance = [](std::string_view text) -> std::optional<float> {
        int meters = 0;
        const auto result = std::from_chars(text.data(), text.data() + text.size(), meters);
        if (result.ec != std::errc{} || meters < 0) return std::nullopt;
        const auto distance = static_cast<float>(meters) * 100;
        return distance * distance;
    };
    CityLodGroup group;
    for (size_t i = 0; i < scene.nodes.size(); ++i) {
        const auto& node = scene.nodes[i];
        if (const auto lod = node.property("lod")) {
            if (const auto distance = squaredDistance(*lod)) group.levels.push_back({i, *distance});
        }
        if (const auto maximum = node.property("lodmax")) {
            if (const auto distance = squaredDistance(*maximum)) group.maximumSquared = *distance;
        }
    }
    std::stable_sort(group.levels.begin(), group.levels.end(), [](const auto& a, const auto& b) {
        return a.distanceSquared < b.distanceSquared;
    });
    return group;
}
