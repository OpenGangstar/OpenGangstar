#pragma once

// OG-186: PhysicAttributes::MATERIAL_TYPE_* (navigation buffer ids). The original keeps eight int
// statics, initialised in .data / .bss, and PhysicAttributes::LoadArrays 0x319ed5 freads all eight
// from nav_mesh_arrays.bin at world-load step 6 (GOT 0x16e4 ROAD, 0x970 SIDEWALK, 0x21a8 PARK,
// 0x118c BUILDING_BASE, 0x3bc4 INTERSECTION, 0x2058 CLIFF, 0x1380 WATER, 0x1cdc DEATH_WATER). Every
// consumer reads the statics at its call site, so they see the file values after step 6 (retail:
// road 1, sidewalk 0, park 5, building 2, intersection 4, cliff 3, water 6, deathWater 7).
//
// The runtime table is ONE object owned by the world session (RetailWorldSession, world_session.h),
// which LoadArrays fills; consumers (Character, NPC, Player, Vehicle, side missions) borrow it. A
// consumer not bound to a session reads retailPhysicMaterialTypeDefaults(), the immutable .data
// image, which is what the original reads before LoadArrays.

#include <array>
#include <cstdint>

struct RetailPhysicMaterialTypes {
    // CityNavigation::Material order (road, sidewalk, park, buildingBase, intersection, cliff, water,
    // deathWater). ROAD is .bss (0); the others are the .data initialisers.
    std::array<std::int32_t, 8> value{0, 1, 2, 3, 4, 5, 6, 7};

    std::int32_t road() const { return value[0]; }
    std::int32_t sidewalk() const { return value[1]; }
    std::int32_t park() const { return value[2]; }
    std::int32_t buildingBase() const { return value[3]; }
    std::int32_t intersection() const { return value[4]; }
    std::int32_t cliff() const { return value[5]; }
    std::int32_t water() const { return value[6]; }
    std::int32_t deathWater() const { return value[7]; }
};

// The .data / .bss image (never written).
inline const RetailPhysicMaterialTypes &retailPhysicMaterialTypeDefaults() {
    static const RetailPhysicMaterialTypes defaults;
    return defaults;
}
