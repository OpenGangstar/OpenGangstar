#pragma once

// The decoded city: its districts, geometry libraries, spawn groups and metatypes, and the missions' records.

#include "bres_scene.h"
#include "metatype_loader.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class FileSystemBase;
struct CitySpawnContext;

struct CitySpawnPoint {
    std::string name, model, node;
    std::array<int32_t, 4> objectFields;
    int32_t poolSize;
    std::array<float, 3> position, rotation, scale;
    int32_t objectType;
    uint16_t terrainBuffer, terrainIndexOffset;
    uint8_t group = 0;
    std::vector<int32_t> values;

    std::optional<std::array<uint16_t, 3>> terrainTriangle(const CityMesh& heightMesh) const;
};

struct CityDistrict {
    uint32_t flags = 0;
    std::string objectsPath;
    std::vector<unsigned char> objects;
    std::vector<CityVehicleDefinition> vehicles;
    std::vector<CitySpawnPoint> spawnPoints;
    CityScene scene;
    CityScene lowDetailScene;
    uint32_t descriptorValue = 0;
    std::string additionalPath;
};

struct CitySpawnGroup {
    int32_t objectType;
    std::vector<uint8_t> metatypes;

    uint8_t choose(uint32_t random) const;
    std::optional<uint8_t> chooseForSpawn(uint32_t random, int spawnedCops, int copLimit,
                                          bool alternateCopContext) const;
    uint32_t spawnDelayMs(bool eligible, uint32_t random) const;
    size_t populationIndex() const;
    bool canSpawn(const CitySpawnPoint& point, const CitySpawnContext& context) const;
    std::array<std::array<float, 3>, 2> spawnCenters(const std::array<float, 3>& eye,
                                                   const std::array<float, 3>& target, float actorHeight,
                                                   std::optional<float> vehicleSpeed) const;
};

struct CityAssets {
    std::vector<CityDistrict> districts;
    std::map<std::string, CityScene> geometryLibraries;
    std::set<std::string> usableLodModels;
    std::map<uint8_t, CitySpawnGroup> spawnGroups;
    std::map<uint8_t, CitySpawnMetatype> spawnMetatypes;
    std::map<uint32_t, CityWeaponMetatype> weaponMetatypes;
    CityMetatypeCatalog metatypes;
};

struct CityCinematicPlacement {
    uint32_t timeMs;
    std::string actor;
    std::array<float, 3> position;
    std::array<float, 3> rotationDegrees; // authored (OG-659: authoredPoseYaw)
    bool visible;
    // MoveTo (opcode 24) of the Player to a target that is not a vehicle: ScriptManager::moveObject
    // 0x33f0f9 calls PlayerTest::teleportTo 0x304895, which ends a drive at once (stopDriving
    // MovingOut, Vehicle::Stop, exitCar, setVehicle(0)) and places the player on the target.
    bool playerTeleport = false;
    // OG-179: the target Transformation's GetMatID (vt+0x28) / GetTriID (vt+0x2c), the ids
    // Transformation::Load stored from its Structs::Marker (cityTransformationTriangle). Set for
    // every Transformation target (marker type 10, checkpoints 6 / 13).
    uint16_t targetMaterial = 0, targetTriangle = 0;
    // OG-409: MoveTo (24) of the Player to a vehicle (s_type 3): ScriptManager::moveObject 0x33f0f9
    // calls PlayerTest::setVehicle (vt+0x10) and stores +0x138 = the car and +0x174 = 5, so the next
    // PlayerTest::updateCarInteraction (case 5: CControlManager::enterCar, flags240 |= 0x400) seats
    // the player. The vehicle's name; empty for every other placement.
    std::string seatVehicle;
};

// Transformation::Load 0x30785d (Transformation.cpp:142-150): the u16 stores of Structs::Marker
// +72 / +76 into materialID / triangleID; a materialID above 59999 (unsigned halfword compare with
// 0xea5f) clears both. Returns {materialID, triangleID}.
std::array<uint16_t, 2> cityTransformationTriangle(int32_t unknown72, int32_t unknown76);

// OG-468: PlayerTest::Respawn 0x3049e5's teleport candidates (0x304ac4..0x304b7a): the objects of GameObjectManager list 2
// whose LevelObject::GetMetatype is 125 (metatypes.gmap's "Respawn"), in list order. GS3DStuff::load step 5 loads every
// cityparts district's objects in index order (loadCityGameObjects -> GameObjectManager::Load), and LevelObject::Load
// links each object into list objectFields[1] at the tail; SpawnPoints (type 9) are never linked. Each is a
// MoveTo-style teleport target of a Transformation (Structs::Marker +72 / +76: cityTransformationTriangle). The retail
// city has eight, all type-10 markers named Respawn_*. A metatype-125 list-2 object that is not a Transformation
// (type 6 / 10 / 13) has no production GetMatID / GetTriID and throws.
std::vector<CityCinematicPlacement> loadCityRespawnTargets(const CityAssets& city);

// OG-468: PlayerTest::Respawn's choice among the metatype-125 objects of GameObjectManager list 2 (0x304ac4..0x304b7a,
// loadCityRespawnTargets): first to last, the squared distance (dx * dx + dy * dy) + dz * dz from the player's
// GetPosition in floats; the first object is taken, a later one only when strictly nearer (__aeabi_fcmplt, so a NaN
// never replaces). Returns its index, or nothing for an empty list (no teleportTo call).
std::optional<size_t> cityNearestRespawnTarget(const std::vector<CityCinematicPlacement>& targets,
                                               const std::array<float, 3>& position);

CityAssets loadCityAssets(FileSystemBase& assets);
std::optional<std::array<float, 3>> findCityMissionTargetPosition(const CityAssets& city, const std::string& name);

struct CityMissionDefinition {
    // The offsets follow the recovered Structs::Mission layout.
    int32_t field0, cashReward, completionTextId;
    std::string contact;
    int32_t field16, field20;
    std::string sprite;
    int32_t field28, field32;
};

std::vector<CityMissionDefinition> loadCityMissions(FileSystemBase& assets);
const CityScene& cityGeometryLibrary(const CityAssets& city, const CityScene& scene,
                                     const CityGeometryRef& instance);
CityMaterial resolveCityMaterial(const CityAssets& city, const CityScene& scene,
                                  const CityScene& meshLibrary, const CityGeometryRef& instance,
                                  const CityMesh& mesh, size_t buffer);
