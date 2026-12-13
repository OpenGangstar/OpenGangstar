// OG-425: the CityRender player car drives through its original Vehicle (CityVehiclePhysics over RetailVehicle),
// which needs a PhysicAttributes heightmap (s_heightmap / s_world) and the car's retail Structs::Car record and
// model. These fixtures give a test both: a flat synthetic heightmap and a car actor loaded from the retail data.
#pragma once

#include "city_view.h"

#include <stdexcept>
#include <string>

// A flat heightmap at z = 0 over [-halfCm, halfCm]^2: two triangles in buffer 0, no neighbours, material buffer 0
// (road); buffer 1 is the empty cliff buffer (RetailHeightTerrain requires one), no cliff vertices. CityTerrain::ground holds the same triangles and groundNavigation indexes them.
// `materials` are its MATERIAL_TYPE_ROAD .. DEATH_WATER buffers (default: the ground is road). OG-464: `heightCm`
// raises the whole plane (default z = 0).
inline CityTerrain cityVehicleFlatTerrain(float halfCm = 150000,
                                          const std::array<uint32_t, 8>& materials = {0, 2, 3, 4, 5, 1, 6, 7},
                                          float heightCm = 0)
{
    CityTerrain terrain;
    const float z = heightCm;
    terrain.ground = {
        {{{-halfCm, -halfCm, z}, {halfCm, -halfCm, z}, {halfCm, halfCm, z}}},
        {{{-halfCm, -halfCm, z}, {halfCm, halfCm, z}, {-halfCm, halfCm, z}}}
    };
    CityMesh mesh;
    mesh.name = "heightmap";
    mesh.positions = {{-halfCm, -halfCm, z}, {halfCm, -halfCm, z}, {halfCm, halfCm, z}, {-halfCm, halfCm, z}};
    // OG-441: eight buffers, one per LoadArrays material (the ground is buffer 0, the others empty), as
    // PhysicAttributes::GetNextRandomPos' cost table needs (RetailRandomPosition).
    mesh.buffers = {{"", {0, 1, 2, 0, 2, 3}}, {"", {}}, {"", {}}, {"", {}}, {"", {}}, {"", {}}, {"", {}}, {"", {}}};
    CityNavigation navigation;
    navigation.buffers.resize(8);
    auto& buffer = navigation.buffers[0];
    buffer.roadFlags.assign(2, 0);
    for (size_t i = 0; i < buffer.neighbors.size(); ++i) buffer.neighbors[i].assign(2, i < 6 ? UINT16_MAX : 0);
    buffer.overlaps.resize(2);
    // MATERIAL_TYPE_ROAD .. DEATH_WATER (road, sidewalk, park, building base, intersection, cliff, water, death water).
    navigation.materialBuffers = materials;
    navigation.cliffVertexKeys.resize(mesh.positions.size() * 2);
    terrain.groundNavigation = {{0, 0}, {0, 3}};
    terrain.bindHeightmap(mesh, navigation, {0, 0, 0});
    return terrain;
}

// The retail opening's actor `name` (default: the opening car), with its Structs::Car record and metatype.
inline const CityActor& cityRetailVehicleActor(const CityOpening& opening, const std::string& name = {})
{
    const CityActor* actor = nullptr;
    if (name.empty()) {
        if (!opening.vehicleActor) throw std::runtime_error("The retail opening has no vehicle actor.");
        actor = &opening.actors.at(*opening.vehicleActor);
    } else {
        for (const auto& candidate : opening.actors)
            if (candidate.name == name) actor = &candidate;
        if (!actor) throw std::runtime_error("The retail opening has no actor " + name + ".");
    }
    if (!actor->vehicleRecord || !actor->vehicleMetatype || actor->model.path.empty())
        throw std::runtime_error("The retail actor " + actor->name + " has no Structs::Car record, metatype or model.");
    return *actor;
}
