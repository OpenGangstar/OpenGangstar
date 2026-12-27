#include "game_assets.h"
#include "asset_reader.h"
#include "bres_reader.h"
#include "bres_texture.h"

#include "FileSystemBase.h"
#include "IFileStream.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {
std::vector<CitySpawnPoint> readSpawnPoints(const std::string& path, const std::vector<unsigned char>& bytes)
{
    CityDataReader map(path, bytes);
    const auto count = map.integer();
    std::vector<CitySpawnPoint> points;
    for (uint32_t i = 0; i < count; ++i) {
        auto record = map.record();
        if (record.integer() != 9) continue;
        CitySpawnPoint point{};
        readBasicObject(record, point);
        point.terrainBuffer = static_cast<uint16_t>(record.integer());
        const auto values = record.integer();
        constexpr size_t trailerSize = 8;
        if (record.remaining() < trailerSize || values > (record.remaining() - trailerSize) / 4)
            throw std::runtime_error("Invalid spawn point value count in " + path);
        point.values.reserve(values);
        for (uint32_t value = 0; value < values; ++value) point.values.push_back(record.signedInteger());
        point.objectType = record.signedInteger();
        point.terrainIndexOffset = static_cast<uint16_t>(record.integer());
        // SpawnPoint::Load clears both indices for an out-of-range buffer sentinel.
        if (point.terrainBuffer > 59999) point.terrainBuffer = point.terrainIndexOffset = 0;
        record.finish();
        points.push_back(std::move(point));
    }
    return points;
}

void bindSpawnGroups(FileSystemBase& assets, CityAssets& city)
{
    const std::string path = "metatypes.gmap";
    city.metatypes = loadCityMetatypeCatalog(assets);
    if (city.metatypes.records.empty()) throw std::runtime_error("Invalid retail spawn metatype count.");
    std::map<uint8_t, CitySpawnMetatype> definitions;
    for (size_t id = 0; id < city.metatypes.records.size(); ++id) {
        CityDataReader record(path, city.metatypes.records[id].encoded);
        const auto type = record.signedInteger();
        if (type == -1) continue;
        if (type == 3 || type == 5) {
            CitySpawnMetatype definition{};
            definition.objectType = type;
            readBasicObject(record, definition);
            definitions.emplace(static_cast<uint8_t>(id), std::move(definition));
        } else if (type == 4) {
            CitySpawnMetatype basic{};
            readBasicObject(record, basic);
            CityWeaponMetatype weapon{basic.name, record.signedInteger(), record.signedInteger(),
                record.signedInteger(), record.signedInteger(), record.signedInteger(), record.string()};
            const auto flags = record.remainingBytes();
            if (flags.size() != 14 || flags[0] > 1 || flags[1] > 1)
                throw std::runtime_error("Invalid retail weapon metatype flags.");
            weapon.doubleWeapon = flags[0] != 0;
            weapon.twoHanded = flags[1] != 0;
            record.skip(2);
            weapon.range = record.signedInteger();
            weapon.shootFrequency = record.signedInteger();
            weapon.weaponType = record.signedInteger();
            weapon.model = basic.model; // OG-422: Weapon::Load's sceneName
            weapon.object = basic;      // OG-431: LevelObject::Load's record
            weapon.object.objectType = 4;
            record.finish();
            // The catalogue loader bounds its indexed domain to256 entries.
            city.weaponMetatypes.emplace(static_cast<uint32_t>(id), std::move(weapon));
        }
    }
    const auto bindMetatype = [&](int32_t id, int32_t type) {
        if (id < 0 || id > UINT8_MAX) throw std::runtime_error("Invalid retail spawn metatype ID.");
        const auto key = static_cast<uint8_t>(id);
        const auto definition = definitions.find(key);
        if (definition == definitions.end() || definition->second.objectType != type || definition->second.model.empty())
            throw std::runtime_error("Missing retail spawn model definition for metatype " + std::to_string(id));
        city.spawnMetatypes.try_emplace(key, definition->second);
    };
    for (auto& district : city.districts) {
        for (auto& point : district.spawnPoints) {
            const auto metatype = city.metatypes.find(point.name);
            if (metatype < 0) throw std::runtime_error("Unknown retail spawn group: " + point.name);
            point.group = static_cast<uint8_t>(metatype);
            // SpawnPoint::Load initializes each group's table on its first occurrence.
            const auto [group, inserted] = city.spawnGroups.try_emplace(point.group, CitySpawnGroup{
                point.objectType, {}
            });
            if (!inserted) continue;
            if (point.values.empty() || point.values.size() > UINT8_MAX)
                throw std::runtime_error("Invalid metatype list for retail spawn group: " + point.name);
            for (const auto metatype : point.values) {
                if (metatype < 0 || static_cast<size_t>(metatype) >= city.metatypes.records.size() ||
                    city.metatypes.records[metatype].type == -1 || city.metatypes.records[metatype].name.empty())
                    throw std::runtime_error("Unknown metatype in retail spawn group: " + point.name);
                const auto entityType = point.objectType == 3 || point.objectType == 11 ? 3 : 5;
                bindMetatype(metatype, entityType);
                group->second.metatypes.push_back(static_cast<uint8_t>(metatype));
            }
        }
    }
    // SpawnPoint::spawn may substitute these IDs at a nonzero wanted level.
    bindMetatype(38, 3);
    bindMetatype(48, 5);
    bindMetatype(161, 5);
}
} // namespace

const CityScene& cityGeometryLibrary(const CityAssets& city, const CityScene& scene,
                                     const CityGeometryRef& instance)
{
    return instance.sourcePath.empty() ? scene : city.geometryLibraries.at(instance.sourcePath);
}

CityMaterial resolveCityMaterial(const CityAssets& city, const CityScene& scene,
                                  const CityScene& meshLibrary, const CityGeometryRef& instance,
                                  const CityMesh& mesh, size_t buffer)
{
    const auto* binding = buffer < instance.materials.size() ? &instance.materials[buffer] : nullptr;
    const auto& name = binding ? binding->name : mesh.buffers.at(buffer).material;
    const auto& materials = !binding ? meshLibrary.materials : binding->sourcePath.empty()
        ? scene.materials : city.geometryLibraries.at(binding->sourcePath).materials;
    const auto found = materials.find(name);
    return found == materials.end() ? CityMaterial{} : found->second;
}

CityAssets loadCityAssets(FileSystemBase& assets)
{
    // OG-582: the city's BRES loads join the texture load order in the original's order once decoded
    // (recordCityAssetsTextureLoads); OPENGANGSTAR_OG582_DECODE_ORDER_TEXTURE_LOADS=1 keeps the port's decode order.
    struct DeferTextureLoads {
        bool previous = cityTextureLoadsDeferred;
        DeferTextureLoads() { cityTextureLoadsDeferred = !cityOg582DecodeOrderTextureLoads(); }
        ~DeferTextureLoads() { cityTextureLoadsDeferred = previous; }
    } deferTextureLoads;
    const std::string listPath = "cityparts.array";
    const auto listBytes = readAsset(assets, listPath, 64 * 1024);
    CityDataReader list(listPath, listBytes);
    const auto count = list.integer();
    if (count == 0 || count > 128) throw std::runtime_error("Invalid city part count.");
    CityAssets city;
    city.districts.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        // Matches the field order in Structs::WorldDescriptor::Read.
        const auto path = list.string();
        const auto bytes = readAsset(assets, path, 64 * 1024);
        CityDataReader descriptor(path, bytes);
        CityDistrict district;
        district.flags = descriptor.integer();
        district.objectsPath = descriptor.string();
        const auto scene = descriptor.string();
        const auto lowDetailScene = descriptor.string();
        district.descriptorValue = descriptor.integer();
        district.additionalPath = descriptor.string();
        descriptor.finish();
        district.objects = readAsset(assets, district.objectsPath, 64 * 1024 * 1024);
        district.vehicles = readVehicleRecords(district.objectsPath, district.objects);
        district.spawnPoints = readSpawnPoints(district.objectsPath, district.objects);
        district.scene = loadScene(assets, scene);
        district.lowDetailScene = loadScene(assets, lowDetailScene);
        city.districts.push_back(std::move(district));
    }
    // The retail city index ends with two zero padding bytes.
    list.finish(2);
    if (std::any_of(city.districts.begin(), city.districts.end(),
                    [](const CityDistrict& district) { return !district.spawnPoints.empty(); }))
        bindSpawnGroups(assets, city);
    const auto getLibrary = [&](const std::string& path) -> const CityScene& {
        auto [library, inserted] = city.geometryLibraries.try_emplace(path);
        if (inserted) {
            auto& model = library->second;
            model = loadCityScene(assets, path);
            const auto lod = readCityLodGroup(model);
            if (lod.levels.size() > 1 && std::all_of(lod.levels.begin(), lod.levels.end(), [&](const auto& level) {
                const auto& node = model.nodes[level.node];
                return node.parent < 0 && !node.geometry.empty() &&
                    std::all_of(node.geometry.begin(), node.geometry.end(), [&](const auto& reference) {
                        if (!reference.sourcePath.empty()) return false;
                        const auto mesh = std::find_if(model.meshes.begin(), model.meshes.end(),
                            [&](const CityMesh& entry) { return entry.name == reference.meshName; });
                        if (mesh == model.meshes.end()) return false;
                        for (size_t i = 0; i < mesh->buffers.size(); ++i) {
                            if (i < reference.materials.size() && !reference.materials[i].sourcePath.empty())
                                return false;
                            const auto material = resolveCityMaterial(city, model, model, reference, *mesh, i);
                            if (material.texture.empty()) continue;
                            const std::unique_ptr<IFileStream> file(assets.openResource(material.texture.c_str()));
                            if (!file) return false;
                        }
                        return true;
                    });
            })) city.usableLodModels.insert(path);
        }
        return library->second;
    };
    for (const auto& district : city.districts) {
        for (const auto* scene : {&district.scene, &district.lowDetailScene}) {
            for (const auto& node : scene->nodes) {
                for (const auto& geometry : node.geometry) {
                    if (!geometry.sourcePath.empty()) {
                        const auto& meshes = getLibrary(geometry.sourcePath).meshes;
                        if (std::none_of(meshes.begin(), meshes.end(), [&](const CityMesh& mesh) {
                                return mesh.name == geometry.meshName;
                            }))
                            throw std::runtime_error("Missing mesh " + geometry.meshName + " in " + geometry.sourcePath);
                    }
                    for (const auto& material : geometry.materials)
                        if (!material.sourcePath.empty()) getLibrary(material.sourcePath);
                }
            }
        }
    }
    if (!cityOg582DecodeOrderTextureLoads())
        recordCityAssetsTextureLoads(city, [&](const std::string& name) {
            // CTextureManager::getTexture 0x2b8665 by name: no file or no image is NULL and adds nothing.
            const std::unique_ptr<IFileStream> file(assets.openResource(name.c_str()));
            if (!file) return false;
            try {
                (void)readTexture(*file, true);
                return true;
            } catch (const std::exception&) {
                return false;
            }
        });
    return city;
}

std::optional<std::array<float, 3>> findCityMissionTargetPosition(const CityAssets& city, const std::string& name)
{
    for (const auto& district : city.districts) {
        CityDataReader map(district.objectsPath, district.objects);
        const auto count = map.integer();
        size_t vehicleIndex = 0;
        for (uint32_t i = 0; i < count; ++i) {
            auto record = map.record();
            const auto type = record.integer();
            if (type == 3) {
                const auto& vehicle = district.vehicles.at(vehicleIndex++);
                if (vehicle.name == name) return vehicle.position;
                continue;
            }
            if ((type != 5 && type != 6 && type != 10) || record.string() != name) continue;
            record.skip(16); // Flags, list, attribute, and highlight.
            record.string(); // Scene name.
            record.string(); // Node name.
            record.skip(4); // Pool size.
            std::array<float, 3> position{};
            for (auto& axis : position) axis = record.signedInteger();
            return position;
        }
    }
    return std::nullopt;
}

std::vector<CityMissionDefinition> loadCityMissions(FileSystemBase& assets)
{
    const std::string path = "Missions.gmap";
    const auto bytes = readAsset(assets, path, 1024 * 1024);
    CityDataReader map(path, bytes);
    const auto count = map.integer();
    constexpr size_t minimumRecordSize = 40;
    if (!count || count > (bytes.size() - 4) / minimumRecordSize)
        throw std::runtime_error("Invalid retail mission count.");
    std::vector<CityMissionDefinition> missions;
    missions.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        auto entry = map.record();
        missions.push_back({entry.signedInteger(), entry.signedInteger(), entry.signedInteger(),
                            entry.string(), entry.signedInteger(), entry.signedInteger(),
                            entry.string(), entry.signedInteger(), entry.signedInteger()});
        entry.finish();
    }
    map.finish(2);
    return missions;
}

std::array<uint16_t, 2> cityTransformationTriangle(int32_t unknown72, int32_t unknown76)
{
    std::array<uint16_t, 2> ids{static_cast<uint16_t>(unknown72), static_cast<uint16_t>(unknown76)};
    if (ids[0] > 59999) ids = {0, 0};
    return ids;
}

std::vector<CityCinematicPlacement> loadCityRespawnTargets(const CityAssets& city)
{
    // LevelObject::GetMetatype 0x316a51 is GameObjectManager::GetMetatypeFromName 0x315a41 over metatypes.gmap.
    if (city.metatypes.records.empty())
        throw std::runtime_error("PlayerTest::Respawn's metatype-125 lookup needs the metatypes.gmap catalogue.");
    constexpr int32_t respawnMetatype = 125; // cmp 0x7d after LevelObject::GetMetatype (0x304ad8)
    std::vector<CityCinematicPlacement> targets;
    for (const auto& district : city.districts) {
        CityDataReader map(district.objectsPath, district.objects);
        const auto count = map.integer();
        for (uint32_t i = 0; i < count; ++i) {
            auto record = map.record();
            const auto type = record.signedInteger();
            if (type == 9) continue; // GameObjectManager::Load: a SpawnPoint returns NULL, never linked
            CityGameObjectBasic object{};
            readBasicObject(record, object);
            if (object.objectFields[1] != 2 || city.metatypes.find(object.name) != respawnMetatype) continue;
            if (type != 6 && type != 10 && type != 13)
                throw std::runtime_error("PlayerTest::teleportTo target " + object.name + " (type " + std::to_string(type) +
                                         ") is not a Transformation: no production GetMatID / GetTriID.");
            CityCinematicPlacement target{};
            target.actor = object.name;
            target.position = object.position;        // LevelObject::Load: setPosition
            target.rotationDegrees = object.rotation; // setRotationEuler (degrees)
            target.visible = true;
            target.playerTeleport = true;
            // Structs::Marker +72 / +76 (Transformation::Load 0x30785d), after the GameObjectBasic fields.
            const auto unknown72 = record.signedInteger();
            const auto unknown76 = record.signedInteger();
            const auto ids = cityTransformationTriangle(unknown72, unknown76);
            target.targetMaterial = ids[0];
            target.targetTriangle = ids[1];
            targets.push_back(std::move(target));
        }
    }
    return targets;
}

std::optional<size_t> cityNearestRespawnTarget(const std::vector<CityCinematicPlacement>& targets,
                                               const std::array<float, 3>& position)
{
    std::optional<size_t> nearest;
    float best = 0;
    for (size_t i = 0; i < targets.size(); ++i) {
        const auto& other = targets[i].position; // the object's vt+0x30 GetPosition
        const float dx = position[0] - other[0], dy = position[1] - other[1], dz = position[2] - other[2];
        const float xy = dx * dx + dy * dy;
        const float distance = xy + dz * dz;
        if (!nearest || distance < best) {
            nearest = i;
            best = distance;
        }
    }
    return nearest;
}
