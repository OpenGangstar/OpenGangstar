#pragma once

#include "retail_text.h"
#include "retail_material.h"
#include "texture.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

class FileSystemBase;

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

enum class CityMaterialMode : uint32_t {
    solid = 0, lightmap = 3, reflection = 12, additive = 13,
    alphaChannel = 14, alphaReference = 15, transparentReflection = 17,
    textureVertexAlpha = 25
};

// Decoded scalar selectors, not the pointer-containing original SMaterial layout.
struct CityMaterialSelection {
    bool reflectionImage;
    uint32_t sourceTransparency;
    bool additive;
    uint8_t effectTransparency;
    float opacity;
    uint8_t lightmap;
};
CityMaterialMode selectCityMaterialMode(const CityMaterialSelection& selection);
CityMaterialMode cityParticleMaterialMode(CityMaterialMode mode);
bool cityMaterialModeSupported(CityMaterialMode mode);
bool cityMaterialTransparent(CityMaterialMode mode);

using CityTextureTransform = std::array<float, 6>;
inline constexpr CityTextureTransform cityIdentityTextureTransform{1, 0, 0, 0, 1, 0};
CityTextureTransform cityTextureTransform(float rotation, const std::array<float, 2>& translation,
                                         const std::array<float, 2>& scale);
enum class CityStageOneAlpha { textureTimesPrevious, previousSquared };
struct CityMaterialStageState {
    CityStageOneAlpha alpha = CityStageOneAlpha::textureTimesPrevious;
    void bind(CityMaterialMode mode);
};

struct CityMaterial {
    RetailMaterialState state;
    std::string texture;
    CityMaterialMode mode = CityMaterialMode::solid;
    std::vector<std::string> additionalTextures;
    std::array<CityTextureTransform, 2> textureTransforms{
        cityIdentityTextureTransform, cityIdentityTextureTransform};
};

// Literal source-table order, including duplicate/case-colliding UIDs. The
// renderer's compatibility map remains a separate name lookup.
struct CityMaterialSource {
    std::string uid;
    CityMaterial material;
    // OG-246: the bound SEffect's UID (SMaterial+24 -> SEffect+0), which IRootSceneNode::getLibraryEffect
    // 0x2b34a5 matches (CMaterial+0x1c -> +0x18 -> +0).
    std::string effectUid;
};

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

enum class CityParticleParameter : uint32_t {
    birthRate = 28, targetSize = 29, sizeVariation = 30, speedVariation = 32, animationLength = 43
};

// timeMs is the signed source word (CAnimationTrack::applyValue 0x28dc6d compares and converts it as int32).
struct CityParticleKey { int32_t timeMs; float value; };
// OG-374: timeMs is the signed source word as well (the same CAnimationTrack::applyValue key array).
struct CityDiffuseColorKey { int32_t timeMs; std::array<float, 4> rgba; };

struct CityParticleEmitter {
    std::string name;
    uint32_t type, maxParticles;
    std::array<float, 3> dimensions{};
    float birthRate, life, lifeVariation, targetSize, sizeVariation, sizeGrowthTime, sizeFadeTime,
          speed, speedVariation;
    std::map<CityParticleParameter, std::vector<CityParticleKey>> tracks;
    std::array<float, 3> direction{};
    float directionVariation = 0;
    uint32_t animationMapping = 0;
    float animationOffset = 0, animationOffsetVariation = 0, animationLength = 1,
          animationScale = 1, animationScaleVariation = 0;
    float radius = 0, height = 0;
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

struct CityVehicleDefinition {
    std::string name, model, node;
    std::array<int32_t, 4> objectFields;
    int32_t poolSize;
    std::array<float, 3> position, rotation, scale;
    std::optional<uint32_t> radioStation;
    // The recovered record uses 32-bit fields at offsets 72 through 224.
    // String slots live in textFields, keyed by their recovered offsets.
    std::array<int32_t, 39> vehicleWords;
    std::map<uint32_t, std::string> textFields;
};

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

struct CitySpawnMetatype {
    int32_t objectType;
    std::string name, model, node;
    std::array<int32_t, 4> objectFields;
    int32_t poolSize;
    std::array<float, 3> position, rotation, scale;
};

struct CitySpawnNeighbor {
    std::array<float, 3> position;
    int32_t objectType;
    uint32_t flags;
};

// OG-659: the one conversion between an authored rotation and a CityRender pose. An authored yaw t (degrees: a level
// record's or a marker's third rotation int, or a scene quaternion's Z angle) faces (-sin t, -cos t): SetRotation's
// quaternion::set 0x2185c9 drawn through getMatrix_transposed 0x1c7f4d (LevelObject::GetFront 0x31782d,
// Transformation::GetFront 0x30794d). A pose yaw y (CityPlayerPose, CityVehiclePose, CityTrafficObstacle and every
// atan2(dx, -dy) heading) faces (sin y, -cos y). So y = -t. Every field named rotationDegrees / targetRotationDegrees
// and every record's `rotation` holds authored degrees, never a pose yaw.
// OPENGANGSTAR_OG659_LEGACY_MIRRORED_YAW=1 (review diagnostic only) takes the authored angles as pose angles, as before;
// the regression pins that depend on a heading (vulkan.cpp) follow it.
bool cityOg659LegacyMirroredYaw();
float authoredPoseYaw(float authoredDegrees);
// The inverse: the authored yaw whose front is the pose's (an authored field written from a live pose).
float poseAuthoredYaw(float poseDegrees);
// The whole authored rotation as pose angles (X, Y, yaw), the arguments of city_view's placementTransform: the same
// matrix as retailSceneRelative of the authored Euler quaternion. Without an X or Y tilt it is {0, 0, authoredPoseYaw(Z)}.
std::array<float, 3> authoredPoseRotation(const std::array<float, 3>& authoredDegrees);
// A character's pose yaw from a whole authored rotation: the heading of its GetFront. authoredPoseYaw(Z) unless the record
// has an X or Y tilt (Marker_C2M10Loco05's (-180, 25, 175) is the only such character marker). A car's is always
// authoredPoseYaw(Z): Vehicle::ResetBodyPosition 0x30b68d reads the Euler Z.
float authoredPoseHeading(const std::array<float, 3>& authoredDegrees);

struct CitySpawnTraffic {
    uint8_t roadFlags;
    std::array<float, 3> actorPosition;
    std::array<float, 3> actorForward;
    float actorSpeed;
};

struct CitySpawnContext {
    std::array<float, 3> innerCenter, outerCenter;
    std::array<unsigned, 4> activeCounts; // Moving vehicles, civilians, parked vehicles, prisoners.
    std::vector<CitySpawnNeighbor> nearbyObjects;
    std::optional<CitySpawnTraffic> traffic;
};

inline constexpr bool cityRoadAllowsExit(uint8_t flags, size_t edge)
{
    const auto code = edge + 1;
    return (flags & 3) != code && ((flags >> 2) & 3) != code;
}

inline constexpr float cityRoadSpeedPerFrame(uint8_t flags)
{
    const auto code = flags >> 6;
    return (code ? code : 1) * 20.f;
}

inline constexpr bool isCityPoliceMetatype(uint8_t metatype)
{
    return metatype == 38 || metatype == 48 || metatype == 161;
}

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

// SpawnPoint::hasCloseNeighbors 0x306d2d over a SpawnPoint at `position`: a GameObjectManager list-0 object that is
// not a checkpoint (s_type 6), is enabled (+4 bit 0) and lies within 1000 cm of it in the plane (Z zeroed:
// xx + yy + 0 * 0 < 1000000). canSpawn's car groups and ScriptManager::setState's parking search (OG-495) share it.
bool citySpawnPointHasCloseNeighbors(const std::array<float, 3>& position, const std::vector<CitySpawnNeighbor>& objects);

struct CityWeaponMetatype {
    std::string name;
    int32_t ammoType, clipSize, cone, damage, dryShootFrequency;
    std::string muzzle;
    bool doubleWeapon, twoHanded;
    int32_t range, shootFrequency, weaponType;
    // OG-422: the record's GameObjectBasic scene (Weapon::Load's sceneName; the gun the hand node carries).
    std::string model;
    // OG-431: the whole GameObjectBasic (Structs::Weapon::Read 0x315485's first part), which Weapon::Load 0x330665's
    // LevelObject::Load applies to the gun scene CityRender draws (position, rotation, scale, flags).
    CitySpawnMetatype object{};
};

// Original indexed metatypeData/metatypeSizes backing. Keep every encoded
// record, including unimplemented object kinds and invalid type -1 slots.
// name omits an optional final NUL; sourceNameLength keeps its original count.
struct CityMetatypeRecord {
    int32_t type = -1;
    std::string name;
    uint32_t sourceNameLength = 0;
    std::vector<unsigned char> encoded;
};
struct CityMetatypeCatalog {
    std::vector<CityMetatypeRecord> records;
    // Original longest case-insensitive byte prefix; first equal-length match
    // survives. A serialized NUL participates in the original comparison.
    // Embedded-NUL queries and inconsistent manually built metadata reject;
    // names are bytes with ASCII-only folding, not locale/Unicode identifiers.
    int32_t find(std::string_view name) const;
};
// Empty standalone catalogs are valid. Uses the existing bounded DataStream
// reader, retains every payload and ignores outer trailing data like original.
CityMetatypeCatalog loadCityMetatypeCatalog(FileSystemBase&);
// Original Structs::GameObjectBasic::Read0x3150f1 field set: type, name,
// objectFields {flags, list, unknown16, highlight}, sceneName(model), nodeName,
// poolSize, position, rotation (degrees) and scale (percent * 0.01f).
using CityGameObjectBasic = CitySpawnMetatype;
// Decodes that common prefix of one retained catalogue payload through the same
// bounded reader and readBasicObject used by spawn binding; the typed tail is
// left unread. Invalid type -1 slots reject.
CityGameObjectBasic readCityGameObjectBasic(const CityMetatypeRecord&);
// Tag-3 Structs::Car (Structs::Vehicle::Read0x315165) through the same bounded
// reader as loadCityVehicleMetatypes; the complete payload must be consumed.
CityVehicleDefinition readCityVehicleDefinition(const CityMetatypeRecord&);

// Original big-endian DataStream over ONE whole BufferStream/ResStream image
// (a level object file or one catalogue payload), using the same bounded reader
// and readBasicObject as every city decoder. Reads are not bounded by a record
// frame, exactly like the original stream. Reading or seeking past the image
// throws (checked) where the original performs a short read.
class CityDataStream {
public:
    CityDataStream(std::string path, std::vector<unsigned char> bytes);
    int32_t readInt();          // DataStream::ReadInt0x34e961
    std::string readString();   // ReadAndAllocateString0x34e9a5 (city string rules)
    bool readBoolean();         // ReadBoolean0x34e94d: one byte, nonzero = true
    int32_t peek4() const;      // Peek4 0x34e9ed
    size_t tell() const { return offset; }    // Tell 0x34e7f9
    void seek(int64_t absolute);                // Seek(position, 0) 0x34e7e9
    size_t size() const { return bytes.size(); }
    const std::string& name() const { return path; }
    // Structs::GameObjectBasic::Read0x3150f1 including the header type. Any
    // signed type is accepted (the original basic fallback reads every tag).
    CityGameObjectBasic readGameObjectBasic();
private:
    std::string path;
    std::vector<unsigned char> bytes;
    size_t offset = 0;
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

struct CityCamera {
    std::array<float, 3> eye;
    std::array<float, 3> target;
    float farPlane;
    float fovDegrees;
    float nearPlane;
};

struct CityCameraMove {
    CityCamera first;
    CityCamera second;
    uint32_t startMs;
    uint32_t durationMs;
};

struct CityFade {
    uint32_t startMs;
    uint32_t durationMs;
    bool fadeIn;
};

enum class CityAudioAction { playOnce, playPriorityLoop, stop };

struct CityAudioCue {
    uint32_t timeMs;
    uint32_t soundId;
    CityAudioAction action;
};

struct CityAnimationKey {
    int32_t timeMs; // OG-379: signed source milliseconds of the whole library track
    std::array<float, 4> value;
};

// OG-379: a clipped channel's keys are the whole library track (every key of its SAnimation, signed
// source times, in source order), shared by every clip read from that library. The original binds the
// whole track and only maps time: CSceneNodeAnimator::applyAnimationValues 0x2af335 hands each
// CAnimationTrack::applyValue the timeline's absolute time (CTimelineController+4, 0x2af364), so a
// clip is only its start (CityAnimationChannel::clipStartMs). Read-only, vector-like access.
// OG-386: the one decoded copy of a track's keys. readCityAnimationLibrary decodes each SAnimation once
// into CityAnimationLibraryTrack::keys; every clip channel cut from that library (cityAnimationClip)
// shares the same array, so a library and its clips never hold two copies.
class CityAnimationKeys {
  public:
    using value_type = CityAnimationKey;
    using const_iterator = std::vector<CityAnimationKey>::const_iterator;
    CityAnimationKeys() = default;
    CityAnimationKeys(std::initializer_list<CityAnimationKey> keys)
        : shared(std::make_shared<const std::vector<CityAnimationKey>>(keys)) {}
    explicit CityAnimationKeys(std::shared_ptr<const std::vector<CityAnimationKey>> keys) : shared(std::move(keys)) {}
    explicit CityAnimationKeys(std::vector<CityAnimationKey> keys)
        : shared(std::make_shared<const std::vector<CityAnimationKey>>(std::move(keys))) {}
    std::vector<CityAnimationKey> copy() const { return all(); } // an editable copy (fixtures)
    size_t size() const { return shared ? shared->size() : 0; }
    bool empty() const { return size() == 0; }
    const CityAnimationKey& operator[](size_t index) const { return (*shared)[index]; }
    const CityAnimationKey& front() const { return shared->front(); }
    const CityAnimationKey& back() const { return shared->back(); }
    const_iterator begin() const { return all().begin(); }
    const_iterator end() const { return all().end(); }
  private:
    const std::vector<CityAnimationKey>& all() const
    {
        static const std::vector<CityAnimationKey> none;
        return shared ? *shared : none;
    }
    std::shared_ptr<const std::vector<CityAnimationKey>> shared;
};

// OG-169: `visibility` is the full-library CVisibility track (SChannel property 20,
// one float lane; key value >= 1.0f shows the node).
// translationX / translationY (OG-191): CPositionX / CPositionY (SChannel property 2 / 3).
// OG-246: materialColor (CColorCommonVirtual diffuse classes, SChannel properties 21..25) and
// emitterParameter (CFloat, properties 28..32 / 34..38 / 40..46): the plain animator binds them to a
// root library material and to an IParticleContext parameter (forceBind 0x2b3614).
// OG-589: a clip (cutRetailAnimationClip) carries every class but materialColor, whose byte keys stay in
// the library track (CityAnimationLibraryTrack::color).
enum class CityAnimationTransform { translation, translationZ, rotation, scale, visibility, translationX, translationY,
                                    materialColor, emitterParameter };

struct CityAnimationChannel {
    std::optional<size_t> node;
    CityAnimationTransform transform;
    CityAnimationKeys keys; // OG-379: the whole library track, not a trimmed copy
    std::string target;
    // OG-379: the clip's signed source start (SLibraryAnimationClips record +4). A clip-relative time t
    // samples the whole track at clipStartMs + t, as the original timeline / Character clock hand it.
    int32_t clipStartMs = 0;
    // OG-386: the track's sampler word 0 (SAnimation+0x10, CityAnimationLibraryTrack::interpolationSelector).
    // CAnimationTrack::applyValue 0x28da89 / 0x28dc6d interpolate only when the animator's flag (mode != 1)
    // is set AND this word is nonzero (`ldr r3, [r12]; cmp r3, #0`, 0x28d91e in the weighted 0x28d89d).
    // Every retail transform track carries 1 (165 of 165 in the clip libraries), the default here.
    uint32_t interpolationSelector = 1;
};

struct CityAnimationSource {
    uint32_t index;
    int32_t startMs, endMs;
};

struct CityAnimationClip {
    std::string name;
    uint32_t durationMs;
    std::vector<CityAnimationChannel> channels;
    std::optional<CityAnimationSource> source; // Original indexed range, not a name-derived identity.
};

// OG-132: original Collada material color tracks. CColladaDatabase::constructAnimation
// 0x297495 selects a CColorCommonVirtual track for SChannel properties 21..25 (material
// diffuse: whole SColor, red, green, blue, alpha). Value sources are type 1 bytes: four per key
// (SColor bytes 0..3: red, green, blue, alpha as GL reads them) for property 21, one per key otherwise. Times stay signed
// source milliseconds. `baseWord` is the 32-bit word the original copies from
// *(SAnimation+0x20) before it writes the key bytes; when that word is itself a BRES
// relocation (`baseRelocated`) its runtime value is the load address plus `baseWord`.
struct CityColorAnimationKey {
    int32_t timeMs;
    std::array<uint8_t, 4> value; // full SColor bytes, or value[0] for a component track
};

struct CityColorAnimationTrack {
    uint32_t sourceIndex;
    std::string sourceUid, target;
    uint32_t property;              // SChannel+8: 21 color, 22 red, 23 green, 24 blue, 25 alpha
    uint32_t interpolationSelector; // sampler word 0
    uint32_t baseWord;
    bool baseRelocated;
    std::vector<CityColorAnimationKey> keys;
};
// Every material color track (properties 21..25) of the scene, in source order.
std::vector<CityColorAnimationTrack> readCityColorAnimationTracks(const CityScene& scene);

// Unclipped source data for the original plain animator. Times remain signed
// source milliseconds; neither clip rebasing nor a second animation clock is
// applied. Source order/UID and target UID are separate identities.
// OG-386: one key type for library tracks and the clip channels that share their arrays.
using CityAnimationLibraryKey = CityAnimationKey;

struct CityAnimationLibraryTrack {
    uint32_t sourceIndex;
    std::string sourceUid, target;
    CityAnimationTransform transform;
    uint32_t interpolationSelector;
    uint32_t inputSourceIndex, outputSourceIndex;
    CityAnimationKeys keys; // OG-386: the one decoded array, shared with the clip channels cut from it
    // OG-246: SChannel+8 (the constructAnimation 0x297495 / forceBind 0x2b3614 selector).
    uint32_t property = 0;
    // OG-246: a materialColor track's byte keys and base word (keys above then carry the same
    // times with zero values, for the shared key search and addAnimationTrack range).
    std::optional<CityColorAnimationTrack> color;
};

struct CityAnimationLibrary {
    std::string path;
    // Exact SCollada+12 word. The original plain animator uses nonzero to
    // select shared key-index scratch; this is not an interpolation selector.
    uint32_t commonCacheMetadata;
    std::vector<CityAnimationLibraryTrack> tracks;
    // OG-169: root+16 SAnimation count, including the records whose class
    // constructAnimation 0x297495 maps to NULL (those have no track above).
    uint32_t animationCount = 0;
    // OG-169: root+28/+32 SLibraryAnimationClips in source order (name, the signed
    // source range; no channels). The CSceneNodeAnimator ctor attaches them to its
    // CTimelineController.
    std::vector<CityAnimationClip> clips;
    // OG-246: the decoded BRES image, retained only when a materialColor track's base word is a
    // relocation. CResFileManager relocates it by the resource's load address, so the original
    // component track copies the low bytes of a pointer into its record; the native counterpart is
    // the address of the same record in this retained image (retailColorTrackBaseWord).
    std::shared_ptr<const std::vector<unsigned char>> image;
};

struct CityActorAnimation {
    uint32_t startMs;
    CityAnimationClip first;
    CityAnimationClip loop;
};

struct CityVehicleCharacterClips {
    CityAnimationClip open, enter, close, exit;
};

struct CityVehicleCamera {
    float setback, eyeHeight, targetHeight, targetForward, minimumSetback;
};

struct CityVehicleSuspension {
    float wheelMass, springRate, damping, lowerTravel, upperTravel;
};

struct CityVehicleLights {
    std::array<size_t, 2> mountNodes;
    std::array<CityScene, 2> effects;
};

struct CityVehicleDrive {
    float massKg;
    float forwardForce;
    float reverseForce;
    float topSpeedKmh;
};

// OG-415: NPC::Load 0x2fe6c1's record words. fields[i] is unknown72[i]: 0 +428 category, 1 animation context,
// 2 +416 cash, 3 +412 combat SFX type, 4 +424 faction, 5 Character +240 driver behaviour, 6 health, 7 +408 attack
// delay maximum, 8 +404 minimum, 9 search radius squared, 10 +392 weapon type.
struct CityNpcRecord {
    uint32_t flags4 = 0;
    std::array<int32_t, 11> fields{};
};

// OG-415: the Character animation ids (anim_ingame.bdae clip indices) the melee AI reaches, with their clip names.
struct CityMeleeClipName {
    int32_t id;
    const char* name;
};
inline constexpr CityMeleeClipName cityMeleeClipNames[] = {
    // Character::getSpecificAnimation 0x2f1a31 context 1 (NPC::Load unknown72[1]): 165 -> 36, 188 -> 39, 202 -> 40.
    {36, "civil_man_idle"}, {39, "civil_man_run"}, {40, "civil_man_walk"},
    // OG-439: 212 -> 41, the clip NPC::Stop 0x2fd821 (Character::Stop 0x2f1d3d) selects at a run's arrival.
    {41, "civil_man_walk_to_idle"},
    {83, "combat_hand_flinch_00"}, {84, "combat_hand_flinch_01"}, {85, "combat_hand_flinch_02"},
    {86, "combat_hand_flinch_03_to_hurt"}, {89, "combat_hand_idle"}, {90, "combat_hand_kick_01"},
    {91, "combat_hand_kick_02"}, {92, "combat_hand_leftpunch"}, {93, "combat_hand_righthook"},
    {94, "combat_hand_rightpunch"}, {95, "combat_hand_rightuppercut"},
    // OG-457: Character::goFromCombatToIdle 0x2f27c9 selects 96 from 89 (anim_ingame clip 96).
    {96, "combat_hand_to_idle"}, {143, "idle_to_combat_hand"},
    {144, "idle_to_combat_hand_rightpunch"}, {162, "move_hurt_flinch"}, {164, "move_hurt_to_idle"},
    {165, "move_idle"}, {175, "move_idle_to_dead"}, {188, "move_run"}, {202, "move_walk"},
    // OG-422: the armed NPC's one-handed gun clips (Beretta, weapon type 1, a non-cop NPC): goToCombatIdle 50,
    // ready 140, shoot 53 (type 5's 52), the reload 51 and the return to idle 54.
    {50, "combat_gun_1handed_idle"}, {51, "combat_gun_1handed_reload"}, {52, "combat_gun_1handed_shoot2"},
    {53, "combat_gun_1handed_shoot"}, {54, "combat_gun_1handed_to_idle"}, {140, "idle_to_combat_gun_1handed"},
    // OG-498: the dual guns' clips (weapon types 2 / 6): goToCombatIdle 59, ready 142, shoot 62 (type 6's 61), the
    // reload 60 and the return to idle 63; the two-handed guns' (types 3 / 4, the rifle low pose): goToCombatIdle 73,
    // ready 146, shoot 78 (type 4's 77), the reload 76 (type 4's 75) and the return to idle 80; and
    // getSpecificAnimation 0x2f1a31's two-handed idle 166 (request 165) and run 189 (request 188), which a two-handed
    // weapon (Weapon::isTwoHanded 0x330391) gives the player's own idle and run.
    {59, "combat_gun_duals_idle"}, {60, "combat_gun_duals_reload"}, {61, "combat_gun_duals_shoot2"},
    {62, "combat_gun_duals_shoot"}, {63, "combat_gun_duals_to_idle"}, {142, "idle_to_combat_gun_duals"},
    {73, "combat_gun_rifle_low_idle"}, {75, "combat_gun_rifle_low_reload2"}, {76, "combat_gun_rifle_low_reload"},
    {77, "combat_gun_rifle_low_shoot2"}, {78, "combat_gun_rifle_low_shoot"}, {80, "combat_gun_rifle_low_to_idle"},
    {146, "idle_to_combat_rifle_low"}, {166, "move_idle_armed2handed"}, {189, "move_run_armed2handed"},
    // OG-504: the sniper's (weapon type 8, the rifle high pose): Character::goToCombatIdle 0x2f2581's 64 (the
    // CControlManager::enterSniping pose), setReloadAnimation's 68, Character::goFromCombatToIdle 0x2f27c9's 71
    // (exitSniping) and Character::ready 0x2f26ad's 145 (anim_ingame's ids: 67 is the RPG's
    // combat_gun_rifle_hi_reload2, 68 the sniper's combat_gun_rifle_hi_reload).
    {64, "combat_gun_rifle_hi_idle"}, {68, "combat_gun_rifle_hi_reload"}, {71, "combat_gun_rifle_hi_to_idle"},
    {145, "idle_to_combat_rifle_hi"},
    // OG-487: Character::hitByCar 0x2f6299's clips by the impact direction (the jump table at 0x2f62e2, vt+0xa0
    // setAnimation 0x2f62f2..0x2f644a: 0 / 1 19, 2 18, 3 17, 6 / 7 20, 4 / 5 21) for the player (PlayerTest, OG-485's car
    // hit), the payphone attacker and the fight NPCs.
    {17, "car_hit_back01"}, {18, "car_hit_back02"}, {19, "car_hit_front"}, {20, "car_hit_left"}, {21, "car_hit_right"}};
// OG-489: the clips a SpawnPoint pedestrian's own NPC code selects on CityRender's path (CityActor::combatClips of a
// tag-5 spawn metatype): Character::hitByCar 0x2f6299's 17..21, Character::shooted 0x2f6b31's 84 / 85 (162 while down),
// Character::die 0x2f2d95's 175 (86 with +236 0x08000000), NPC::Update's 164 get-up and switchCombatAnimation's idle
// after it (getSpecificAnimation(165): context 1 36, context 2 42, context 0 165). OG-501: NPC::flee 0x2fea79's
// Character::runToLocation 0x2f3fa5 run (getSpecificAnimation(188): context 1 39, context 2 44, context 0 188).
inline constexpr CityMeleeClipName cityPedestrianClipNames[] = {
    {17, "car_hit_back01"}, {18, "car_hit_back02"}, {19, "car_hit_front"}, {20, "car_hit_left"}, {21, "car_hit_right"},
    {36, "civil_man_idle"}, {39, "civil_man_run"}, {42, "civil_woman_idle"}, {44, "civil_woman_run"},
    {84, "combat_hand_flinch_01"}, {85, "combat_hand_flinch_02"}, {86, "combat_hand_flinch_03_to_hurt"},
    {162, "move_hurt_flinch"}, {164, "move_hurt_to_idle"}, {165, "move_idle"}, {175, "move_idle_to_dead"},
    {188, "move_run"}};
// OG-524: a cop's (NPC +428 3) Beretta clips: Character::goToCombatIdle 0x2f2581's 55 and Character::ready 0x2f26ad's 141
// for weapon type 1 and category 5 with +428 3, Character::shoot 0x2f55d1's 57 from 55, switchCombatAnimation's
// shootThen(55) at 57's end, the reload 56 and the return to idle 58 (anim_ingame clip ids).
inline constexpr CityMeleeClipName cityCopClipNames[] = {
    {55, "combat_gun_2handed_idle"}, {56, "combat_gun_2handed_reload"}, {57, "combat_gun_2handed_shoot"},
    {58, "combat_gun_2handed_to_idle"}, {141, "idle_to_combat_gun_2handed"}};
// OG-537: a police car crew NPC's car clips (a +428 3 spawn metatype: GameObjectManager::spawnNPCInVehicle 0x316331's FatCop):
// Character::initInVehicle 0x2f48b1's Vehicle::getSeatedAnimation 0x308f1d (isLowVehicle ? 25 : 24) and Character::
// getOutOfVehicle 0x2f4ead's left exit, Vehicle::getLeftExitAnimation (isLowVehicle ? 15 : 13), whose end
// (Character::switchAnimation 0x2f6af1's 13 / 15) runs Character::exitVehicle 0x2f6001. Each id is its anim_ingame clip
// index (the load checks the name there).
inline constexpr CityMeleeClipName cityCrewClipNames[] = {
    {13, "car_exit_hi_left"}, {15, "car_exit_low_left"}, {24, "car_seated_idle_hi"}, {25, "car_seated_idle_low"}};

struct CityActor {
    std::string name;
    CityScene model;
    std::array<float, 3> position;
    std::array<float, 3> rotationDegrees; // authored (OG-659: authoredPoseYaw)
    std::array<float, 3> scale;
    uint32_t startMs;
    std::vector<CityActorAnimation> animations;
    std::vector<CitySkin> skins;
    uint32_t endMs = UINT32_MAX;
    std::optional<uint32_t> radioStation;
    std::array<std::vector<CityAnimationClip>, 2> doorClips;
    std::optional<int32_t> vehicleHealth;
    int32_t vehicleMaxHealth = 0;
    bool vehicleDamageEnabled = false;
    float collisionDamageScale = 0;
    std::optional<CityVehicleCamera> vehicleCamera;
    std::optional<CityVehicleLights> lights;
    std::optional<CityVehicleSuspension> suspension;
    std::optional<unsigned> gearProfile;
    std::optional<CityVehicleDrive> drive;
    // OG-425: the Structs::Car record Vehicle::Load 0x30ff41 reads (RetailVehicle, city_vehicle_physics.h) and the
    // record's metatype index (GetMetatypeFromName of its name).
    std::optional<CityVehicleDefinition> vehicleRecord;
    std::optional<int32_t> vehicleMetatype;
    std::optional<float> v6EngineSpeedRange;
    bool payphoneOnly = false;
    std::optional<CityAnimationClip> pursuitWalk;
    std::optional<CityAnimationClip> fightIdle;
    std::optional<int32_t> npcHealth;
    std::optional<int32_t> npcFaction; // OG-181: NPC +424 (NPC::Load record offset 88)
    std::optional<CityWeaponMetatype> scriptedRangedWeapon;
    std::optional<CityAnimationClip> scriptedAim;
    std::optional<std::array<CityAnimationClip, 2>> handPunches;
    std::optional<CityActorAnimation> defeatAnimation;
    // OG-415: the NPC record NPC::Load 0x2fe6c1 reads (LevelObject +4 flags from objectFields[0]; unknown72[0..10]
    // at record offset 72 + 4 i) and the anim_ingame clips the ported melee AI selects by Character animation id
    // (CityMeleeClipNames), bound to this actor's model.
    std::optional<CityNpcRecord> npcRecord;
    std::map<int32_t, CityAnimationClip> combatClips;
    // OG-487: LevelObject::GetMetatype 0x316a51 of a placed NPC (GameObjectManager::GetMetatypeFromName 0x315a41 of its
    // name over metatypes.gmap; -1: no metatype name prefixes it), as NPC::isCop 0x2fd635 reads it (48, 49, 111, 161,
    // 162). The loader sets it for the payphone attacker and the fight actors.
    int32_t npcMetatype = -1;
};

struct CityDialogue {
    uint32_t startMs;
    uint32_t durationMs;
    std::string speaker;
    std::string text;
    int32_t portrait = -1;
};

struct CityCheckpoint {
    std::string name;
    CityScene model;
    std::array<float, 3> position;
    std::array<float, 3> rotationDegrees; // authored (OG-659: authoredPoseYaw)
    std::array<float, 3> scale;
    float radius;
    CityDialogue tutorial;
    CityDialogue nextTutorial;
    std::optional<CityAnimationClip> animation;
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

struct CityCinematicWalk {
    uint32_t startMs;
    uint32_t durationMs;
    std::string actor;
    std::array<float, 3> from;
    std::array<float, 3> to;
    std::vector<std::array<float, 3>> waypoints;
    std::string targetActor;
    // OG-420: the authored destinations (the marker, or the path's waypoints) and the locomotion clip's root
    // speed. arriveCityCinematicWalk ends the walk inside the arrival radius of the last one, so `to` and
    // `waypoints` hold the walked points, not these.
    std::vector<std::array<float, 3>> destinations;
    float speedCmPerMs = 0;
    // OG-556: what ScriptManager::moveObject 0x33f0f9 reads of the target when the walk's ActorWalkTo / ActorRunTo
    // (25 / 26) is read while blocking commands are skipped (cityCinematicWalkSkipped): GetRotation (the target's
    // authored rotation, degrees) and, for the Player's teleportTo, GetMatID / GetTriID (cityTransformationTriangle of a
    // Transformation target; targetTransformation is false for an actor target). Its position is destinations' one
    // entry. followsPath: an ActorWalkPath / ActorRunPath (34 / 35), which has no skip branch.
    std::array<float, 3> targetRotationDegrees{};
    uint16_t targetMaterial = 0, targetTriangle = 0;
    bool targetTransformation = false;
    bool followsPath = false;
};

// OG-420: the arrival radius of every scripted walk. NPC::walkToLocation 0x2fd7c5 / runToLocation 0x2fd789,
// PlayerTest::walkToLocation 0x301535 / runToLocation 0x3014ed and NPC::goToLocation (a path's waypoints) all
// call Character::setDestination 0x2f2105 with 100, which stores 100 * 100 (an int) at Character +0x78
// (PlayerTest +0x7c). NPC::Update 0x300558 and PlayerTest::Update 0x305192 end the walk on the first update
// whose XY squared distance to the destination is below (float) that word (fcmplt, strict; no z term), and
// stop the actor where it is: Stop() changes the animation and clears the velocity, never the position.
constexpr float cityCinematicArrivalRadius = 100;

// OG-420: ends a scripted walk the way the original does. From travel.from, the actor heads straight for each
// of travel.destinations in turn (Character::turnToward 0x2f3e98 every update) and leaves it for the next one
// (a path: EvNPC 1, NPC::goToNextPoint 0x2fe085) or stops (the last) once its XY distance is below
// cityCinematicArrivalRadius. At travel.speedCmPerMs the walk ends on the first millisecond whose distance is
// strictly inside the radius; a walk that starts inside it ends at once. Sets durationMs, `to` (the stop
// position) and, for a path (`path`), `waypoints` (the points where each leg ends); z follows each leg.
void arriveCityCinematicWalk(CityCinematicWalk& travel, bool path);

struct CityMissionTitle {
    uint32_t id;
    std::string sprite;
    uint32_t animation;
    std::string text;
    int32_t cashReward;
    std::string completionText;
};

struct CityMissionCinematic {
    std::vector<CityCameraMove> cameras;
    std::vector<CityFade> fades;
    std::vector<CityDialogue> dialogue;
    std::vector<CityAudioCue> audio;
    std::vector<CityCinematicPlacement> placements;
    std::map<std::string, int32_t, std::less<>> npcWeapons;
    std::vector<std::vector<uint8_t>> killTags;
    // OG-496: the scene's LimitToWeapon (80, Script::executeCommand 0x33a67c: CHudManager::limitToWeapon(weapon)
    // 0x323cdd) and release (81, 0x33a64c: limitToWeapon(-1) when WeaponManager::getWeaponLimitedTo 0x3311d1 is not -1)
    // commands, at their scene time (weapon -1 for a release), each with its retail script and command index.
    // pathWaits / stopWaits count the waits read before it (bindCityPathWaits / bindCityStopWaits delay it by those
    // waits' extra time). atEnd: a command after the scene's last one that Script::executeCommand runs in the same
    // command run (before the next world wait), so as the scene ends.
    struct WeaponLimit {
        uint32_t timeMs = 0;
        int32_t weapon = -1;
        uint32_t script = 0, command = 0;
        size_t pathWaits = 0, stopWaits = 0;
        bool atEnd = false;
    };
    std::vector<WeaponLimit> weaponLimits;
    // OG-505: the scene's CinematicStart (15, Script::executeCommand 0x33b614: MenuManager::popTo, then
    // ScriptManager::setState(1) at 0x33bd84; 2 when blocking commands are skipped) and CinematicEnd (16, 0x33b3e6:
    // setState(3) at 0x33c16c when +16 is 2) at their scene time, wherever the scene reads them (a child script's
    // PlayScript included). pathWaits / stopWaits count the waits read before each (bindCityPathWaits /
    // bindCityStopWaits delay it as they delay a weapon limit). Unset: the scene's commands hold no such command.
    struct CinematicCommand {
        uint32_t timeMs = 0;
        size_t pathWaits = 0, stopWaits = 0;
    };
    std::optional<CinematicCommand> cinematicStart, cinematicEnd;
    std::map<std::string, std::vector<CityActorAnimation>> actorAnimations;
    struct Motion {
        CityCinematicWalk travel;
        CityAnimationClip clip;
    };
    std::vector<Motion> motions;
    struct VehicleDrive {
        uint32_t startMs;
        std::string actor;
        std::array<float, 3> destination;
        float speedCmPerMs;
        // OG-556: the target marker's authored rotation (degrees), moveObject's SetRotation for a skipped drive.
        std::array<float, 3> targetRotationDegrees{};
    };
    std::vector<VehicleDrive> vehicleDrives;
    std::vector<std::pair<uint32_t, std::string>> deferredDisables;
    // OG-409: the world waits a timeline scene holds (script 25's tail, 98-113).
    // - WaitPathEnded (49, Script::executeCommand 0x33ab38) blocks until the actor's path ends
    //   (waypoint >= path size). timeMs is the wait's time as read; motions / fades / audio /
    //   tutorials count the entries read before it. bindCityPathWaits delays every later entry by the
    //   rest of the path motion, so the scene's commands after the wait start when the path ends.
    // - blocking ShowTutorial (112, 0x339dbc): with tutorials enabled, setTutorialIds(text, title) and
    //   StateMachine::pushState<GSBlockingTutorial> 0x3391f1, which holds the world until a press
    //   dismisses it. The caption is the two sheet strings.
    struct PathWait {
        uint32_t timeMs;
        std::string actor;
        size_t motions, fades, audio, tutorials;
    };
    std::vector<PathWait> pathWaits;
    // OG-413: WaitForStop (5, Script::executeCommand 0x33b6be) blocks until the named object has stopped:
    // the player (playerFlags & 0xfe clear), a Character (+0xec & 0xfe clear), an NPC (+0x164 & 0x4000,
    // which NPC::walkToLocation 0x2fd7c5 clears and NPC::Update sets at 0x300848 when the walk ends) or a
    // vehicle (speed 0). timeMs is the wait's time as read; motions counts the motions read before it;
    // entryAtTime is set when a command other than Wait (57) or another WaitForStop follows it at the
    // same time (OG-416: those entries are counted in `after` and move with the wait). bindCityStopWaits
    // delays every later timed entry to the end of the actor's walk.
    struct StopWait {
        uint32_t timeMs;
        std::string actor;
        size_t motions;
        bool entryAtTime = false;
        // OG-416: the retail script and command index of the WaitForStop (a child script's own when the
        // scene plays it through PlayScript).
        uint32_t script = 0, command = 0;
        // OG-416: the timed entries read after the wait at its own time, by kind (animations by actor);
        // bindCityStopWaits moves them with the wait. Motions read after it are found by `motions`.
        struct AtTime {
            uint32_t cameras = 0, fades = 0, dialogue = 0, audio = 0, placements = 0, drives = 0, disables = 0,
                     tutorials = 0, followCamera = 0, missionOver = 0;
            std::map<std::string, uint32_t, std::less<>> animations;
        };
        AtTime after;
    };
    std::vector<StopWait> stopWaits;
    struct BlockingTutorial {
        uint32_t timeMs;
        uint32_t title, text;
        CityDialogue caption;
    };
    std::vector<BlockingTutorial> blockingTutorials;
    uint32_t durationMs = 0;
    uint32_t nextScript = 0;
    std::optional<uint32_t> followCameraMs, missionOverMs;
    uint32_t followCameraTransitionMs = 0;
    // OG-180: the scene's entrance in its retail script, derived at load from the command where the
    // loader starts the scene (city_assets CityScriptMap::sceneEntrance). The window runs from the
    // world wait that triggers the scene (WaitCheckpoint, WaitKilled, the tagged-kill wait 91,
    // WaitEscape, the race-end wait 104, ...; or a cinematic end, 16) to the scene's first Dialog
    // (56), MoveTo(Player) (24) or world wait at or after the scene's start. firstCommand /
    // lastCommand are its inclusive command indices, startCommand the scene's first command.
    // playerGetsOut: an ActorGetOut (39) of the Player in it (Script::executeCommand 0x33af0c:
    // PlayerTest::stopDriving 0x304700); playerStopped: a StopObject (99) of the Player in it
    // (0x33a280: LevelObject::Stop through vtable +0x70, PlayerTest::Stop 0x301a3c).
    // OG-540: the command indices of the window's CinematicStart (15), StopObject(Player) (99) and
    // FadeOut (42). Script::execute 0x33cf54 runs a window's commands in order and stops at the 15
    // (case 15 returns 0 until ScriptManager +16 is 2, 0x33b62c): a StopObject or FadeOut after it
    // waits for the bars span (cityCinematicStartBeforeEntrance).
    struct ScriptEntrance {
        uint32_t script = 0, firstCommand = 0, startCommand = 0, lastCommand = 0;
        bool playerGetsOut = false, playerStopped = false;
        std::optional<uint32_t> cinematicStartCommand, playerStopCommand, fadeOutCommand;
    };
    std::optional<ScriptEntrance> entrance;
};

struct CityPostFightScene : CityMissionCinematic {
    struct WeaponShopItem {
        uint32_t price, category, index, labelId;
        std::string_view key;
        uint32_t flags;
        std::string label;
    };
    std::optional<uint32_t> unlockedScript;
    struct MissionCheckpoint {
        CityCheckpoint marker;
        std::vector<uint8_t> payload;
        uint32_t fadeMs;
        CityMissionTitle title;
        CityMissionCinematic cinematic;
        std::string vehicleObjective;
        std::string targetVehicle;
        std::vector<uint8_t> vehicleEntryWait;
        std::vector<uint8_t> vehicleRouteDelay;
        std::vector<uint8_t> vehicleTutorialCommand;
        std::vector<uint8_t> vehicleProtectionCommand;
        CityDialogue vehicleTutorial{};
        std::vector<uint8_t> vehicleCheckpointWait;
        std::optional<CityCheckpoint> vehicleCheckpoint;
        CityMissionCinematic pierCinematic;
        std::string weaponShopObjective;
        std::vector<uint8_t> weaponShopDriveWait;
        std::optional<CityCheckpoint> weaponShopDriveCheckpoint;
        CityMissionCinematic weaponShopCinematic;
        std::optional<CityCheckpoint> weaponShopApproach;
        std::vector<uint8_t> weaponShopApproachWait;
        std::string weaponShopEntrance;
        std::optional<CityCheckpoint> weaponShopEntranceMarker;
        std::vector<uint8_t> weaponShopUnlock;
        std::vector<uint8_t> weaponShopHudBlink; // OG-404: script 18 145 HudHighlight (111)
        std::vector<uint8_t> weaponShopTutorialCommand;
        std::vector<uint8_t> weaponShopEntranceWait;
        CityDialogue weaponShopTutorial{};
        std::vector<WeaponShopItem> weaponShopInventory;
        std::string returnToHummerObjective, returnToLcObjective;
        std::vector<uint8_t> returnToHummerWait, returnToLcWait;
        std::optional<CityCheckpoint> returnToLcCheckpoint;
        uint32_t returnToLcFadeMs = 0, returnToLcWaitMs = 0;
        CityMissionCinematic lcClosingCinematic;
        std::optional<uint32_t> lcUnlockedScript;
        std::optional<CityMissionTitle> postLcTitle;
        std::vector<uint8_t> postLcCheckpointWait;
        uint32_t postLcFadeMs = 0;
        CityMissionCinematic postLcIntro;
        std::string postLcDriveObjective;
        std::vector<uint8_t> postLcVehicleWait, postLcVehicleProtection, postLcDriveWait;
        std::optional<CityCheckpoint> postLcDriveCheckpoint;
        uint32_t postLcArrivalFadeMs = 0;
        CityMissionCinematic postLcAmbush;
        std::string postLcAmbushObjective;
        CityMissionCinematic postLcTail;
        CityMissionCinematic postLcConfrontation;
        std::string postLcConfrontationObjective;
        std::array<std::optional<CityCheckpoint>, 3> postLcWalkCheckpoints;
        std::array<std::vector<uint8_t>, 3> postLcWalkWaits;
        CityMissionCinematic postLcPhone;
        CityMissionCinematic postLcFightIntro;
        std::string postLcFightObjective;
        std::optional<uint32_t> locoUnlockedScript;
        std::vector<uint8_t> locoNextCheckpointWait;
        uint32_t locoNextFadeMs = 0;
        std::optional<CityMissionTitle> locoNextTitle;
        CityMissionCinematic locoNextIntro;
        std::string locoNextObjective;
        CityMissionCinematic locoCooperIntro;
        std::string locoCooperObjective;
        std::optional<CityCinematicPlacement> cooperDriverPlacement;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> cooperEscapeCommands;
        std::optional<uint32_t> cooperUnlockedScript;
        std::vector<uint8_t> cooperNextCheckpointWait;
        uint32_t cooperNextFadeMs = 0;
        std::optional<CityMissionTitle> cooperNextTitle;
        CityMissionCinematic cooperNextIntro;
        std::string cooperNextDriveObjective;
        std::optional<CityCheckpoint> cooperNextDriveCheckpoint;
        uint32_t cooperNextArrivalFadeMs = 0;
        CityMissionCinematic cooperNextArrival;
        std::string cooperNextFightObjective;
        CityMissionCinematic cooperNextClosing;
        std::optional<uint32_t> brawlUnlockedScript;
        std::vector<uint8_t> brawlNextCheckpointWait;
        uint32_t brawlNextFadeMs = 0;
        std::optional<CityMissionTitle> brawlNextTitle;
        CityMissionCinematic brawlNextIntro;
        std::string brawlNextObjective;
        std::optional<CityCheckpoint> basketballCheckpoint;
        std::vector<uint8_t> basketballWait;
        CityMissionCinematic basketballArrival;
        CityMissionCinematic basketballClosing;
        uint32_t basketballTutorialHideMs = 0;
        uint32_t basketballMissionOverMs = 0;
        std::optional<uint32_t> basketballUnlockedScript;
        std::vector<uint8_t> postBasketballCheckpointWait;
        uint32_t postBasketballFadeMs = 0;
        std::optional<CityMissionTitle> postBasketballTitle;
        CityMissionCinematic postBasketballIntro;
        std::string postBasketballObjective;
        std::optional<CityCheckpoint> postBasketballDestination;
        std::vector<uint8_t> postBasketballDestinationWait;
        std::string postBasketballVehicle;
        std::vector<CityCinematicPlacement> postBasketballApproach;
        CityMissionCinematic postBasketballAmbush;
        std::vector<std::string> postBasketballAmbushTargets;
        std::string postBasketballAmbushObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> postBasketballEscapeCommands;
        std::string postBasketballEscapeMarker;
        std::array<float, 3> postBasketballEscapePosition{};
        uint32_t postBasketballBriefingFadeMs = 0;
        CityMissionCinematic postBasketballBriefing;
        std::string repairDriveObjective;
        std::optional<CityCheckpoint> repairDriveCheckpoint;
        std::vector<uint8_t> repairDriveWait;
        CityMissionCinematic repairArrival;
        CityDialogue repairTutorial;
        std::optional<CityCheckpoint> repairShopApproach, repairShopEntrance;
        std::string repairPaymentPrompt;
        int32_t repairPriceAtZeroHealth = 0;
        std::string deliveryObjective;
        std::optional<CityCheckpoint> deliveryCheckpoint;
        std::vector<uint8_t> deliveryWait;
        CityMissionCinematic deliveryClosing;
        std::vector<uint32_t> deliveryUnlockedScripts;
        std::optional<CityCheckpoint> elToroCheckpoint;
        std::vector<uint8_t> elToroCheckpointWait;
        uint32_t elToroFadeMs = 0;
        std::optional<CityMissionTitle> elToroTitle;
        CityMissionCinematic elToroIntro;
        std::string elToroObjective;
        std::optional<CityCheckpoint> elToroDestination;
        std::vector<uint8_t> elToroDestinationWait;
        CityMissionCinematic elToroArrival;
        std::string elToroFightObjective;
        std::vector<std::string> elToroFightTargets;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> elToroFightCommands;
        CityMissionCinematic elToroInterlude;
        std::vector<std::string> elToroSecondFightTargets;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> elToroSecondFightCommands;
        CityMissionCinematic elToroDeparture;
        std::string elToroDriveObjective;
        std::optional<CityCheckpoint> elToroDriveCheckpoint;
        std::vector<uint8_t> elToroDriveWait, elToroCooperProtection;
        std::optional<std::array<CityVehicleCharacterClips, 2>> elToroCooperClips;
        std::optional<CityAnimationClip> elToroCooperSeated;
        uint32_t elToroClosingFadeMs = 0;
        CityMissionCinematic elToroClosing;
        std::optional<uint32_t> elToroUnlockedScript;
        std::vector<uint8_t> vanEntranceWait;
        uint32_t vanEntranceFadeMs = 0;
        std::optional<CityMissionTitle> vanMissionTitle;
        CityMissionCinematic vanMissionIntro;
        std::string vanMissionObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> vanAcquisitionCommands;
        std::optional<std::array<CityVehicleCharacterClips, 2>> vanVehicleClips;
        std::optional<CityAnimationClip> vanVehicleSeated;
        CityMissionCinematic vanBriefing;
        std::string vanDriveObjective;
        std::optional<CityCheckpoint> vanDriveCheckpoint;
        std::vector<uint8_t> vanDriveWait;
        uint32_t vanArrivalFadeMs = 0;
        CityMissionCinematic vanArrival, vanReentryBriefing;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> vanReentryCommands;
        std::optional<CityCheckpoint> vanSecondDriveCheckpoint;
        std::vector<uint8_t> vanSecondDriveWait;
        uint32_t vanSecondArrivalFadeMs = 0;
        CityMissionCinematic vanSecondArrival;
        std::string vanProtectObjective;
        CityMissionCinematic vanProtectionApproach;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> vanProtectionCommands;
        CityMissionCinematic vanHandshake, vanHandshakeBriefing;
        std::optional<uint32_t> vanHandshakeEntryMs;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> vanHandshakeCommands;
        std::optional<CityCheckpoint> vanThirdDriveCheckpoint;
        std::vector<uint8_t> vanThirdDriveWait;
        uint32_t vanThirdArrivalFadeMs = 0;
        CityMissionCinematic vanThirdArrival, vanPoliceReveal;
        std::string vanPoliceWaitObjective, vanPoliceObjective;
        std::vector<uint8_t> vanPoliceWait;
        std::optional<int32_t> vanPoliceWantedLevel;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> vanPoliceEscapeCommands;
        std::string vanLosePoliceObjective, vanEscapeClearedObjective, vanFourthDriveObjective;
        uint32_t vanEscapeClearedObjectiveId = 0;
        CityMissionCinematic vanEscapeDebrief;
        std::optional<CityCheckpoint> vanFourthDriveCheckpoint;
        std::vector<uint8_t> vanFourthDriveWait, vanFinalEntryWait;
        uint32_t vanFourthArrivalFadeMs = 0;
        CityMissionCinematic vanFourthArrival;
        std::string vanFinalEntryObjective;
        uint32_t vanClosingFadeMs = 0;
        CityMissionCinematic vanClosing;
        uint32_t vanUnlockedScript = 0;
        std::vector<uint8_t> vanUnlockedWait;
        uint32_t script19EntranceFadeMs = 0;
        std::optional<CityMissionTitle> script19Title;
        CityMissionCinematic script19Intro, script19Arrival;
        uint32_t script19ArrivalFadeMs = 0, script19ArrivalWaitMs = 0;
        std::string script19FightObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script19FightCommands;
        uint32_t script19InterludeFadeMs = 0;
        CityMissionCinematic script19Interlude, script19SecondDebrief;
        std::vector<CityCinematicPlacement> script19SecondFightPlacements;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script19SecondFightCommands;
        uint32_t script19SecondFightFadeMs = 0;
        std::vector<CityCinematicPlacement> script19ThirdFightPlacements;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script19ThirdFightCommands;
        std::optional<CityCheckpoint> script19ReturnCheckpoint;
        std::string script19ReturnObjective;
        CityMissionCinematic script19Closing;
        uint32_t script19ClosingFadeMs = 0, script19ClosingWaitMs = 0, script19MissionOverMs = 0;
        uint32_t script19UnlockedScript = 0;
        std::vector<uint8_t> script19UnlockedWait;
        uint32_t script20EntranceFadeMs = 0;
        std::optional<CityMissionTitle> script20Title;
        CityMissionCinematic script20Intro, script20Arrival, script20Interlude, script20Retreat, script20Closing;
        uint32_t script20UnlockedScript = 0;
        std::optional<CityCheckpoint> script32Checkpoint;
        std::string script32Objective;
        std::vector<uint8_t> script32CheckpointWait;
        uint32_t script32EntranceFadeMs = 0;
        CityMissionCinematic script32Intro;
        uint32_t script32UnlockedScript = 0;
        std::optional<CityCheckpoint> script33Checkpoint, script33DriveCheckpoint;
        std::vector<uint8_t> script33CheckpointWait;
        uint32_t script33EntranceFadeMs = 0;
        std::optional<CityMissionTitle> script33Title;
        CityMissionCinematic script33Intro, script33RaceIntro, script33Closing;
        std::array<uint32_t, 2> script33UnlockedScripts{};
        std::array<std::optional<CityCheckpoint>, 2> script33UnlockedCheckpoints;
        std::vector<uint8_t> script36EntranceWait, script36TravelWait;
        uint32_t script36EntranceFadeMs = 0, script36ArrivalFadeMs = 0;
        std::optional<CityMissionTitle> script36Title;
        CityMissionCinematic script36Intro, script36Arrival, script36Debrief, script36Reinforcements, script36Closing;
        uint32_t script36ClosingFadeMs = 0, script36UnlockedScript = 0;
        std::optional<CityCheckpoint> script37Checkpoint;
        std::string script36PickupObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script36PickupCommands;
        std::optional<CityAnimationClip> pickupSeated;
        std::optional<std::array<CityVehicleCharacterClips, 2>> pickupClips;
        std::optional<CityCheckpoint> script36TravelCheckpoint;
        std::string script36TravelObjective, script36FightObjective, script36SecondFightObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script36FightCommands, script36SecondFightCommands;
        uint32_t script33RaceFadeMs = 0;
        std::optional<CityCheckpoint> script33RaceMarker;
        std::vector<std::array<float, 3>> script33RaceCourse, script33RivalPath;
        std::string script33Rival;
        int32_t script33RivalSpeedKmh = 0;
        std::string script33EntryObjective, script33DriveObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script33DriveCommands;
        std::optional<CityAnimationClip> lincolnSeated;
        std::optional<std::array<CityVehicleCharacterClips, 2>> lincolnClips;
        uint32_t script20ArrivalFadeMs = 0;
        std::string script20DriveObjective, script20FightObjective, script20RetreatObjective;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script20FightCommands, script20SecondFightCommands, script20RetreatCommands;
        std::optional<CityCheckpoint> script20DriveCheckpoint;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script20DriveCommands;
        std::string script19VehicleObjective, script19DriveObjective;
        std::optional<CityCheckpoint> script19DriveCheckpoint;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> script19DriveCommands;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> postBasketballVehicleCommands;
        std::optional<std::array<CityVehicleCharacterClips, 2>> postBasketballVehicleClips;
        std::optional<CityAnimationClip> postBasketballVehicleSeated;
        std::string basketballFightObjective;
        CityDialogue basketballTutorial;
        std::vector<std::string> basketballFightTargets;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> basketballFightCommands;
        std::vector<std::string> cooperFightTargets;
        // OG-438: the NPCs script 27's C2M501 arrival enables (21) and leaves enabled at its end whose faction (NPC +424,
        // NPC::Load) is 1 or 2 and that are not kill targets: opcode 46 (75) sends them into the fight too (LC_00 and
        // Juan_00, faction 1, Fists), in the scene's placement order.
        std::vector<std::string> cooperFightAllies;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> cooperFightCommands;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> cooperNextDriveCommands;
        std::optional<CityCinematicPlacement> locoGuardPlacement;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> locoGuardCommands;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> postLcFightCommands;
        // OG-422: script 25 228 / 229 NPCWeapon(Loco_00 / Loco_01, 0) (0x33a616), before the fight's commands.
        std::map<std::string, int32_t, std::less<>> postLcFightWeapons;
        std::vector<std::pair<uint32_t, std::vector<uint8_t>>> postLcTailConditions;
        std::optional<std::array<CityVehicleCharacterClips, 2>> vehicleCharacterClips;
        std::optional<CityAnimationClip> vehicleSeated;
    };
    std::optional<MissionCheckpoint> nextCheckpoint;
};

// OG-430: what a route script restarts at when Script::rewind 0x3399f1 resets it to command 0 (or when the route's
// UnlockScript starts it): the entrance WaitCheckpoint read from that script's own first commands (script 32's is
// command 1, after its MissionObjective 66, which CityRender derives from script32Unlocked). The scripts are named by
// the ids the route's UnlockScript (3) commands carry. Returns nullopt for a script the route does not unlock (the
// caller fails loudly), and a null wait for a route script whose commands CityRender does not run: script 36's
// UnlockScript(37) and script 33's parallel UnlockScript(43) (only their markers are drawn).
std::optional<const std::vector<uint8_t>*> cityRouteScriptEntranceWait(const CityPostFightScene::MissionCheckpoint& route,
                                                                        uint32_t script);

struct CityPayphoneRoute {
    CityCheckpoint destination;
    std::array<float, 3> departure;
    float departureRadius;
    uint32_t departureDelayMs;
    bool clearConditionsOnDeparture = false;
    std::vector<CityCameraMove> cinematicCameras;
    std::vector<CityFade> cinematicFades;
    std::vector<CityDialogue> cinematicDialogue;
    std::vector<CityAudioCue> cinematicAudio;
    uint32_t cinematicDurationMs = 0;
    std::vector<CityCinematicPlacement> cinematicPlacements;
    std::vector<CityActorAnimation> playerAnimations;
    std::optional<CityCinematicWalk> walk;
    uint32_t gameplayFadeMs = 0;
    std::string gameplayObjective;
    CityDialogue gameplayTutorial{};
    std::vector<uint8_t> blinkCommandPayload; // OG-404 review: script 17 103 HudHighlight (111)
    std::vector<uint8_t> lockCommandPayload;
    std::vector<uint8_t> attackCommandPayload;
    std::vector<uint8_t> killedCommandPayload;
    std::vector<uint8_t> disableCommandPayload;
    float handRangeCm = 0;
    int32_t handDamage = 0;
    int32_t handConeDegrees = 0; // OG-415: the Fists metatype cone (Weapon +0x44)
    // OG-422: the weapon metatypes (metatypes.gmap type-4 records by metatype id) WeaponManager::createWeapon
    // 0x33172d builds an NPC's weapon from (weapon type -> metatype {50, 8, 41, 0, 128, 155, 42, 123, 130, 11}),
    // and per metatype id the gun model's flash_dummy_gun-node (the node Weapon::loadWeaponFlash 0x3305c9 parents
    // the muzzle flash to; Weapon::shoot's PlayBulletTrace start is its absolute position) and whether the muzzle
    // flash scene has an animator (getAnimators 0x272915: the timeline drawMuzzleFlash restarts).
    struct WeaponModel {
        std::optional<CityNode> flashDummy;
        bool muzzleTimeline = false;
    };
    std::map<uint32_t, CityWeaponMetatype> weaponMetatypes;
    std::map<uint32_t, WeaponModel> weaponModels;
    // OG-422: script 17's NPCWeapon (82, 0x33a616) before its ActorAttack: NPC::SetWeapon 0x2fda11 (+392) and
    // NPC::equipWeapon(false, false) on the payphone attacker.
    std::map<std::string, int32_t, std::less<>> npcWeapons;
    CityPostFightScene postFight;
    // OG-505: script 17's CinematicStart (15, 0x33b614) and CinematicEnd (16, 0x33b3e6: the cinematic's leave) at
    // payphone cinematic time (set at load; the payphone cinematic reads exactly one of each).
    uint32_t cinematicStartMs = 0, cinematicEndMs = 0;
};

struct CityHighlight {
    CityScene model;
    CityAnimationClip animation;
    int32_t icon;
};

std::optional<float> cityTriangleHeight(const std::array<float, 3>& a, const std::array<float, 3>& b,
                                        const std::array<float, 3>& c, const std::array<float, 3>& position);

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

struct CityOpening {
    using MissionTitle = CityMissionTitle;
    struct VehicleProtection {
        uint32_t startMs;
        std::string target;
        int32_t failureCause;
        std::string failureTitle;  // 0x304d (RetailGSFailure::missionCaption)
        std::string deathTitle;    // OG-458: 0x305a (RetailGSFailure::deathCaption)
        std::string arrestTitle;   // OG-458: 0x305d (RetailGSFailure::arrestCaption)
        std::string failurePrompt;
    };
    size_t district = 0;
    std::vector<CityCameraMove> cameras;
    std::map<std::string, CityCamera> namedCameras;
    std::vector<CityFade> fades;
    std::vector<CityAudioCue> audio;
    std::vector<CityActor> actors;
    std::vector<CityDialogue> dialogue;
    uint32_t durationMs = 0;
    uint32_t handoffMs = 0;
    uint32_t startupScript = 0;
    std::optional<MissionTitle> missionTitle;
    uint32_t nextScript = 0;
    std::optional<uint32_t> followCameraMs;
    uint32_t followCameraBlendMs = 0;
    std::optional<uint32_t> movementMs;
    std::optional<CityCheckpoint> checkpoint;
    std::optional<size_t> vehicleActor;
    std::optional<CityHighlight> vehicleObjective;
    std::optional<VehicleProtection> vehicleProtection;
    std::optional<std::array<CityVehicleCharacterClips, 2>> vehicleCharacterClips;
    std::optional<CityAnimationClip> vehicleSeated;
    std::optional<CityPayphoneRoute> payphone;
    CityScene heightMap;
    CityNavigation navigation;
    CityAnimationClip walk;
    float walkSpeed = 0;  // Cinematic walking, centimeters per second.
    CityAnimationClip run;
    float runSpeed = 0;   // Interactive full-stick locomotion, centimeters per second.
};

class CityAnimationLibraries;
// OG-389: each highlight's AUTO_SceneAnims_Range clip is cut from the load's one decoded library of its
// scene (CityAnimationLibraries), not from a second decode of the scene.
std::vector<CityHighlight> loadCityHighlights(FileSystemBase& assets, CityAnimationLibraries& libraries);
CityAssets loadCityAssets(FileSystemBase& assets);
struct CityMissionStart {
    uint32_t script, command, mission;
};
enum class CityMissionConditionType : uint32_t {
    protectNpc = 69, protectCar = 70, stayWithin = 71, beQuick = 73, stayBetween = 100, photographQuickly = 117
};
struct CityMissionConditionCommand {
    uint32_t script, command;
    CityMissionConditionType type;
    std::string target;
    int32_t argument;
    int32_t warningText = -1;
    int32_t minimumDistanceCm = 0;
};
struct CityScriptInventory {
    size_t scripts = 0, commands = 0, opcodes = 0, links = 0;
    std::vector<uint32_t> chapterStarts;
    std::vector<CityMissionStart> missionStarts;
    std::vector<CityMissionConditionCommand> conditions;
};
struct CityScriptCommand {
    uint32_t opcode;
    std::vector<uint8_t> payload;
};
using CityScriptProgram = std::vector<std::vector<CityScriptCommand>>;
std::optional<CityMissionConditionCommand> decodeCityMissionCondition(const CityScriptCommand& command);
uint32_t decodeCityMissionObjective(const CityScriptCommand& command);
CityAudioCue decodeCityScriptAudio(const CityScriptCommand& command);
struct CityScriptCamera {
    std::optional<std::string> scene;
    int32_t transitionMs;
};
CityScriptCamera decodeCityScriptCamera(const CityScriptCommand& command);
CityFade decodeCityScriptFade(const CityScriptCommand& command);
struct CityScriptTutorial {
    uint32_t title, text;
};
CityScriptTutorial decodeCityScriptTutorial(const CityScriptCommand& command);
enum class CityScriptActorAction { enable, disable, moveTo };
struct CityScriptActorPlacement {
    CityScriptActorAction action;
    std::string actor;
    std::string marker;
};
CityScriptActorPlacement decodeCityScriptActorPlacement(const CityScriptCommand& command);
struct CityScriptActorMovement {
    enum class Action { walkTo, runTo, runPath, walkPath };
    Action action;
    std::string actor;
    std::string target;
};
CityScriptActorMovement decodeCityScriptActorMovement(const CityScriptCommand& command);
struct CityScriptActorAnimation {
    std::string actor;
    std::string first;
    std::optional<std::string> loop;
};
CityScriptActorAnimation decodeCityScriptActorAnimation(const CityScriptCommand& command);
struct CityScriptDialogue {
    int32_t durationMs;
    int32_t speaker;
    uint32_t textId;
};
CityScriptDialogue decodeCityScriptDialogue(const CityScriptCommand& command);
struct CityScriptCheckpoint {
    std::string object;
    std::optional<std::string> vehicle;
};
CityScriptCheckpoint decodeCityScriptCheckpoint(const CityScriptCommand& command);
struct CityWaitEscape {
    std::string target;
    int32_t distanceCm;
};
CityWaitEscape decodeCityWaitEscape(const CityScriptCommand& command);
std::string decodeCityWaitStolen(const CityScriptCommand& command);
std::string decodeCityWaitForStop(const CityScriptCommand& command); // opcode 5
std::string decodeCityStopObject(const CityScriptCommand& command);  // opcode 99 (LevelObject::Stop)
std::string decodeCityKillTarget(const CityScriptCommand& command);
std::string decodeCityFightSideActor(const CityScriptCommand& command);
std::string decodeCityWaitKilled(const CityScriptCommand& command);
std::string decodeCityWaitForLock(const CityScriptCommand& command);
std::string decodeCityDeferredDisable(const CityScriptCommand& command);
std::string decodeCityShopLock(const CityScriptCommand& command);
struct CityActorAttack {
    std::string attacker;
    std::string target;
};
CityActorAttack decodeCityActorAttack(const CityScriptCommand& command);
std::string decodeCityExplodeVehicle(const CityScriptCommand& command);
CityScriptProgram loadCityScriptProgram(FileSystemBase& assets);
CityScriptInventory auditCityScripts(FileSystemBase& assets);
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
std::vector<CityVehicleDefinition> loadCityVehicleMetatypes(FileSystemBase& assets);
// OG-389: the opening's actor / player / checkpoint / highlight clips are cut from `libraries`, the
// load's one decoded owner per resource (anim_ingame.bdae: retailActorAnimationResource), which the
// caller shares with the load's other consumers (loadCitySpawnActors, loadCitySpawnCars).
CityOpening loadCityOpening(FileSystemBase& assets, const CityAssets& city, RetailLanguage language,
                            CityAnimationLibraries& libraries);
void validateBresContainer(FileSystemBase& assets, const std::string& path);
CityScene loadCityScene(FileSystemBase& assets, const std::string& path);
// PhysicAttributes::LoadArrays 0x319ed5 over "nav_mesh_arrays.bin" (the loader the opening's
// navigation uses), checked against the world heightmap mesh.
CityNavigation loadCityNavigation(FileSystemBase& assets, const CityMesh& heightMesh);

// SImage+12 (20-byte BRES image record). Both original copies of the image loop,
// CResFileManager::updateExternalResources (0x2adb90) and postLoadProcess, compare
// the full word with zero: nonzero selects the animated CImageFileList branch, not
// a single texture. That frame-list track is not ported, so any nonzero word throws
// with the recovered layout. All 730 retail records hold zero.
void rejectCityImageFileList(uint32_t word12, uint32_t record, const std::string& bresPath);

// One BRES image-record texture load as the original performs it: open
// getFileDir(bres) + "/" + name, then name (openRetailBresImage), and decode.
// CTextureManager::getTexture (0x2b8664) leaves the texture null when neither file
// opens, or when the opened file does not decode ("Could not load texture",
// ELL_ERROR, 0x2b8758). Either null result moves on to the plain-name attempt.
// A null texture reaches CCommonGLDriver::setTexture (0x2c6df4), whose null branch
// (0x2c6ecc) calls glDisable for that unit. Loading continues in both failure
// cases; image then holds a neutral texel.
enum class CityBresTextureStatus { missing, loaded, decodeFailed };
struct CityBresTexture {
    CityBresTextureStatus status = CityBresTextureStatus::missing;
    Image image{1, 1, {0xffffffff}};
    std::array<std::string, 2> attempts;
    std::array<std::string, 2> errors; // Decoder message per attempt that opened but failed.
    std::string path;                  // Attempt that decoded; empty otherwise.
    bool stageEnabled() const { return status == CityBresTextureStatus::loaded; }
};
CityBresTexture loadCityBresTexture(FileSystemBase& assets, std::string_view bresPath,
                                    std::string_view imageName, bool keepBitmapAlpha);

// BRES paths whose decoded image table named imageName, in first-load order.
// Lets renderer texture loads use the owning BRES directory.
std::vector<std::string> cityImageOwners(const std::string& imageName);
// OG-535: the process's texture load order: the order CTextureManager::getTexture 0x2b8665 was first asked for each
// name, i.e. the order its ITextures were allocated in. Every decoded BRES (loadCityScene: CResFileManager::load
// 0x2aec78, whose updateExternalResources 0x2adb90 calls getTexture for the image table in record order) appends its
// image names; a video driver getTexture by path that loads appends its name through recordCityTextureLoad
// (RetailVideoDriverTextures). A name appears once (findTexture 0x2b852d answers a loaded name with the same
// ITexture). cityTextureLoads(from) returns the names from index `from` on; RetailTextureIdentities numbers them
// (world_host_boundary.h). Process-wide, as cityImageOwners.
void recordCityTextureLoad(const std::string& name);
std::vector<std::string> cityTextureLoads(std::size_t from);
// OG-583: the result of getTexture for a BRES image at the load that first named it. updateExternalResources 0x2adb90
// runs getTexture(getFileDir(bres) + "/" + name), then getTexture(name), when the BRES loads, and stores the result,
// NULL included (0x2adc6e); a NULL result added nothing (getTexture 0x2b8766 / 0x2b8758). Each decoded BRES
// (loadCityScene) records loadCityBresTexture's result for every image no earlier BRES named. true: loaded; false:
// NULL (no file opened, or nothing decoded); std::nullopt: no BRES load named it. The compile stream's table
// (retailBatchCompileTextureIdentity) and RetailTextureIdentities read it. Process-wide, as cityImageOwners.
std::optional<bool> cityBresTextureLoaded(const std::string& imageName);
// OG-582: OPENGANGSTAR_OG582_DECODE_ORDER_TEXTURE_LOADS=1 (DIAGNOSTIC ONLY, unset in every normal run) restores the
// port's decode order for the city's texture loads: each district's scene, then its low-detail scene, as decoded, then
// every library, each appending its image table when decoded (the OG-535 order; TEXTURES.md "OG-582").
bool cityOg582DecodeOrderTextureLoads();
// OG-582: reports a decoded city's texture loads to the load order (cityTextureLoads) in the original's order
// (TEXTURES.md "OG-582").
// loadCityAssets calls it once the city is decoded; the decode itself reports nothing, unless
// cityOg582DecodeOrderTextureLoads. For each district in cityparts order (GS3DStuff::load step 3, 0x2dfb15):
// - loadCityPart 0x2df1f5 constructs WorldDescriptor+8 only, so the low-detail scene is never loaded and its images are
//   never asked for; a district with no scene is skipped (constructScene gives NULL, 0x2df22e);
// - the scene's image table, in record order (updateExternalResources 0x2adb90);
// - constructNode 0x29692d, depth first: each kind 3 instance's geometry library, then each of its materials'
//   libraries (constructGeometry 0x2966f9, getMaterial 0x2966b5), each image table at that library's first load;
// - driver getTexture of props_alpha.tga and props_alpha_01.tga (0x2df236 on): a name not yet asked for joins only
//   when `driverLoads` reports it opens and decodes (CTextureManager::getTexture 0x2b8665).
// A library missing from city.geometryLibraries, or a library that references another BRES (AddXRef 0x2deebd would
// load it), throws.
void recordCityAssetsTextureLoads(const CityAssets& city, const std::function<bool(const std::string&)>& driverLoads);
// OG-598: GS3DStuff::unload 0x2de919 (Menus::Map::Update 0x2ebc2a) destroys the session's CResFiles. ~CResFile 0x2ae035
// runs releaseTextures 0x2ad2fd, which drops each image record's ITexture; when only CTextureManager still holds it,
// CNullDriver::removeTexture 0x2c071d / CTextureManager::removeTexture 0x2b7ee9 erase it, and the next session's
// getTexture allocates a new ITexture in its own load order.
// cityBresTextureLoads: the names in the load order that some BRES load asked for (an image record held them), in
// load order. releaseCityBresTextureLoads erases every such name from the load order except those in `kept` (a name a
// live SMaterial store or a CResFile the unload does not destroy still holds) and returns the erased names in their
// former order. A name only the video driver loaded (add-sun, backgroundTex, add-glow, the trail texture) was never
// in an image table and keeps its place. releaseCityTextureLoad erases one name, as an explicit driver removeTexture
// does (Map::clean's map texture); false when the name is not in the load order. cityBresTextureLoaded's results stay:
// they record whether the file opens and decodes.
std::vector<std::string> cityBresTextureLoads();
std::vector<std::string> releaseCityBresTextureLoads(const std::set<std::string>& kept);
bool releaseCityTextureLoad(const std::string& name);
std::vector<CitySkin> loadCityActorSkins(const CityScene& model);
// OG-389: the ambient pedestrians' clips are cut from libraries.require(retailActorAnimationResource).
std::map<uint8_t, CityActor> loadCitySpawnActors(FileSystemBase& assets, const CityAssets& city,
                                                 CityAnimationLibraries& libraries);
// OG-332: a SpawnPoint car metatype as the player's car. Vehicle::Load 0x30ff41 over its Structs::Car record
// (metatypes.gmap, readCityVehicleDefinition): the same vehicle fields an opening placement's car gets
// (health, gear profile, camera, drive, suspension, door libraries +132 / +172), and the player's
// car_open_door / car_enter_car / car_close_door_from_inside / car_exit / car_seated_idle clips selected by
// Vehicle::isLowVehicle 0x308ef1 over the Car text +108 (enterAnim). `actor` is the spawn model's CityActor.
struct CitySpawnCar {
    CityActor actor;
    std::optional<CityAnimationClip> seated;
    std::optional<std::array<CityVehicleCharacterClips, 2>> clips;
};
std::map<uint8_t, CitySpawnCar> loadCitySpawnCars(FileSystemBase& assets, const CityAssets& city,
                                                  const std::map<uint8_t, const CityActor*>& spawnActors,
                                                  const CityScene& playerModel, CityAnimationLibraries& libraries);
// OG-393: an effect scene's AUTO_SceneAnims_Range clip. The original loads p_smoke_00 / p_fire_00
// (SceneNodeManager::Pool::extend 0x3225bc -> constructScene(name, factory) 0x297ddc) and p_explosion_00
// (Explosion::loadExplosion 0x32f669 -> constructScene(name, true, factory) 0x297e45) through
// CResFileManager::load 0x2aec78, and constructScene(bool) const 0x297d8d builds the scene's animator
// from that same named resource. So the clip is cut from the load's one library of `scene.path`
// (CityAnimationLibraries::require), bound to the caller's (post-processed) scene nodes.
CityAnimationClip readCityParticleClip(CityAnimationLibraries& libraries, const CityScene& scene);
// The cut itself, from an already decoded `library` of `scene` (no decode here).
CityAnimationClip cityParticleClip(const CityAnimationLibrary& library, const CityScene& scene);
// Exact source-order/index catalogue. Names retain source case and duplicates;
// legacy script-name lookup remains separate and case-insensitive.
std::vector<CityAnimationClip> loadCityAnimationCatalog(FileSystemBase& assets, const std::string& path);
// OG-386: the same catalogue cut from an already decoded library: every clip's channels share the
// library's track arrays (CityAnimationLibraryTrack::keys), so no second decoded copy exists.
std::vector<CityAnimationClip> cityAnimationCatalog(const CityAnimationLibrary& library);
// The SCollada animation library that CColladaDatabase::constructAnimator() const
// 0x297c51 reads (OG-169): every SAnimation in source order through the class of
// constructAnimation 0x297495 (jump table 0x40eed8). Properties 1/4/5/10 are the
// transform classes, 20 is CVisibility; the NULL cases (0, 6..8, 17..19, 27,
// 62..256, above 261) are skipped as the original skips them; every other class
// is rejected. Also rejects a non-NULL events track (root+24, setEventsTrack /
// event dispatch unported) and an animated CImageFileList image (SImage+12 == 1).
// Non-finite key values are rejected: the original copies them unchecked, but
// every native sampler (validateLibraryTrack, slerp) rejects them; the retail
// data has none.
CityAnimationLibrary readCityAnimationLibrary(const CityScene& scene);
CityAnimationLibrary loadCityAnimationLibrary(FileSystemBase& assets, const std::string& path);

// Character::bindAnimation 0x2f23fd's resource literal (.rodata 0x41bcb0), the only name the original
// gives the global actor animation library: CColladaDatabase::constructAnimator 0x298069 at 0x2f241c.
inline constexpr char retailActorAnimationResource[] = "./anim_ingame.bdae";

// OG-389: the decoded animation libraries of one load / session, keyed by resource name, as
// CResFileManager::load 0x2aec78 keeps each loaded resource once (CColladaDatabase::constructAnimator
// 0x298069 reaches it). Every consumer of a library (the Character globals, the opening / spawn clip
// readers, the DefaultFactory animators of RetailColladaAnimatorDatabase, which is this owner) asks the
// one instance, so a library is decoded once and every consumer sees the same immutable object. The
// decode runs on the first request, so a strict reader error surfaces where that consumer first needs
// the library.
class CityAnimationLibraries {
  public:
    explicit CityAnimationLibraries(FileSystemBase& files) : files(files) {}
    // NULL for a missing file (CResFileManager::load 0x2aec78 returns NULL); otherwise the one decoded,
    // immutable library of that name.
    std::shared_ptr<const CityAnimationLibrary> library(const std::string& name);
    // A library the caller cannot run without: a missing file throws as loadBres does.
    const std::shared_ptr<const CityAnimationLibrary>& require(const std::string& name);

  protected:
    FileSystemBase& files;

  private:
    std::map<std::string, std::shared_ptr<const CityAnimationLibrary>> loaded;
};
// OG-393: a car's door library (Car text +132 / +172). Vehicle::Load 0x30ff41 passes each to
// CColladaDatabase::constructAnimator(char const*, factory) 0x298068 (calls at 0x310188 / 0x310196),
// i.e. CResFileManager::load 0x2aec78: one decoded library per name, shared by every vehicle record
// that names it. The clips are cut from the load's owner; a missing file stops in `require` with the
// loader's message (the original dereferences the NULL animator at 0x3101aa).
std::vector<CityAnimationClip> loadCityDoorClips(CityAnimationLibraries& libraries, const std::string& path);
void bindCityAnimationTracks(std::vector<CityAnimationClip>& clips, const CityScene& model);
const CityScene& cityGeometryLibrary(const CityAssets& city, const CityScene& scene,
                                     const CityGeometryRef& instance);
CityMaterial resolveCityMaterial(const CityAssets& city, const CityScene& scene,
                                  const CityScene& meshLibrary, const CityGeometryRef& instance,
                                  const CityMesh& mesh, size_t buffer);
