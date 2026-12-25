#pragma once

// A decoded BRES scene (the game's .bdae files) and its reader.

#include "bres_material.h"
#include "bres_mesh.h"
#include "bres_particles.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class FileSystemBase;

struct CityNodeInstance {
    uint32_t kind = 0;
    std::optional<size_t> geometry; // Index into this node's decoded geometry, when constructed.
    std::string sourcePath, target;
    bool localSpline = false; // Geometry kind1 returns NULL from original constructGeometry.
    // OG-231. Kind 9 (SInstanceEmitter): target = raw emitter URL (+4, with its '#'),
    // bind_material rows (+0xc/+0x10, 20 bytes, sourceIndex = +8), rendering layer (+0x14) and
    // the force-node URLs (+0x18/+0x1c, raw with '#'). Kind 10 (SInstanceForce): target = raw URL (+4).
    std::vector<CityGeometryRef::MaterialRef> materials;
    int32_t renderingLayer = 0;
    std::vector<std::string> forceUrls;
};

// OG-231: SCollada+100/104 SForce rows (16 bytes): +0 name, +8 type (0 gravity, 1 wind, 2 deflector).
struct CityForce {
    std::string name;
    uint32_t type = 0;
};

// OG-396: one SCollada+44/+48 irr::collada::SLight row (24 bytes, the binary asset layout), as
// collada::CLightSceneNode::CLightSceneNode(const CColladaDatabase&, SLight&) 0x2a00f1 reads it (its
// video::SLight conversion is retailColladaLightData, retail_scene_manager.h):
//   +0x00 res::String uid: CColladaDatabase::getLight's util::find<SLight> 0x296845 strcmp, getUID 0x2a00e5;
//   +0x04 res::String name (COLLADA <light name>: "" / "Ambient" in santa_monica.bdae; the ctor does not read it);
//   +0x08 kind, a signed word (0x2a01fc..0x2a020e `cmp #1; beq / bgt`, 0x2a0316 `cmp #0`): 0 ambient, 1 point,
//         2 spot, 3 directional;
//   +0x0c..+0x0f four colour bytes (ldrb +0xc, +0xd, +0xe, +0xf), each scaled by intensity / 255;
//   +0x10 float intensity (`ldr [r4, #0x10]`, __aeabi_fdiv by 255.0f);
//   +0x14 a pointer to the light's float parameters: point (kind 1) words 0..2 (0x2a0302..0x2a0312), spot (kind 2)
//         words 0..4 (0x2a02a6..0x2a02c2); no other kind reads it.
// The floats are kept as their bits: the ctor neither validates nor converts them.
struct CityLight {
    std::string uid;
    std::string name;
    std::int32_t kind = 0;
    std::array<std::uint8_t, 4> colour{};
    std::uint32_t intensityBits = 0;
    // The +0x14 words the ctor reads for this kind (3 for kind 1, 5 for kind 2; none otherwise). nullopt when +0x14 is
    // NULL (the ctor would dereference it for kind 1 or 2).
    std::optional<std::vector<std::uint32_t>> parameterBits;
};

struct CityNode {
    std::string name;
    std::string jointName;
    int32_t parent;
    std::array<float, 3> translation;
    std::array<float, 4> rotation;
    std::array<float, 3> scale;
    std::vector<CityGeometryRef> geometry;
    std::vector<std::string> particleEmitters;
    std::string userProperties;
    uint32_t factorySelector = 0; // Original SNode+76, separate from user-property billboard selection.
    std::vector<CityNodeInstance> instances; // Authored instance order, including skipped nonmesh records.
    std::string displayName; // Original SNode+4; name above retains original UID at +0.

    std::optional<std::string_view> property(std::string_view key) const;
};

struct CityMorphController {
    struct Target {
        size_t mesh;
        float weight;
    };
    std::string name, source;
    uint32_t method;
    std::vector<Target> targets;
};

struct CityVisualSceneInstance {
    std::string uid, displayName;
    size_t firstNode = 0, nodeCount = 0; // Decoded preorder range for this active instance.
};

struct CityScene {
    std::string path;
    std::vector<unsigned char> bytes;
    uint32_t rootOffset = 0;
    std::vector<CityMesh> meshes;
    std::vector<CityNode> nodes;
    std::vector<std::string> images;
    std::map<std::string, CityMaterial> materials;
    std::vector<CityParticleEmitter> particleEmitters;
    std::vector<CityDiffuseColorKey> diffuseColors;
    std::vector<CityMorphController> morphControllers;
    std::vector<CityVisualSceneInstance> visualScenes;
    // OG-247: SCollada+0x6c/+0x70 SVisualScene UIDs (16-byte rows, +0) in library order, which
    // CColladaDatabase::getVisualScene(int) 0x294e20 indexes (constructNode's getNode 0x297084 reads row 0).
    std::vector<std::string> visualSceneLibrary;
    std::vector<CityLight> lights; // SCollada+44/+48, the 24-byte SLight rows in table order (OG-396).
    // CColladaDatabase::getLight 0x296879 -> util::find<SLight> 0x296845: the first row whose uid strcmp-matches, or
    // NULL. Its index is the row's SCollada+44 table index.
    const CityLight *findLight(std::string_view uid) const {
        for (const auto &light : lights)
            if (light.uid == uid)
                return &light;
        return nullptr;
    }
    std::vector<CityForce> forces;      // SCollada+100/104 (OG-231).
    // OG-231: SCollada+16/20 SAnimation rows (36 bytes), the channel at SAnimation+0x18 that
    // CColladaDatabase::getAnimation 0x2973a9 matches: SChannel+4 target, +8 type, +0xc index byte.
    struct AnimationChannel {
        std::string target;
        uint32_t type = 0;
        uint8_t index = 0;
    };
    std::vector<std::optional<AnimationChannel>> animationChannels; // nullopt: NULL +0x18
    bool hasSceneAnimations = false; // Static scene binding rejects unported animator behavior.
    std::vector<CityMaterialSource> materialCatalog;
};

struct CityLodGroup {
    struct Level {
        size_t node;
        float distanceSquared;
    };
    std::vector<Level> levels;
    std::optional<float> maximumSquared;

    std::optional<size_t> select(float distanceSquared) const;
};

CityLodGroup readCityLodGroup(const CityScene& scene);

void validateBresContainer(FileSystemBase& assets, const std::string& path);
CityScene loadCityScene(FileSystemBase& assets, const std::string& path);
