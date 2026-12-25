#pragma once

// The meshes and the skins of a BRES scene.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct CityScene;

struct CityMeshBuffer {
    std::string material;
    std::vector<uint16_t> indices;
};

struct CityMesh {
    std::string name;
    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 3>> normals;
    std::vector<std::array<float, 4>> colors;
    std::vector<std::array<float, 2>> texCoords;
    std::vector<CityMeshBuffer> buffers;
    std::vector<std::array<float, 2>> auxiliaryTexCoords;
    std::vector<std::array<float, 4>> secondaryColors;
    bool floatNormals = true; // Original software reflection texgen accepts only float32 normals.
    // Exact serialized SMesh+20 box, copied by original CColladaMesh construction.
    // Missing on hand-built mesh fixtures; do not substitute vertex extrema for scene binding.
    std::optional<std::array<std::array<float, 3>, 2>> rawBoundsCm;
    // OG-137: the serialized interleaved stream the original CColladaMeshBuffer points its
    // S3DVertexComponentArrays at (byte offsets into CityScene::bytes). Empty on fixtures.
    struct RawStreams {
        uint32_t data = 0, stride = 0;
        struct Stream { uint32_t offset = 0, type = 0; bool present = false; std::array<float, 6> transform{}; };
        Stream position, normal, texCoord, auxiliaryTexCoord, color, secondaryColor;
        // Per buffer: SMeshBuffer first/last vertex (+32/+34) and its +36 box.
        std::vector<std::array<int16_t, 2>> bufferRange;
        std::vector<std::array<std::array<float, 3>, 2>> bufferBounds;
    };
    std::optional<RawStreams> raw;
};

struct CityGeometryRef {
    std::string sourcePath;
    std::string meshName;
    struct MaterialRef {
        std::string sourcePath;
        std::string name;
        // Original SInstanceMaterial+8. Unknown hand-built metadata is not index0.
        std::optional<uint32_t> sourceIndex;
    };
    std::vector<MaterialRef> materials;
};

struct CitySkinJoint {
    size_t node;
    std::array<float, 16> inverseBind;
    std::string scope; // Original joint string; runtime skin attachment resolves scope, not UID.
};

struct CitySkinInfluence {
    uint16_t joint;
    float weight;
};

struct CitySkin {
    std::string meshName;
    std::array<float, 16> bindShape;
    std::vector<CitySkinJoint> joints;
    std::vector<std::vector<CitySkinInfluence>> vertices;
    std::string controllerUid; // SController+4, distinct from the underlying geometry UID.
    uint32_t controllerIndex = 0; // Fixed-width source table index, not live instance identity.
    // Original SSkin+108/+112 ordered joint boxes. Unknown hand-built metadata
    // differs from an authored empty table (the joint-translation branch).
    std::optional<std::vector<std::array<std::array<float, 3>, 2>>> jointBoundsCm;
    std::string sourceUid; // Original SSkin+0 fragment before following any morph controller.
};

std::vector<CitySkin> loadCityActorSkins(const CityScene& model);
