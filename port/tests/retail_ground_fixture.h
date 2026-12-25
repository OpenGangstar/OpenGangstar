#pragma once

// The retail ground that the height, scene and spawn tests query: the world heightmap scene of GS3DStuff::load step 6
// (santa_monica_heightmap.bdae, one mesh) and the nav_mesh_arrays.bin arrays checked against that mesh, read with the
// loaders of the world session.
#include "bres_scene.h"
#include "filesystem.h"
#include "navigation_loader.h"

#include <stdexcept>

struct RetailGroundFixture {
    CityScene heightMap;
    CityNavigation navigation;
};

inline RetailGroundFixture loadRetailGround(FileSystemBase& assets)
{
    RetailGroundFixture ground;
    ground.heightMap = loadCityScene(assets, "santa_monica_heightmap.bdae");
    if (ground.heightMap.meshes.size() != 1)
        throw std::runtime_error("Expected one retail world navigation heightmap mesh.");
    ground.navigation = loadCityNavigation(assets, ground.heightMap.meshes.front());
    return ground;
}
