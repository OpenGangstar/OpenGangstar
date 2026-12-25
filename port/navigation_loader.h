#pragma once

// The navigation arrays of the height map (nav_mesh_arrays.bin, PhysicAttributes::LoadArrays).

#include "bres_mesh.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

class FileSystemBase;
struct CitySpawnPoint;

struct CityNavigation {
    enum class RouteMode { unrestricted, pedestrian, vehicle };
    enum class Material { road, sidewalk, park, buildingBase, intersection, cliff, water, deathWater };
    struct TriangleRef {
        uint16_t buffer, indexOffset;
        std::optional<std::array<uint16_t, 3>> vertices(const CityMesh& mesh) const;
    };
    struct Buffer {
        std::array<std::vector<uint16_t>, 8> neighbors;
        std::vector<uint8_t> roadFlags;
        std::vector<std::vector<TriangleRef>> overlaps;
    };
    std::vector<Buffer> buffers;
    std::array<uint32_t, 8> materialBuffers{};
    std::vector<uint16_t> cliffVertexKeys, cliffTriangles;

    std::optional<uint8_t> roadFlags(const CitySpawnPoint& point) const;
    std::optional<TriangleRef> neighbor(TriangleRef source, size_t edge) const;
    std::vector<TriangleRef> cliffFaces(uint16_t vertex) const;
    struct GroundHit {
        TriangleRef triangle;
        float height;
    };
    std::optional<GroundHit> sampleGround(const CityMesh& mesh, TriangleRef seed,
                                         const std::array<float, 3>& localPosition,
                                         float rise, float drop) const;
    std::vector<TriangleRef> findRoute(const CityMesh& mesh, TriangleRef start, TriangleRef goal,
                                       RouteMode mode = RouteMode::unrestricted,
                                       std::optional<std::array<float, 3>> localTarget = std::nullopt) const;
    static std::optional<std::array<float, 3>> edgeWaypoint(
        const CityMesh& mesh, TriangleRef source, TriangleRef target, const std::array<float, 3>& origin);
};

// PhysicAttributes::LoadArrays 0x319ed5 over "nav_mesh_arrays.bin" (the loader the opening's
// navigation uses), checked against the world heightmap mesh.
CityNavigation loadCityNavigation(FileSystemBase& assets, const CityMesh& heightMesh);

CityNavigation loadNavigation(FileSystemBase& assets, const CityMesh& heightMesh);
