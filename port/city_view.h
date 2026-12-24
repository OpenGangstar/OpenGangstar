#pragma once

#include "city_assets.h"
#include "city_particles.h"
#include "city_vehicle_physics.h"
#include "retail_animation.h"
#include "retail_camera.h"
#include "retail_mission.h"
#include "retail_mission_car_explosion.h" // OG-427
#include "retail_mission_lifecycle.h"
#include "retail_player.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class RetailRandom48;
struct CityAssets;
struct RetailVisibilityFrustum;
struct CityActor;
struct CityVehicleCamera;
struct CityCheckpoint;
struct CityOpening;
struct CityPlayback; // OG-469: CityVehicleBody::spawn
struct CityAnimationClip;
struct CityHeightmapContext;
struct CityCharacterBodies;
struct CityBulletTraces; // OG-422
struct CitySniperState;  // OG-504: the CityRender player's SniperControlHandler (city_view.cpp)
class RetailBulletTraceHost;      // OG-431
class RetailWeaponManager;        // OG-496
class RetailWeaponState;          // OG-496
class RetailWeaponHost;           // OG-496
struct CityFightAi;      // OG-423
struct CityPedestrianAi; // OG-501
struct CityPlayerPhysicAttributes;
class RetailFactions;
class RetailHeightController;
using CityCameraMatrix = std::array<std::array<float, 4>, 4>;
using CityTriangle = std::array<std::array<float, 3>, 3>;

// SpawnPoint::s_spawnPool (256 LevelObject* entries) and s_spawnedCops over CityRender's spawn slots. A slot is a drawn
// object (its mesh); the pool holds a count of objects per metatype (CreateAllSpawnInstances' objects, then every
// released one), so an object a slot draws need not have come from the pool (OG-537: spawnNPCInVehicle's new crew NPC).
class CitySpawnPool {
public:
    explicit CitySpawnPool(const std::map<uint8_t, CitySpawnGroup>& groups);

    // SpawnPoint::getSpawnObject 0x30651d: an object of `metatype` from the pool (s_spawnedCops + 1 for a cop), drawn in
    // the first idle slot of the metatype. None in the pool, or no idle slot to draw it (counted: meshShortfalls): none.
    std::optional<size_t> acquire(uint8_t metatype);
    // OG-537: GameObjectManager::SpawnGameObject 0x315a15's new object of `metatype` (not from the pool; s_spawnedCops
    // unchanged), drawn in the first idle slot of the metatype; none idle: none.
    std::optional<size_t> acquireNew(uint8_t metatype);
    // SpawnPoint::releaseSpawnObject 0x306569: the slot's object joins the pool's first empty entry (s_spawnedCops - 1,
    // when non-zero, for a cop); with all 256 entries taken it joins nothing and s_spawnedCops stays.
    bool release(size_t slot);
    // OG-537: `count` more slots of `metatype` (drawn objects no pool entry holds yet). Returns the first one's index.
    size_t addSlots(uint8_t metatype, size_t count);
    int spawnedCops() const { return activeCops; }
    size_t capacity() const { return slots.size(); }
    uint8_t metatype(size_t slot) const { return slots.at(slot).metatype; }
    unsigned pooled(uint8_t metatype) const { return pooledCounts[metatype]; }
    uint64_t meshShortfalls() const { return shortfalls; }

private:
    static constexpr size_t poolEntries = 256; // SpawnPoint::SpawnPoolSize
    struct Slot {
        uint8_t metatype;
        bool active = false;
    };
    std::optional<size_t> idleSlot(uint8_t metatype) const;
    std::vector<Slot> slots;
    std::array<unsigned, 256> pooledCounts{};
    size_t pooledTotal = 0;
    int activeCops = 0;
    uint64_t shortfalls = 0;
};

class CitySpawnTimer {
public:
    CitySpawnTimer(const CitySpawnGroup& group, uint32_t initialDraw);

    void advance(uint32_t elapsedMs, const CitySpawnGroup& group, bool eligible,
                 CitySpawnPool& pool, int copLimit, bool alternateCopContext,
                 const std::function<uint32_t()>& random,
                 const std::function<void(size_t, uint8_t)>& spawn);
    uint32_t remainingMs() const { return remaining; }

private:
    uint32_t remaining;
};

struct CityBounds;
struct CityCameraPose;

// The retail visibility pass advances timers only for spawn points in its query box.
class CitySpawnScheduler {
public:
    using Spawn = std::function<bool(size_t, uint8_t, const CitySpawnPoint&)>;

    CitySpawnScheduler(const CityAssets& city, const CityNavigation& navigation,
                       const std::function<uint32_t()>& random);
    void advance(uint32_t elapsedMs, const CityBounds& query, const CityCameraPose& camera,
                 float actorHeight, std::optional<float> vehicleSpeed, CitySpawnContext context,
                 int copLimit, bool alternateCopContext, const std::function<uint32_t()>& random,
                 const Spawn& spawn);
    bool release(size_t slot) { return pool.release(slot); }
    // OG-524: SpawnPoint::getSpawnObject's pool acquisition of a free object of `metatype` outside a timer's spawn (a
    // labelled smoke harness placement, which then takes the slot's despawn as any spawn).
    std::optional<size_t> acquire(uint8_t metatype) { return pool.acquire(metatype); }
    // OG-537: GameObjectManager::spawnNPCInVehicle's new crew NPC (CitySpawnPool::acquireNew) and the crew slots.
    std::optional<size_t> acquireNew(uint8_t metatype) { return pool.acquireNew(metatype); }
    size_t addSlots(uint8_t metatype, size_t count) { return pool.addSlots(metatype, count); }
    const CitySpawnPool& spawnPool() const { return pool; }
    size_t pointCount() const { return entries.size(); }
    const CitySpawnPoint& point(size_t index) const { return entries.at(index).point; }
    // OG-495: SpawnPoint::s_metatypesSpawnCst[group] (the group table SpawnPoint::Load built at the group's first point).
    const CitySpawnGroup& group(uint8_t id) const { return groups.at(id); }

private:
    struct Entry {
        CitySpawnPoint point;
        CitySpawnTimer timer;
        std::optional<uint8_t> roadFlags;
    };
    std::map<uint8_t, CitySpawnGroup> groups;
    CitySpawnPool pool;
    std::vector<Entry> entries;
};

struct CityTerrain {
    struct VehicleFootprint {
        float lateralCenter = 0;
        float radius = 94;
        std::array<float, 3> longitudinalCenters{-150, 0, 150};
    };
    std::vector<CityTriangle> ground;
    std::vector<CityNavigation::TriangleRef> groundNavigation;
    // OG-313: PhysicAttributes' heightmap context of this ground: s_heightmap (the heightmap mesh
    // and its node's absolute translation, CreateNeighborTris 0x31cc69), the LoadArrays 0x319ed5
    // navigation arrays and PhysicAttributes::s_world, which RetailHeightController (the ported
    // PhysicInfo) queries. Shared by copies of this terrain; null without a retail heightmap.
    std::shared_ptr<CityHeightmapContext> heightmap;
    // Binds `heightmap` to a copy of the heightmap mesh (positions and index buffers, the only words
    // PhysicAttributes reads) and of the navigation arrays, at the node's absolute translation.
    void bindHeightmap(const CityMesh& mesh, const CityNavigation& navigation,
                       const std::array<float, 3>& absoluteTranslationCm);
    std::vector<CityTriangle> walls;
    std::vector<std::array<CityTriangle, 2>> jumpRamps;
    // OG-425: GS3DStuff::CreateStaticBodies 0x2ddf79's Plane / Jump body sources of the AddXRef'd scenes, in
    // the scene walk's order; the player car's PhysicAttributes::s_world holds their bodies.
    std::vector<CityStaticBodySource> staticBodies;
    VehicleFootprint vehicleFootprint;

    struct GroundContact {
        size_t triangle;
        float height;
    };

    struct RampContact {
        size_t ramp;
        float height;
    };

    std::optional<RampContact> rampContact(const std::array<float, 3>& position, float rise, float drop) const;
    void indexGround(const CityNavigation* navigation = nullptr);
    void indexWalls();
    std::optional<size_t> pedestrianNeighbor(size_t triangle, std::optional<size_t> previous,
                                             uint32_t draw, const std::array<float, 3>* target = nullptr) const;
    std::optional<size_t> vehicleNeighbor(size_t triangle, std::optional<size_t> previous,
                                          const std::array<float, 3>& position, float yaw) const;
    std::optional<float> vehicleRoadSpeed(size_t triangle, int32_t frameRate) const;
    std::optional<std::vector<size_t>> wallCandidates(float left, float bottom, float right, float top) const;
    std::optional<GroundContact> groundContact(const std::array<float, 3>& position,
        std::optional<size_t> preferred = std::nullopt, float rise = 42, float drop = 80) const;
    std::optional<float> groundHeight(const std::array<float, 3>& position, float rise = 42,
                                      float drop = 80) const;

private:
    std::map<std::pair<int, int>, std::vector<size_t>> groundCells;
    std::vector<std::vector<size_t>> groundLinks;
    std::vector<std::array<std::optional<size_t>, 3>> sidewalkEdges, roadEdges;
    std::vector<uint8_t> roadFlags;
    std::map<std::pair<int, int>, std::vector<size_t>> wallCells;
};

struct CityVertex {
    std::array<float, 3> position;
    std::array<float, 2> uv;
    std::array<float, 4> color{1, 1, 1, 1};
    std::array<float, 3> normal{};
    std::array<float, 2> auxiliaryUv{};
    // Raw model-linear normal for original software texgen; w records float32 source availability.
    std::array<float, 4> reflectionNormal{};
};

struct CityBounds {
    std::array<float, 3> minimum, maximum;
};

using CityFrustum = std::array<std::array<float, 4>, 6>;
CityFrustum cityFrustum(const CityCameraMatrix& camera);
bool cityBoundsVisible(const CityBounds& bounds, const CityFrustum& frustum);

struct CitySurfaceNode {
    std::array<float, 3> origin;
    int32_t renderingLayer = 0;
    float cameraOffset = 0;
};

CityMaterialMode citySurfaceMaterialMode(const CityMaterial& material, bool placedCity);

// OG-238 (FOG.md): the GS3DStuff::SetMaterialFlag 0x2dc0ed (root, 16, true) recursion of a
// LevelObject scene: LevelObject::Load 0x3170ea, LevelObject::grabSceneNode 0x316ca2 (reached by
// NPC 0x2fd952, Transformation/Checkpoint 0x3078ba and Vehicle 0x3104b6 grabs) and the highlight
// in LevelObject::showHighlight 0x316d68. prepareCityView and appendCitySpawnMeshes set flag 16
// on the materials of the placed actors, NPCs, checkpoint markers and the vehicle highlight.
// The one exception is a Vehicle's shadow-node subtree: Vehicle::setupSceneNode 0x309a4d moves it
// to the device root (flags 0x400/0x200 off, 4 on, no 16) before the grab's recursion. The
// vehicle light effects (car_light pools) are grabbed and attached by Vehicle::grabSceneNode
// after its LevelObject::grabSceneNode call, and no later producer sets 16 on them.
//
// OG-263: every SMaterial::setFlag call those producers make on a LevelObject surface, in the
// original order (FOG.md "LevelObject material flags"):
// - LevelObject::Load 0x316fed step 5 (0x3170d2 / 0x3170dc / 0x3170ea), LevelObject::grabSceneNode
//   0x316c29 (0x316c8e / 0x316c98 / 0x316ca2) and LevelObject::showHighlight 0x316d09
//   (0x316d54 / 0x316d5e / 0x316d68): GS3DStuff::SetMaterialFlag(root, 2 / 4 / 16, true), each
//   recursive over the subtree (cityLevelObjectMaterialFlags).
// - A Vehicle's shadow-node subtree: Vehicle::setupSceneNode 0x309a4d (0x309c06 / 0x309c12 /
//   0x309c1c, pooled) or the non-pooled Vehicle::Load 0x30ff41 block (0x3102ca / 0x3102d6 /
//   0x3102e0): SetMaterialFlag(shadow, 0x400, false), (0x200, false), (4, true)
//   (cityVehicleShadowMaterialFlags).
// - A Vehicle's car_body-node (+692) subtree: Vehicle::enableBackfaceCulling(true) 0x308045
//   (SetMaterialFlag(+692, 0x200, true) at 0x308054), called by Vehicle::grabSceneNode at 0x310864
//   (pooled) and by Vehicle::Load at 0x3103a2 (non-pooled).
// The order differs only for the shadow. A pooled vehicle scene (LevelObject::Load step 3,
// flags4 & 0x200 and no node name) gets the shadow flags in setupSceneNode, which also moves the
// shadow to the device root, so the grab's 2 / 4 / 16 never reach it. A non-pooled Vehicle::Load
// runs LevelObject::Load (0x30ff66) on the whole scene first, so its shadow also gets 2 / 4 / 16
// before the shadow flags, and is fogged; Vehicle::Load moves it to the root only at 0x3103c6.
struct CityLevelObjectSurface {
    bool vehicle = false;          // a Vehicle LevelObject (Vehicle::Load / setupSceneNode / grabSceneNode)
    bool pooledScene = true;       // the scene comes from SceneNodeManager::grab (LevelObject::Load step 3)
    bool shadowSubtree = false;    // under the vehicle's shadow-node
    bool carBodySubtree = false;   // under the vehicle's car_body-node (+692)
};
void cityLevelObjectMaterialFlags(RetailMaterialState& state);
void cityVehicleShadowMaterialFlags(RetailMaterialState& state);
void cityLevelObjectSurfaceFlags(RetailMaterialState& state, const CityLevelObjectSurface& surface);
bool cityLevelObjectFogged(const CityLevelObjectSurface& surface);
// LevelObject::Load 0x316fed step 3 for a placed vehicle: the record named `name` (the first
// district vehicle record of that name, the record loadCityOpening places) takes its scene from a
// pool when it names a model, no node, and flags4 (objectFields[0]) has 0x200. Throws when no
// record has the name.
bool cityVehicleScenePooled(const CityAssets& city, const std::string& name);

// OG-263: pooled-vehicle re-grab history. Vehicle::grabSceneNode 0x310499 grabs its effect
// children from their pools after its LevelObject::grabSceneNode call (0x3104b6) and addChilds
// them under the vehicle scene's mounts (0x3107c0..0x310828). Vehicle::dropSceneNode 0x309f0d
// drops them back, but SceneNodeManager::drop 0x3219cd never detaches (SCENE_POOL.md), so they
// stay under the mounts. When the pool hands the same vehicle scene out again, the next
// LevelObject::grabSceneNode recursion (0x316c8e / 0x316c98 / 0x316ca2) reaches them: flags 2, 4
// and 16 true, so they are fogged from then on.
enum class CityVehicleEffectChild {
    smoke,    // +0x330 glass: grab(p_smoke_00 pool) 0x3105ca, SetMaterialFlag(2, false) 0x310676, type 25
    fire,     // +0x380 light: grab(p_fire_00 pool) 0x3105e4, type 13, no flag
    carLight, // +0x340..+0x34c: car_light_00 / 01; _resetLights 0x30805d: 0x200 false, 2 false
    siren,    // +0x374: cop_lights; SetMaterialFlag(2, false) 0x31069a
};
// The flags Vehicle::grabSceneNode applies to a child it has just grabbed.
void cityVehicleGrabChildFlags(RetailMaterialState& state, CityVehicleEffectChild child);
// The state of a child after its attaching grab and then one entry per later LevelObject::grabSceneNode
// recursion that reaches it (its vehicle scene re-grabbed while it is still under a mount); an
// entry is true when that same Vehicle::grabSceneNode grabs this child again and re-applies its
// flags after the recursion.
void cityVehicleEffectChildFlags(RetailMaterialState& state, CityVehicleEffectChild child,
                                 const std::vector<bool>& laterGrabs);
// Explosion::loadExplosion 0x32f668 on s_explosion (p_explosion_00.bdae), which Vehicle::explode
// 0x313240 reaches through Explosion::drawExplosion: SetMaterialFlag(2, false) at 0x32f68e and
// SetMaterialFlag(16, true) at 0x32f698 (then SetMaterialType 13). The p_smoke_00 / p_fire_00
// vehicle pool scenes (findOrCreatePool 0x32268d, Pool::extend 0x3225bd) get no flag 16.
void cityLoadExplosionMaterialFlags(RetailMaterialState& state);

struct CityNodePlacement {
    std::shared_ptr<CitySurfaceNode> node;
    std::array<float, 3> sourceOrigin;
};

struct CitySurface {
    uint32_t firstIndex;
    uint32_t indexCount;
    std::string texture;
    std::array<float, 4> tintAndCutoff;
    uint32_t startMs;
    uint32_t endMs;
    bool player;
    bool vehicleInterior = false;
    bool vehicleExterior = false;
    bool vehicle = false;
    std::optional<CityBounds> bounds;
    std::optional<size_t> payphoneActor;
    CityMaterialMode materialMode = CityMaterialMode::solid;
    std::shared_ptr<CitySurfaceNode> node;
    std::vector<std::string> additionalTextures;
    std::array<CityTextureTransform, 2> textureTransforms{
        cityIdentityTextureTransform, cityIdentityTextureTransform};
    std::optional<RetailMaterialState> material; // Actual resolved mutable state; absent for independent UI/particle producers.
    bool primaryStreamPresent = false;
};

bool cityTransparentSurfaceBefore(const CitySurface& first, const CitySurface& second,
                                  const std::array<float, 3>& cameraEye);

struct CitySkinRange {
    size_t actor;
    size_t skin;
    uint32_t firstVertex;
    std::shared_ptr<CitySurfaceNode> node;
    size_t nodeIndex = 0;
};

struct CityWheelRange {
    size_t firstVertex, vertexCount;
    std::array<float, 3> pivot;
    float radius;
    bool steers;
    bool left;
};

struct CityVehicleMorphRange {
    size_t firstVertex, mesh, controller;
    // The mesh node's world transform; for a skinned morph (skin set), the actor placement,
    // because the skin output is model space.
    std::array<std::array<float, 3>, 4> bindTransform;
    // OG-185: the actor skin whose immediate source is this morph. poseCityVehicle then skins
    // the morph output at the authored rest pose (CColladaSkinnedMesh::skin over the morph).
    std::optional<size_t> skin;
};

struct CityCheckpointMesh {
    size_t node, firstVertex;
    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 3>> normals;
    std::shared_ptr<CitySurfaceNode> renderNode;
};

struct CityVehicleLightMesh {
    size_t firstVertex, firstSurface, surfaceCount;
    std::vector<CityVertex> source;
    std::vector<CityNodePlacement> nodes;
};

struct CityVehicleGeometry {
    uint32_t vehicleFirstVertex = 0;
    uint32_t vehicleVertexCount = 0;
    std::vector<CityWheelRange> wheels;
    std::vector<CityVehicleMorphRange> vehicleMorphs;
    std::vector<CityNodePlacement> nodes;
};

struct CityDrawData : CityVehicleGeometry {
    std::vector<CityVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<CitySurface> surfaces;
    std::vector<CitySkinRange> skins;
    CityTerrain terrain;
    // Surfaces [0, districtSurfaceCount) are the placed static city. OG-138: they keep the
    // collision/terrain build and the per-surface material data, but the renderer draws the
    // static city only through the compiled batch grid (CityStaticBatches).
    size_t districtSurfaceCount = 0;
    std::optional<size_t> checkpointFirstSurface;
    std::optional<size_t> payphoneFirstSurface;
    std::optional<size_t> vehicleObjectiveFirstSurface;
    std::optional<size_t> nextMissionFirstSurface;
    std::optional<size_t> hummerRouteFirstSurface;
    std::optional<size_t> weaponShopDriveFirstSurface;
    std::optional<size_t> weaponShopApproachFirstSurface;
    std::optional<size_t> weaponShopEntranceFirstSurface;
    std::optional<size_t> returnToLcFirstSurface;
    std::optional<size_t> postLcDriveFirstSurface, cooperNextDriveFirstSurface, basketballFirstSurface, postBasketballFirstSurface, repairDriveFirstSurface, repairShopFirstSurface, deliveryFirstSurface, elToroFirstSurface, elToroDestinationFirstSurface, elToroDriveFirstSurface, vanDriveFirstSurface, vanSecondDriveFirstSurface, vanThirdDriveFirstSurface, vanFourthDriveFirstSurface, script19DriveFirstSurface, script19ReturnFirstSurface, script20DriveFirstSurface, script32FirstSurface, script33FirstSurface, script33DriveFirstSurface, script33RaceFirstSurface;
    std::array<std::optional<size_t>, 2> script33UnlockedFirstSurfaces;
    std::optional<size_t> script36TravelFirstSurface, script37FirstSurface;
    std::array<std::optional<size_t>, 3> postLcWalkFirstSurfaces;
    std::optional<CityVehicleGeometry> nextVehicleGeometry, cooperGeometry, postBasketballVehicleGeometry, vanGeometry, lincolnGeometry, raceRivalGeometry, pickupGeometry;
    std::optional<size_t> raceRivalActor;
    std::optional<size_t> cooperActor;
    std::optional<CityTerrain::VehicleFootprint> nextVehicleFootprint, postBasketballVehicleFootprint, cooperFootprint, vanFootprint, lincolnFootprint, pickupFootprint;
    std::array<std::vector<CityCheckpointMesh>, 37> checkpointMeshes;
    std::vector<CityVehicleLightMesh> vehicleLights;
};

// OG-637: what PlayerTest::Update's lock block reads for its orientTowards call 0x3056d0 (CityPlayback::updatePlayerLock):
// PlayerTest +0xf0 (the 0x30568a `tst #0xfe`: the caller's word, the native PlayerTest's flags240 with the player car
// clips ORed with the Character clock's playerCombat.movementFlags) and PlayerTest +336 (unknown336: the seconds since
// the last Update, stored at 0x3051c2 before the block; orientTowards' turn rate 700 * +336, 0x3022a6).
struct CityPlayerLockTurn {
    uint32_t flags240 = 0;
    float unknown336 = 0;
};

struct CityPlayerPose {
    std::array<float, 3> position;
    float yaw; // degrees; the front is (sin yaw, -cos yaw). An authored yaw enters through authoredPoseYaw (OG-659)
    double clipTimeMs = 0;
    bool walking = false;
    std::optional<size_t> groundTriangle;
    // OG-324: PhysicAttributes::Init 0x3200f9 seeded the player's PhysicInfo[0] for this pose
    // (CityPlayback::initTeleportedPlayerPhysics). A pose built by a vulkan-era placement (which runs no
    // Init) leaves it false, and CityPlayback::updatePlayerFloor does not query a PhysicInfo that
    // describes another pose.
    bool physicInfoInit = false;
    // OG-644: the last height query (PhysicAttributes::GetHeight 0x31ff49) put the pose on a Jump ramp, at `z`, above the
    // ordinary ground `ground`. It describes the pose only while its Z is still `z`: any other placement ends it.
    struct Ramp {
        float z, ground;
    };
    std::optional<Ramp> ramp;
    // The ordinary ground's Z under the pose: CityTerrain::groundContact looks 80 cm down, a ramp is higher.
    float groundZ() const { return ramp && ramp->z == position[2] ? ramp->ground : position[2]; }
    // The Z of a step's end over the ordinary ground `height`: on a ramp, not below the pose.
    float stepZ(float height) const { return ramp && ramp->z == position[2] && position[2] > height ? position[2] : height; }
};

// OG-622: what PlayerTest::move 0x3026b9 reads outside CityPlayback, for CityPlayback::walk.
struct CityPlayerMove {
    float unknown336 = 0;                       // PlayerTest +336 (0x150): the last Update's seconds
    int32_t carState = 0;                       // PlayerTest +372 (14 / 15: move returns)
    std::optional<std::array<float, 3>> target; // PlayerTest +0x108's position while +0x162 is set; none: no lock
};

// OG-442: `body` (the pedestrian's CityCharacterBody, NULL: none) takes the step as Character::updateAnimation 0x2f3489's
// root-motion velocity (the step per second, m/s; 0 for a 0 ms frame) for the world frame to integrate; the pose moves
// only when its NPC::Update reads the body back (CityPlayback::pedestrianBodyUpdate). The ground and wall guards and
// the arrival decide the step as without a body.
struct CityPedestrianWalk {
    std::optional<size_t> destination, previous;
    std::optional<std::array<float, 3>> sharedEdge;
    void advance(const CityTerrain& terrain, CityPlayerPose& pose, float speed, uint32_t elapsedMs,
                 const std::function<uint32_t()>& random, const std::array<float, 3>* target = nullptr,
                 CityCharacterBody* body = nullptr);
};

// OG-524 review diagnostic only: OPENGANGSTAR_OG524_NO_COP_AI=1 gives the SpawnPoint pedestrians with NPC +428 1 / 2 / 3 no
// AIManager controller and leaves EvWantedLevelChanged / EvWantedEscaped unbound (counted), as before OG-524.
bool cityOg524NoCopAi();
// OG-595 review diagnostic only: OPENGANGSTAR_OG560_NO_CAR_ARREST=1 keeps every NPC beside the car of a seated target
// (NPC::goToVehicle 0x2fe169 does nothing), as before OG-595, to compare with older logs.
bool cityOg560NoCarArrest();
// OG-532 review diagnostic only: OPENGANGSTAR_OG532_NO_ARREST=1 keeps NPC::_detect's PlayerTest +240 read to the seat bit
// (no arrest, so +424 stays false), PlayerTest::Respawn's flags240 and +424 stores off the Character clock word and
// CityPlayback::playerArrested, and the CopBribe dialog's raster (and its descriptor set) unloaded, as before OG-532.
bool cityOg532NoArrest();
// OG-605 review diagnostic only: OPENGANGSTAR_OG564_NO_RELEASE_NOTIFY=1 skips the old target's NPC::notifyTargeted(false)
// in CityPlayback::clearPlayerTarget (PlayerTest::_SetTarget(NULL, ...)'s 0x301302..0x301308), as before OG-605.
bool cityOg564NoReleaseNotify();
// OG-604 review diagnostic only: OPENGANGSTAR_OG527_LEGACY_EXIT=1 keeps the car button on the pre-OG-604 stand-in: the exit
// button's Released and E / gamepad A are CityPlayback::drive's `interact`, whose seated exit is the |speed| < 90 / 210 cm
// side ground test (CityRender::exitButtonReleases), and the CDrivingControlHandler's button-2 rows stay unbound. Also
// under OPENGANGSTAR_OG508_LEGACY_480=1, whose driving IHud routes and draws no element (no exit button to press).
bool cityOg527LegacyExit();
// OG-602 review diagnostic only: OPENGANGSTAR_OG602_LEGACY_DOOR_FEED=1 keeps CityRender's door feed as before OG-602: the
// enter press enters the CityPlayback car at once (CityPlayback::drive's 350 cm / 180 cm test and its side test), the feed's
// onFoot step stands for PlayerTest::initDriving, moveTo and onTargetReached, and PlayerTest::Update's move-to block
// (RetailPlayer::updateMoveTo) does not run. Also under OPENGANGSTAR_OG527_LEGACY_EXIT=1 and so OPENGANGSTAR_OG508_LEGACY_480=1
// (their matrices stay the pre-OG-602 ones).
bool cityOg602LegacyDoorFeed();
// OG-614 review diagnostic only: OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1 keeps CityRender's player animation as before
// OG-614: updatePlayerReaction's own clock step after the world step (in updatePlayerFight) with OG-608's linear jump-out
// stand-in (cityPlayerJumpOutRootMotion), OG-602's constant-speed moveTo run (runPlayerMoveTo, gated on anim 188 with
// +368) and the clip-specific root removal of the player's draw. Without it: Character::updateAnimation 0x2f3489's one
// body (retailCharacterUpdateAnimation over CityRender's CityPlayerAnimationHost) before the world step.
bool cityOg614LegacyRootMotion();
// OG-623 review diagnostic only: OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER=1 keeps CityRender's door feed where OG-140 / OG-297
// put it: after CityPlayback::drive's world step (the door clip advanced inside drive()), with the feed's own
// checkVehicleProximity store. Without it (and with the walk on PlayerTest, CityPlayback::doorWalkOnPlayerTest) the feed
// runs in PlayerTest::Update's place before updatePlayerAnimation and the world step (CityPlayback::doorStepBeforeDrive).
// Also under OPENGANGSTAR_OG602_LEGACY_DOOR_FEED=1 and so OPENGANGSTAR_OG527_LEGACY_EXIT=1 / OPENGANGSTAR_OG508_LEGACY_480=1
// (their pre-OG-602 door feed has no walk), and under OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1 (its clip step runs after
// the world step): their smokes and matrices stay the pre-OG-623 ones.
bool cityOg623LegacyDoorOrder();
// OG-626 review diagnostic only: OPENGANGSTAR_OG626_LEGACY_CONTROL_ORDER=1 keeps the CControlManager::update part of
// CityRender's object pass (the frame's punch, lock and weapon presses, the stick events, the on-foot or sniper handler's
// update, PlayerTest::Update's lock block and reload around them) after CityPlayback::drive's world step, as before
// OG-626. Without it the part runs where PlayerTest::Update puts CControlManager::update 0x304fc2: after updateAnim
// (updatePlayerAnimation) and before the world step (CityPlayback::controlUpdateBeforeWorldStep). Also under every
// toggle that implies OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER=1 (OPENGANGSTAR_OG602_LEGACY_DOOR_FEED,
// OPENGANGSTAR_OG527_LEGACY_EXIT, OPENGANGSTAR_OG508_LEGACY_480, OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION) and under that one:
// their smokes and matrices stay the pre-OG-626 ones.
bool cityOg626LegacyControlOrder();
// OG-630 review diagnostic only: OPENGANGSTAR_OG630_LEGACY_SNIPER_RELOAD=1 keeps the sniping frames' weapon reload
// (CityPlayback::checkPlayerWeaponReload) in CityRender's CControlManager::update part, after PlayerTest::Update's lock
// block and updatePlayerAnimation, as before OG-630. Without it the reload runs where PlayerTest::Update has
// Character::checkForWeaponReload 0x30510a: right before the lock block 0x3051f0 (CityPlayback::weaponReloadBeforeLock).
// Also under OPENGANGSTAR_OG626_LEGACY_CONTROL_ORDER=1 and every toggle implying it (cityOg626LegacyControlOrder): their
// smokes and matrices stay the pre-OG-630 ones.
bool cityOg630LegacySniperReload();
// OG-631 review diagnostic only: OPENGANGSTAR_OG631_LEGACY_ONFOOT_RELOAD=1 keeps the on-foot (not sniping) weapon reload
// at the end of CityPlayback::punchLocoOpponent / punchPayphoneOpponent, in CityRender's CControlManager::update part
// after the lock block, updatePlayerAnimation and the attack, and skipped where those return early (health 0), as
// before OG-631. Without it the reload runs where PlayerTest::Update has Character::checkForWeaponReload 0x30510a on every
// on-foot pass: right before the lock block 0x3051f0 (CityPlayback::weaponReloadBeforeLock). Also under
// OPENGANGSTAR_OG630_LEGACY_SNIPER_RELOAD=1 and every toggle implying it (cityOg630LegacySniperReload): their smokes and
// matrices stay the pre-OG-631 ones.
bool cityOg631LegacyOnFootReload();
// OG-633 review diagnostic only: OPENGANGSTAR_OG633_LEGACY_DOOR_BEFORE_LOCK=1 keeps CityRender's whole door feed
// (CheckDestination, the move-to block and the +372 dispatch) ahead of the pass's weapon reload and lock block, as
// before OG-633. Without it the door feed runs split, as PlayerTest::Update's on-foot path 0x305104 orders it:
// CheckDestination 0x304f5a, then Character::checkForWeaponReload 0x30510a and the lock block 0x3051f0..0x30523a, then
// the move-to block 0x3052c8 and the +372 dispatch 0x305354 (CityPlayback::doorFeedAfterLock). Also under
// OPENGANGSTAR_OG631_LEGACY_ONFOOT_RELOAD=1 and OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER=1 and every toggle implying them:
// their smokes and matrices stay the pre-OG-633 ones.
bool cityOg633LegacyDoorBeforeLock();
// OG-636 review diagnostic only: OPENGANGSTAR_OG636_LEGACY_HIDDEN_MESH_FEED=1 keeps CityRender's door feed running its
// +336 store, move-to block and +372 dispatch on PlayerTest::Update's hidden-mesh path (+0xf0 & 0x800 at 0x304f92:
// sniping, or seated after case 5's enterCar), and keeps the car's occupancy (CityVehiclePose::occupied, from case 1's
// door clip to the end of the exit clip) as the driving half of that test for the weapon reload and the lock block
// (CityPlayback::playerTestMeshHidden), as before OG-636. Also under OPENGANGSTAR_OG633_LEGACY_DOOR_BEFORE_LOCK=1 and
// every toggle implying it: their smokes and matrices stay the pre-OG-636 ones.
bool cityOg636LegacyHiddenMeshFeed();
// OG-639 review diagnostic only: OPENGANGSTAR_OG639_LEGACY_NO_MESH_BIT=1 keeps PlayerTest::startDriving's hideMesh /
// stopDriving's showMesh (CityPlayerCarHost) from storing PlayerTest +0xf0 bit 0x800, keeps FPSCamera::enter / exit's
// store off the native PlayerTest's copy of the word (RetailPlayer::flags240), lets CityPlayerCarHost::setAnimation /
// setAnim / Stop run whatever that copy holds, and keeps +0xf0 0x400 as the driving half of
// CityPlayback::playerTestMeshHidden, as before OG-639. Also under OPENGANGSTAR_OG636_LEGACY_HIDDEN_MESH_FEED=1 (and so
// every toggle implying it) and OPENGANGSTAR_OG532_NO_ARREST=1 (whose PlayerTest::Respawn leaves the Character clock's
// copy of the word alone, so a 0x800 stored while seated would outlive a death in the car): their smokes and matrices
// stay the pre-OG-639 ones.
bool cityOg639LegacyNoMeshBit();
// OG-637 review diagnostic only: OPENGANGSTAR_OG637_LEGACY_NO_LOCK_ORIENT=1 keeps PlayerTest::Update's lock block
// without its orientTowards call 0x3056d0 (CityPlayback::updatePlayerLock with no CityPlayerLockTurn) and keeps the split
// door feed's +336 store (0x3051c2) in the feed's move-to part, after the lock block, as before OG-637. Without it the
// pass stores +336 ahead of the lock block (storeCityPlayerUnknown336), as the on-foot path 0x305104 orders it, and the
// block turns the player toward a held target. Also under OPENGANGSTAR_OG639_LEGACY_NO_MESH_BIT=1 and every toggle
// implying it: their smokes and matrices stay the pre-OG-637 ones.
bool cityOg637LegacyNoLockOrient();
// OG-622 review diagnostic only: OPENGANGSTAR_OG622_LEGACY_WALK=1 keeps the stick walk's stand-in as before OG-622: the
// pose faces the stick at once and runs at CityOpening::runSpeed from its first frame, PlayerTest's own idle and run stay
// off the Character clock (its -1), and no +0xf0 mode byte is stored for them. Without it CityRender runs PlayerTest::move
// 0x3026b9 / stopMoving 0x3019c9 and keeps the idle 165 on the clock (CityPlayback::playerMoveOnClock). Also under
// OPENGANGSTAR_OG637_LEGACY_NO_LOCK_ORIENT=1 and every toggle implying it: their smokes and matrices stay the pre-OG-622
// ones.
bool cityOg622LegacyWalk();
// OG-602: the smoke harness's test of a stand spot for the walk to a car door: CityPlayback's run step (walk() and
// runPlayerMoveTo) from `from` to `to` would be refused by its ground (CityTerrain::groundContact) or wall (28 cm) guard
// along the way (10 cm samples).
bool cityPlayerRunBlocked(const CityTerrain& terrain, const std::array<float, 3>& from, const std::array<float, 3>& to);
// OG-596 review diagnostic only: OPENGANGSTAR_OG562_RASTER_BRIBE=1 keeps GSBustedMenu's "CopBribe" on the OG-532 raster
// stand-in (CityRasterBribeHost in vulkan.cpp: its own depth / message / price / confirmed state, the 0x305f raster panel
// and its descriptor set, Enter / Esc read as the panel's answer, the push sound through cityMissionAudio) instead of
// Menus::CopBribe on the in-game MenuFX, and --arrest-smoke-test with it, as before OG-596.
bool cityOg562RasterBribe();
// OG-561 review diagnostic only: OPENGANGSTAR_OG561_OPENING_REWIND=1 sends a failure while the route's main script waits
// at its entrance through rewindCityMissionAttempt's earlier branches (the opening rebuild, script 18's car program), as
// before OG-561.
bool cityOg561OpeningRewind();
// OG-566 review toggle: OPENGANGSTAR_OG566_INTRO_STAGE_REWIND=1 sends a failure in a route intro (after the entrance wait
// passed: the FadeOut, the mission title, the intro scene) through rewindCityMissionAttempt's per-stage branches, lets the
// FadeOut before a mission title run on under a pending failure and lets a failure that idles the title start the intro
// scene, as before OG-566.
bool cityOg566IntroStageRewind();
// OG-572 review toggle: OPENGANGSTAR_OG572_NO_SCENE_REWIND=1 lets a mission scene advance under a pending failure, throws
// "unported" for a failure while a route intro's scene plays and leaves out Script::rewind's cinematic action 0x339b4c
// (setState 3 and its bars-up span, the camera back to the player), as before OG-572.
bool cityOg572NoSceneRewind();
// OG-576 review toggle: OPENGANGSTAR_OG576_NO_TITLE_CAR_REWIND=1 throws "unported" again for a failure while the intro
// scene of mission title 3, 4 or 9..11 plays and leaves out Script::rewind's disable (vt+0x78 Vehicle::disable at
// 0x339afa) of the car the title-end Enable (Script::executeCommand case 21) recorded, as before OG-576.
bool cityOg576NoTitleCarRewind();
// OG-573 review toggle: OPENGANGSTAR_OG573_STAGE_REWIND=1 sends a failure in a mission attempt of titles 1..3 (scripts 18,
// 25 and 26 after their intro) through rewindCityMissionAttempt's per-stage branches (script 18's car program, script 25's
// drive, script 26's guard), which restart a stage mid-mission, and leaves a route intro's rewind without Script::rewind's
// weapon-limit release (the scene's LimitToWeapon stays limited and is not run again), as before OG-573.
bool cityOg573StageRewind();
// OG-565 review toggle: OPENGANGSTAR_OG565_SCRIPT_GATED_DEATH=1 restores the frame loop's script-gated death test (health
// 0 in the fight / escape scripts or beside an exploded playback car) and leaves PlayerTest::Update's death branch
// (Character::die, the death sound, stat 5) unrun, as before OG-565 (the earlier baselines, byte for byte).
bool cityOg565ScriptGatedDeath();
// OG-531 review diagnostic only: OPENGANGSTAR_OG531_NO_COP_CAR_AI=1 gives the SpawnPoint police cars (Vehicle +240 3) no
// CopVehicleController (the OG-435 follower and the native stand-in pursuit, as before OG-531).
bool cityOg531NoCopCarAi();
// OG-537 review diagnostic only: OPENGANGSTAR_OG537_NO_CREW=1 appends no crew slots at the load and keeps the police car
// crew held (CityAiManager::crewHeld), as before OG-537.
bool cityOg537NoCrew();
bool cityPoliceHasContact(const CityTerrain& terrain, const std::array<float, 3>& officer,
                          const std::array<float, 3>& player);

struct CityTrafficObstacle {
    std::array<float, 3> position;
    float yaw;
    CityTerrain::VehicleFootprint footprint;
    std::optional<size_t> spawnSlot;
};

struct CityAmbientDrive {
    std::optional<size_t> destination, previous;
    std::optional<std::array<float, 3>> sharedEdge;
    void advance(const CityTerrain& terrain, CityPlayerPose& pose, const CityTerrain::VehicleFootprint& footprint,
                 int32_t frameRate, uint32_t elapsedMs, const std::vector<CityTrafficObstacle>& obstacles = {},
                 std::optional<size_t> ownSlot = std::nullopt, const std::array<float, 3>* target = nullptr);
};

struct CityVehiclePose {
    static constexpr unsigned explosionSoundId = 110;
    static constexpr unsigned fireSoundId = 119;
    enum class DamageEffect { none, smoke, fire };
    std::array<float, 3> position;
    float yaw;
    float speed = 0;
    bool occupied = false;
    struct DoorAction {
        size_t side;
        bool exiting;
        double elapsedMs;
        // OG-546 review: the door is the Vehicle's (ownsDoors, or a level car's that an NPC left open): its Vehicle moves,
        // draws and sounds it, the action is the player's clips alone.
        bool vehicleDoor = false;
    };
    std::optional<DoorAction> doorAction;
    size_t entrySide = 0;
    // OG-703: the seated player's scene yaw: his entry's, while the car turns. None: placed in the car, not entered.
    std::optional<float> seatedYaw;
    // OG-604: the door the car button's PlayerTest::stopDriving(6, left) 0x304701 seated the player beside
    // (Character::positionInVehicle(left)): 0 left, 1 right. Vehicle::getNearestDoorDummy 0x30b22d answers it to
    // updateCarInteraction case 6 (CityPlayerCarHost::nearestDoor), and the exit animation drive() starts for case 6's
    // Vehicle::openDoorFromInside plays on that side. Cleared when that exit starts.
    std::optional<size_t> buttonExitSide;
    // OG-608: Vehicle::openDoorFromInside 0x3139f9 of the jump-out (PlayerTest::stopDriving's 0x30485a above 18 km/h,
    // updateCarInteraction case 9's 0x30450e): setDoorAnim("car_exit_car", left) 0x313a2e on that door's Vehicle timeline,
    // whose scale is Vehicle::Load's doorAnimationScale (the Car record +120), with no player clip of CityRender's door
    // animation (doorAction) and no seat or drive change: the car goes on driverless. `elapsedMs` is the door clip's time.
    struct InsideDoor {
        size_t side;
        double elapsedMs;
        float rate;
    };
    std::optional<InsideDoor> jumpOutDoor;
    // OG-595: Character::openVehicleDoor 0x2f5046's Character::show of the player in the driver's seat when an NPC opened
    // the door: the player is drawn from then on, also in a car whose player is hidden. Until the player leaves the seat.
    bool driverShown = false;
    // OG-686: the player's clip 26 / 28 (PlayerTest::updateCarInteraction case 12 pulls the driver out of the left door)
    // between the door action's open and enter clips: while it plays the door action stands at the open clip's end.
    struct DriverThrow {
        int32_t animation;
        double elapsedMs, durationMs;
        bool finished() const { return elapsedMs >= durationMs; }
    };
    std::optional<DriverThrow> driverThrow;
    // OG-686: a SpawnPoint car.
    bool spawnPointCar = false;
    // OG-546: whether the car's doors are its Vehicle's own (a SpawnPoint car with door animators). A level car's doors
    // move with doorAction / jumpOutDoor when the player uses them.
    bool ownsDoors() const;
    double seatedMs = 0;
    double wheelTravel = 0;
    bool airborne = false;
    int32_t jumpDistanceCm = 0;
    float steering = 0;
    int32_t health = 0;
    int32_t maxHealth = 0;
    bool exploded = false;
    // OG-434: Vehicle +901 (explosionFinished), read from the car's Vehicle: the death water finished the car without
    // an explosion (Vehicle::Update 0x313b01), so updateExplosion never explodes it.
    bool explosionFinished = false;
    std::array<bool, 2> lightEffects{};
    double lightTimeMs = 0;
    bool damageEnabled = false;
    double destroyedMs = 0;
    int32_t peakCollisionDamage = 0;
    // OG-484: the car's place in GameObjectManager list 0 (CityPlayback::listZeroAdds) and the level car it is
    // (`listZeroActor`). Every city Vehicle record is disabled at load (LevelObject +4 0x244, bit 0 clear), so a mission
    // car joins list 0 at its script Enable: LevelObject::enable 0x316faa appends it (GameObjectManager::Add 0x31502c),
    // and an Enable of a car still enabled returns at once (isEnabled 0x31683d) and keeps its place
    // (CityPlayback::spawnVehicle). A SpawnPoint car keeps its spawn's place (SpawnPose::listZeroAdded).
    std::uint64_t listZeroAdded = 0;
    std::string listZeroActor;
    // OG-495 review: LevelObject +4 0x400 as Script::rewind 0x3399f1 stores it on the action car the player is seated
    // in (0x339c32, CityPlayback::rewindFailedAttempt's kept car). A new pose (the script's Enable, CityPlayback::
    // spawnVehicle: LevelObject::enable 0x316f5e's &= ~0x400) clears it.
    bool rewindKept = false;
    float rearDeformation = 0;
    float frontDeformation = 0;
    int gear = 1;
    struct WheelSuspension {
        float height = 0, speed = 0, lastGround = 0;
    };
    std::vector<WheelSuspension> suspension;
    std::array<float, 2> chassisTilt{};
    std::optional<size_t> groundTriangle;
    // OG-425: the original Vehicle (RetailVehicle over Box2D) CityPlayback::drive steps for this car, created at
    // the first drive frame, and the pose words drive() last wrote from it: a difference at the next frame is
    // another owner's placement (teleport), Stop (speed 0) or damage (health).
    std::shared_ptr<CityHeightmapContext> physicsContext; // the world `physics` lives in (declared first: outlives it)
    std::shared_ptr<CityVehiclePhysics> physics;
    struct PhysicsSync {
        std::array<float, 3> position;
        float yaw, speed;
        int32_t health;
        float frontDeformation, rearDeformation;
    };
    std::optional<PhysicsSync> physicsSync;
    void updateLights(bool braking, double deltaMs = 0);
    int v6EngineRpm(unsigned profile, float speedRange) const;
    void applyDamage(int32_t amount);
    void updateExplosion(double deltaMs);
    DamageEffect damageEffect() const;
};

// OG-480: Vehicle::isDead 0x307b71 (vt+0x54) on a CityVehiclePose: health (+0x398) <= 0. A burning car that has not
// exploded yet is dead; `exploded` plays no part.
inline bool cityVehicleIsDead(const CityVehiclePose& car) { return car.health <= 0; }

struct CityDoorSounds {
    static constexpr unsigned openId = 122;
    static constexpr unsigned closeId = 113;
    bool opening = false;
    bool closed = false;
};

struct CityCameraPose {
    std::array<float, 3> eye, target;
};

// OG-470: SpawnPoint::UpdateSpawnCenters 0x307101's inputs, read once at the top of GS3DStuff::update (0x2e07fe: after
// CameraManager::getCamera, before the GameObjectManager list walks, PlayerTest::Update and CameraManager::update): the
// camera node as the last CameraManager::update left it, the z of the player's car while he is seated in it (else the
// player's z) and that car's speed (the cars' 1000 cm lead at >= 100). Later in the same frame checkForDespawn 0x2dd0c1
// reads the outer car / civilian centres directly (s_outterCenterCar GOT +0x44e0, s_outterCenterCiv +0x2b94) and canSpawn
// 0x307451 reads every centre (GetInnerSpawnCenter 0x306525, GetOutterSpawnCenter 0x3064e1); UpdateSpawnCenters is their
// only writer.
struct CitySpawnCenters {
    CityCameraPose camera;
    float height = 0;
    std::optional<float> vehicleSpeed;

    static CitySpawnCenters capture(const CityCameraPose& camera, const CityPlayerPose& player,
                                    const CityVehiclePose* vehicle);
    // OG-473: the outer centre checkForDespawn reads for an object of this s_type (3: s_outterCenterCar GOT +0x44e0,
    // otherwise s_outterCenterCiv +0x2b94).
    std::array<float, 3> outerCenter(int32_t objectType) const;
    // GS3DStuff::checkForDespawn 0x2dd0c1's distance test of a SpawnPoint object (objectType 3: a car, its class's outer
    // centre s_outterCenterCar; otherwise s_outterCenterCiv): despawned once the squared distance reaches 32397042
    // (a car) or 9000000.
    bool despawns(int32_t objectType, const std::array<float, 3>& position) const;
    // OG-477: GS3DStuff::checkForDespawn 0x2dd0c1 for one SpawnPoint object on CityRender's path: whether it despawns.
    // Only s_type 3 (a car) and 5 (a pedestrian) are SpawnPoint objects here (bindSpawnGroups); any other throws. A live
    // car that is the player's (PlayerTest +312 / +316 / +368, 0x2dd29c..0x2dd2c2) is kept; a dead one (vt+0x54 isDead,
    // 0x2dd1b4) skips every keep (0x2dd1bc) and despawns by its distance like any car. The cop keeps (+428 3 with +356
    // 0x200, +240 3 with +344 0x1000) need controllers no SpawnPoint object has here (VEHICLE.md "OG-473").
    // OG-509: `flags4` the object's LevelObject +4 (bit 0x800 despawns at once, 0x2dd10e).
    bool checkForDespawn(int32_t objectType, const std::array<float, 3>& position, bool playerCar, bool dead,
                         uint32_t flags4 = 0) const;
};

// OG-480: one object of GameObjectManager list 0 on CityRender's path, in the list's Add order. GameObjectList::Add
// 0x314b0c appends at the tail (InsertAfter(tail)), so the list is in Add order: SpawnPoint::getSpawnObject adds a
// SpawnPoint object at its spawn (GameObjectManager::Add 0x3067b0), LevelObject::enable a level object at its Enable
// (0x316faa, selector 0); a despawn or disable removes it, a later Enable appends it again. `added` is the object's
// place in that sequence (CityPlayback::listZeroAdds); `kind` and `index` name it: a SpawnPoint slot, the payphone
// attacker, or a fight opponent (its CityOpening::actors index). OG-484: or the released production car (the
// CityPlayback car under its script Release, index 0), whose checkForDespawn 0x2dd0c1 runs at its own place: the
// walk hands it to the caller's non-slot update, as an NPC's.
struct CityListZeroObject {
    enum class Kind { spawnSlot, payphoneAttacker, fightOpponent, releasedCar };
    std::uint64_t added = 0;
    Kind kind = Kind::spawnSlot;
    size_t index = 0;
};

// OG-471: LevelObject +4 bit 7 (0x80) of a list-0 object on CityRender's path. Its setters in the original (every
// `orrs` of a #0x80-bit constant into a +4 word, llvm-objdump over the whole library): LevelObject::OnSpawn 0x317818
// (+4 |= 0x81, 0x31781a; the vt+0x18 SpawnPoint::spawn 0x3067d5 calls on every SpawnPoint object it hands out),
// Character::switchMoveAnimation 0x2f69c4 (the unnamed car an NPC got seated in, +0x1c NULL), SideMission::stop
// 0x346ff8 and TaxiSideMission::dropOff 0x347f66 (side-mission objects). LevelObject::enable 0x316f55 (a script Enable:
// the fight NPCs, the payphone attacker, the released production car) stores +4 |= 3 only, and CityRender runs no side
// mission and seats no NPC in an unnamed car, so only the SpawnPoint objects carry the bit.
bool cityListZeroObjectSpawned(const CityListZeroObject& object);
// OG-471: GSFailure::update's despawn after a death's PlayerTest::Respawn (0x2e226e..0x2e229a): GameObjectManager::
// GetFirst(0) (0x2e227a), each object's next (+0xc, 0x2e228e) read before its test, `lsls #0x18` of +4 (bit 7,
// 0x2e2290) and GameObjectManager::despawn 0x316579 (0x2e2296) of each set one. Returns the objects to despawn, in
// list 0's Add order.
std::vector<CityListZeroObject> cityFailureDespawnObjects(std::vector<CityListZeroObject> objects);

// OG-477: GS3DStuff::update's list-0 pass (0x2e0872..0x2e089a, 0x2e0b18..0x2e0b8e) over CityRender's SpawnPoint slots,
// in slot order. For each occupied slot: checkForDespawn 0x2dd0c1 first (`despawn` decides and releases; a despawned
// object takes nothing more this frame); then, kept, only when its +0x10 scene node is visible (vt+0x48, 0x2e0b26): a
// non-vehicle's Update (vt+0x6c, 0x2e0b44) right after its own check, a vehicle (s_type 3, 0x2e0b38) appended to
// s_vehicles (0x2e0b5c), whose Vehicle::Update runs after PlayerTest::Update (0x2e08a4). Returns s_vehicles in order.
struct CitySpawnWalkHooks {
    std::function<bool(size_t)> occupied;
    std::function<bool(size_t)> despawn;
    std::function<bool(size_t)> nodeVisible;
    std::function<int32_t(size_t)> objectType;
    std::function<void(size_t)> update;
};
std::vector<size_t> walkCitySpawnObjects(size_t slots, const CitySpawnWalkHooks& hooks);
// OG-480: the elapsed time of the frame's SpawnPoint pedestrian walks (their NPC::Update in the list-0 walk) and of
// presentCity's SpawnPoint::Update: GS3DStuff::update's frame time clamped to 0..250 ms, truncated to whole ms.
inline uint32_t cityPedestrianWalkElapsedMs(double deltaMs)
{
    return static_cast<uint32_t>(deltaMs < 0 ? 0. : deltaMs > 250 ? 250. : deltaMs);
}
// OG-480: the same pass over list 0 in Add order (`objects`, stably sorted by `added`): a SpawnPoint slot as above, a
// fight NPC (a level object: no SpawnPoint despawn on this path, its node visible) takes its NPC::Update
// (`updateNpc`) at its place. OG-418: `updateNpc` runs the NPC's own checkForDespawn first
// (CityPlayback::checkFightNpcForDespawn). Returns s_vehicles in order.
std::vector<size_t> walkCityListZero(std::vector<CityListZeroObject> objects, const CitySpawnWalkHooks& hooks,
                                     const std::function<void(const CityListZeroObject&)>& updateNpc);

// OG-473: GSBlockingTutorial's frame timing on CityRender's path. Application::_Update 0x2d4a01 runs the updatables,
// StateMachine::update 0x2d6368 (the top state's vt+0x18 only), then MenuManager::update 0x2e4e7d, whose
// RenderFX::UpdateCursor 0x3ef511 dispatches the frame's touches (RenderFX::SendEvent 0x3ef139 -> MenuFX::OnEvent ->
// Widgets::BlockingTutorial::OnEvent 0x2eebc5 -> Menus::BlockingTutorial::Notify 0x2ea3b9: MenuManager::pop). So:
//  - the frame a press dismisses the caption still has GSBlockingTutorial on top (no GS3DStuff::update): its press only
//    pops the menu (`press`);
//  - the next frame's StateMachine::update runs GSBlockingTutorial::update 0x2e0c89, which sees MenuManager::getDepth
//    back at its +4 and pops the state (dtor 0x2e0cd1: ScriptManager::resume; popState runs GS3DStuff::resume 0x2dc361);
//    that frame has no GS3DStuff::update either (`frameStart` returns true: pop now);
//  - the frame after it runs GS3DStuff::update again (and ScriptManager::update, so the paused script goes on).
// `blocked` is whether this frame's GS3DStuff::update does not run: GSBlockingTutorial on top as the frame started
// (`frameStart`'s `shown`); outside a frame, the caption as it is now. `blockedFrames` counts the frames frameStart
// found blocked (the regression probe of the gate).
struct CityBlockingTutorialFrame {
    bool menuPopped = false;
    std::optional<bool> blockedAtStart;
    std::uint64_t blockedFrames = 0;

    // StateMachine::update of one Application::_Update: `shown` is whether a GSBlockingTutorial caption is the top state.
    // Returns whether GSBlockingTutorial::update pops it in this update (its menu was popped by an earlier press).
    bool frameStart(bool shown)
    {
        blockedAtStart = shown;
        if (shown) ++blockedFrames;
        return std::exchange(menuPopped, false) && shown;
    }
    // MenuManager::update's dispatch of a press while the caption is up: Menus::BlockingTutorial::Notify's pop.
    void press(bool shown)
    {
        if (shown) menuPopped = true;
    }
    bool blocked(bool shownNow) const { return blockedAtStart.value_or(shownNow); }
    void frameEnd() { blockedAtStart.reset(); }
    // A production reset that removes the caption outright (no state pop pending).
    void clear() { menuPopped = false; }
};

enum class CityShopService { health, vest };

class RetailRandom48;

// OG-415: one Character as the ported melee AI reaches it in CityPlayback (NPC::Update 0x2ffe0d's attack branch,
// NPC::attackTarget() 0x2ff5d1, Character::attack / punch / kick / switchCombatAnimation and Character::punched,
// retail_npc.cpp / retail_character.cpp). The fields are the original words; COMBAT.md OG-415 lists them.
struct CityMeleeState {
    RetailAnimationClock clock;        // Character +124.. (currentAnimation is clock.animation; -1 when none)
    // OG-614: the player's Character::updateAnimation 0x2f3489 words (CityPlayerAnimationHost): +156 (0x2f3670..0x2f3678,
    // the Bip01-node's Z after the root sample, which PlayerTest::Update adds to the scene node's height at
    // 0x3053bc..0x3053e2) and the Bip01-node's translation after its setPosition (0x2f367a..0x2f368a: 0, 0, 0; none
    // before the first evaluation). The player's skeleton of a clip on its clock uses both (cityPlayerClockSkeleton).
    float rootHeight156 = 0;
    std::optional<std::array<float, 3>> rootPosition;
    uint32_t movementFlags = 0;        // Character +236
    uint32_t flags356 = 0;             // NPC +356 (0x40: attacking)
    int32_t punchIndex = 0, punchLast = 0, kickIndex = 5; // Character +224 / +228 / +232
    int32_t accuracy = 100;            // Character +252
    int32_t attackTime = 0, attackDelay = 0;              // NPC +340 / +344 (ctor 0)
    int32_t attackCount = 0, attackLimit = 0;             // NPC +396 / +400
    float turnStep = 10;               // NPC +432 (ctor 10)
    bool run436 = true;                // NPC +436 (ctor 1)
    bool attackState452 = false;       // NPC +452
    int32_t downMs = 0;                // NPC +448 (isDown time)
    uint32_t flags4 = 0;               // LevelObject +4 (bit 2: NPC::applyDamage applies)
    // OG-497: NPC +312 targetingCharacter is the Player (NPC::notifyTargeted(true, Player) 0x2fedad's store, from
    // PlayerTest::switchWeapon; the NPC ctor clears it, nothing else does).
    bool targetedByPlayer = false;
    // Character +260: "Player", a locoOpponents name, or none.
    std::optional<std::string> target;
    // OG-487: Character +260 when it is a car (NPC::SetTarget 0x3009d1's store of a Vehicle: ContactListener::Add's
    // characterVehicle, NPC::notifyAttacked from Character::hitByCar); NULL: none, or `target`'s Character. The pointer
    // is the car's identity only: it is read through the vehicle world (CityVehicleWorld::vehicleOf) while the car is in
    // it. vehicleTargetMaxHealth is the car's Vehicle maximum health at the store: a car that left the world is the
    // original's despawned pooled Vehicle, which Vehicle::OnDespawn 0x310e75's Vehicle::repair 0x30b9a4 (0x310ea4)
    // leaves alive with health = getMaxHealth (0x30ba6e..0x30ba78).
    const RetailVehicle* vehicleTarget = nullptr;
    int32_t vehicleTargetMaxHealth = 0;
    std::optional<std::array<float, 3>> searchOrigin; // NPC +360 (Enable 0x33b490 stores it for +428 == 5)
    std::array<float, 3> destination{};               // Character destination (setDestination 0x2f2105)
    int32_t destinationLimitSquared = 10000;          // Character +0x78 (setDestination's limit * limit)
    // OG-439: NPC::wait 0x2fd735's +348 duration (seconds) and +352 elapsed time (ms); the NPC ctor sets 0 and -1.
    int32_t waitDuration = 0, waitElapsed = -1;
    // OG-595: Character +188 / +192 of an NPC on its way to a car (NPC::goToVehicle 0x2fe169): the car (a car that left the
    // world: NULL, as Vehicle::cleanTargets 0x30a4e8 leaves it) and the door dummy's identity. A crew officer's or a
    // driver's seat stays CityPedestrianNpc::vehicle, which is the same word: he is never on such a way while he has it.
    std::weak_ptr<CityVehiclePhysics> approachVehicle;
    const void* entryDoor = nullptr;
    // Character +104, which Character::CheckDestination 0x2f2135 writes: kept only while +356 has 0x2800 (every other
    // walk goes to the destination itself, cityNpcMovementBranch).
    std::optional<std::array<float, 3>> adjustedDestination;
    int32_t lastAnimation = -1; // the last selected clip (shown, held, while the NPC is down at -1)
    // Port bookkeeping: NPC::attackTarget(LevelObject*) 0x2fe339 was issued for the current attack trigger
    // (ActorAttack, opcode 46, or a GuardController's state 8: OG-423).
    bool attackIssued = false;
    // OG-422: the NPC's Weapon (NPC +388), the WeaponManager::createWeapon 0x33172d object NPC::equipWeapon
    // 0x2fe269 builds: its type (+0x34, 0 Fists), metatype, clip (+0x3c), flag word (+0x58) and last shot time
    // (+0x5c). Each equipWeapon makes a new Weapon (clip = clipSize, lastShot 0, flags from Load).
    struct Weapon {
        int32_t type = 0;
        uint32_t metatype = 50;
        int32_t clip = 0;
        uint32_t flags = 0;
        uint32_t lastShot = 0;
        // OG-431: the device time of the last setVisible(true) (vt+0x50) Weapon::drawMuzzleFlash 0x330311 made on the
        // muzzle flash node (+0x64; [1]: the second gun's, +0x6c's flash), the one that restarts the flash timeline.
        // A new Weapon's flash is hidden (Weapon::loadWeaponFlash 0x3305c9's setVisible(false)). CityRender's flash
        // scene hides itself at its timeline's end (WepaonAnimCallback 0x3302fd, city_combat_draw.h).
        std::array<std::optional<uint32_t>, 2> muzzleShownMs{};
        // OG-504: the metatype of the gun whose flash muzzleShownMs is (each Weapon owns its flash: the Player's gun after
        // a switch, e.g. the Sniper, which has no flash, never shows the previous gun's).
        std::optional<uint32_t> muzzleMetatype;
    };
    Weapon weapon;
    std::optional<std::string> rememberedTarget; // NPC +316 (the seated target attackTarget() remembers)
    // OG-489: Character::die 0x2f2d95's Character::showBloodPuddle 0x2f2cd9 (b_isBloodOn: the pooled puddle under the
    // Character's scene at (0, 0, -13)) and its shadowNode->setVisible(false). CityRender draws no NPC shadow (open item).
    bool bloodPuddle = false;
    bool shadowHidden = false;
    // OG-490: Character +bloodPuddle, the scene showBloodPuddle grabbed from the renderer's puddle pool
    // (CityItemDrops::showBloodPuddle); NULL until then and again after Character::removeBloodPuddle.
    void* bloodPuddleNode = nullptr;
};

// OG-442: the NPC words of a SpawnPoint pedestrian (an NPC, s_type 5, from the SpawnPoint pool: every metatype of tag 5
// constructs a plain NPC, OBJECT_FACTORY_COVERAGE.md) that its body and ContactListener::Add 0x320351's car hit reach
// (VEHICLE.md "OG-442"). SpawnPoint::spawn 0x3067d5's OnSpawn (Character::OnSpawn 0x2f2bb5: +4 |= 2, LevelObject::OnSpawn
// 0x317819: +4 |= 0x81, then vt+0x7c NPC::init 0x2fdaad: Character::init 0x2f1715 (health = maximum health, +4 &= ~0x10,
// +236 = 0), +356 = 0, and Character::initPhysic 0x2f4465 because +4 bit 0 is set) gives every pedestrian its body.
// OG-489: the Character and NPC words the melee code (MeleeNpc: Character::hitByCar's clip, Character::shooted,
// NPC::die, Character::switchAnim) reads and writes are a CityMeleeState, as a fight NPC's: LevelObject +4
// (melee.flags4), NPC +356 (melee.flags356), Character +236 (melee.movementFlags), the Character clock (+124..),
// Character +260 when it names a Character (melee.target) and NPC +448 (melee.downMs). See VEHICLE.md "OG-489".
struct CityPedestrianNpc {
    const CityActor* actor = nullptr; // its metatype's actor: NPC::Load 0x2fdcfd's record (CityActor::npcRecord)
    uint8_t metatype = 0;             // LevelObject::GetMetatype (NPC::isCop 0x2fd635: 48, 49, 111, 161, 162)
    int32_t health = 0;               // Character +0xdc (Character::init: the record's maximum health +0xd8)
    CityMeleeState melee;             // OG-489: +4 the record's objectFields[0] | 0x83 at OnSpawn; +356 and +236 0
    // (OG-487: Character +260 when it is a car is melee.vehicleTarget, as a fight NPC's.)
    // Character::setDestination 0x2f2105 (ContactListener::Add / Persist's retarget against an ownerless body).
    std::optional<std::array<float, 3>> destination;
    int32_t destinationLimitSquared = 0;
    // CityPlayback::spawnPedestrianBody made its body (no vehicle world or no player at the spawn: none). OG-489: false
    // again after NPC::Update's dead release (Character +0xb4 = 0, 0x30001a).
    bool physic = false;
    // OG-489: NPC +420, the dead body's fade timer: NPC::clean 0x2fd869 stores -5000 (0x2fd884; SpawnPoint's
    // CreateAllSpawnInstances and every despawn clean the pooled NPC), so a dead pedestrian lies 5 s before its 3 s fade.
    int32_t cleanTimer = -5000;
    // OG-489: NPC::Update 0x3007f4's GS3DStuff::SetMaterialType(node, 25) and SetAlpha(node, alpha, 0) of the fade
    // (nullopt: NPC::clean's 255 and material 0). OG-490: CityRender draws the spawn mesh with it (cityFadedSurface).
    std::optional<uint8_t> fadeAlpha;
    // OG-501: the random-edge cursor of its PhysicAttributes' PhysicInfo[0] (RetailHeightState::RandomEdge: PhysicInfo
    // Reset's words, SpawnPoint::spawn's PhysicAttributes::Init 0x3200f9), which PhysicAttributes::GetNextRandomPos
    // 0x31cf75 reads and advances. Only the CivPassiveController's flee (switchState(5)) calls it on CityRender's path:
    // the CityPedestrianWalk stand-in for NPC::goToNextPoint's walk keeps its own destination and does not advance it.
    struct RandomEdge {
        uint16_t edge = UINT16_MAX;
        uint16_t buffer = UINT16_MAX, indexOffset = UINT16_MAX; // the cursor triangle (CityNavigation::TriangleRef)
        uint16_t laneOrdinal = 1;
        bool intersectionSeen = false;
    } randomEdge;
    // OG-537: Character +188 (vehicle) of a crew NPC GameObjectManager::spawnNPCInVehicle 0x316331 seated in a police car
    // (Character::initInVehicle 0x2f48b1's setVehicle) until Character::exitVehicle 0x2f6001's setVehicle(0): the car's
    // CityVehiclePhysics (a SpawnPoint car's). Empty for every pool pedestrian and for a crew NPC out of its car.
    std::weak_ptr<CityVehiclePhysics> vehicle;
    bool inVehicle = false;   // Character +188 non-NULL (`vehicle` is its car while that lives)
    bool hidden = false;      // Character::hide 0x2f31bd / show 0x2f4659 (the scene node's visibility: not drawn)
    bool word256 = false;     // Character +256 (Character::getOutOfVehicle stores 1, exitVehicle 0)
    bool exitMark289 = false; // Character +289 (getOutOfVehicle's markExit, read by exitVehicle)
    // CityPedestrianNpc from its metatype's actor at its spawn (throws without the actor's NPC record).
    static CityPedestrianNpc spawned(const CityActor& actor, uint8_t metatype);
};
// OG-489: the clip CityRender draws a pedestrian with while NPC::Update's own clips hold it (a car hit's 17..21, lying
// down, the 164 get-up, a shot's flinch or death clip; the clock's clip as cityMeleeClip shows it); {NULL, 0}: the
// CityPedestrianWalk stand-in's walk or idle.
std::pair<const CityAnimationClip*, double> cityPedestrianClip(const CityPedestrianNpc& npc);

class CityBloodSplash; // OG-668 (city_blood_splash.h): Character::m_bloodSplash

// OG-490: the GameObjectManager and SceneNodeManager owners NPC::die reaches on CityRender's path. The renderer binds
// its item world (CityItemWorld, city_items.h: the GameObjectManager's Items, their scene pools, the pickable
// proximity and the pickup, and Character::loadBloodObjects' puddle pool).
class CityItemDrops {
public:
    virtual ~CityItemDrops() = default;
    // Item::drop(int, vector3d, int) 0x2fc851: NPC::die 0x2ff01d passes the Weapon's metatype with amount 0, or 16 with
    // the cash.
    virtual void dropItem(int32_t metatype, const std::array<float, 3>& position, int32_t amount) = 0;
    // Character::showBloodPuddle 0x2f2cd9's b_isBloodOn part over the Character's +bloodPuddle word (the pooled scene).
    virtual void showBloodPuddle(void*& puddle) = 0;
    // Character::removeBloodPuddle 0x2f172d (Character::clean 0x2f1b95) over the same word.
    virtual void removeBloodPuddle(void*& puddle) = 0;
    // OG-668: PlayerTest +156 of this update, the height of the player's scene node above the ground. An Item lies at the
    // GetPosition of the NPC that dropped it, which is that high too, and checkPickableProximity's box on foot
    // (0x2deba1: 100 cm on every axis) reads the player's GetPosition.
    virtual void playerRootHeight(float) {}
    // OG-668: Character::loadBloodObjects' other pool and m_bloodSplash. NULL: this owner draws none, and the playback
    // records the calls (CityPlayback::bloodSplashRecord).
    virtual CityBloodSplash* bloodSplash() { return nullptr; }
};

// OG-496: Application +0x50, the Player's WeaponManager, as CityPlayback's player reaches it (CityRender's
// CityPlayerWeapons, city_items.h). PlayerTest::getWeapon 0x301745 / WeaponManager::getCurrentWeapon 0x3314b9 is the
// weapon the player attacks, locks and is drawn with; Weapon.cpp's device, sound and scene callees of the player's
// Weapons (Weapon::isReady / shoot / reload / drawMuzzleFlash) reach the RetailWeaponHost the playback binds for the
// call (bindWeaponScene); outside such a binding they throw.
class CityPlayerArmory {
public:
    virtual ~CityPlayerArmory() = default;
    // Application +0x50 after GS3DStuff::load step 9 (WeaponManager::init), else NULL.
    virtual RetailWeaponManager* weaponManager() = 0;
    // LevelObject::GetMetatype 0x316a51 of one of its Weapons (the metatype WeaponManager::init created it from).
    virtual uint32_t weaponMetatype(const RetailWeaponState& weapon) = 0;
    // The Weapon.cpp callees of the player's Weapons until the next call (NULL: none bound).
    virtual void bindWeaponScene(RetailWeaponHost* host) = 0;
    // OG-497: Application +0x4c CHudManager::switchWeapon() 0x3238ad (nextWeapon(1), setWeaponAnim, swapWeapon,
    // Ammo::setWeapon) and switchWeapon(int) 0x323d19, as PlayerTest::switchWeapon 0x3016b5 calls them.
    virtual void hudSwitchWeapon() = 0;
    virtual void hudSwitchWeapon(std::int32_t id) = 0;
};
// OG-496: whether CityRender's player (`player`, its combatClips: cityMeleeClipNames) carries every clip Character.cpp
// selects for a player (category 8) holding `weapon`: Character::ready 0x2f26ad, goToCombatIdle 0x2f257d, shoot
// 0x2f55d1's shot clip, setReloadAnimation and goFromCombatToIdle 0x2f27c9's return, for a gun (Weapon::isGun 0x330399).
// OG-498: the one-handed (1 / 5), dual (2 / 6) and two-handed (3 / 4) guns; a two-handed weapon (Weapon::isTwoHanded
// 0x330391) also needs Character::getSpecificAnimation 0x2f1a31's two-handed idle 166 and run 189 (the player's own
// idle and run with it). The sniper (8) and the projectile (7) are not carried (open items: no sniper mode, no Rocket).
bool cityPlayerGunCarried(const CityActor& player, const RetailWeaponState& weapon);
// OG-498: the Player's getSpecificAnimation(request) 0x2f1a31 in context 0 (PlayerTest's Character +212 is 0) with the
// weapon it attacks with (MeleeGun::playerWeapon: a carried gun, else Fists): a carried two-handed gun maps 165 -> 166,
// 188 -> 189 (and the other two-handed requests); otherwise the request itself.
int32_t cityPlayerSpecificAnimation(const struct CityPlayback& playback, const CityActor& player, int32_t request);

// OG-422: the active BulletTraceManager records (0 .. activeTraces - 1) of a playback's armed NPC shots.
struct CityBulletTraceRecord {
    std::array<float, 3> start, target;
    bool showImpact = false;
};
std::vector<CityBulletTraceRecord> cityBulletTraces(const struct CityPlayback& playback);
// OG-431: the scene pass of GS3DStuff's BulletTraceManager on CityRender: OnRegisterSceneNode 0x2f035d (it registers
// pass 6 only while traces are active) and, when it registered, render 0x2f09c5, whose camera and driver calls reach
// the playback's bound `bulletTraceView` (CityRender's city_combat_draw.h). Returns whether it rendered.
bool cityRenderBulletTraces(struct CityPlayback& playback);

// OG-431: an armed Character CityRender draws this frame: its NPC +388 Weapon and the absolute transformations of the
// hand nodes NPC::equipWeapon 0x2fe269 hangs the gun scenes from (NPC::attachWeaponToHand 0x2fd4bd: the main gun under
// r_h_weapon-node NPC +328, a double weapon's second gun under l_h_weapon-node NPC +324) on the skeleton CityRender
// draws the body with (poseCityActors). Only bodies on the melee AI clock with health carry one (COMBAT.md OG-431).
struct CityArmedHand {
    std::string name;
    uint32_t metatype = 0; // its CityWeaponMetatype (a doubleWeapon draws the second gun in leftHand)
    std::array<float, 16> rightHand{}, leftHand{}; // irr::core::matrix4 (column-major)
    std::array<std::optional<uint32_t>, 2> muzzleShownMs{}; // CityMeleeState::Weapon::muzzleShownMs
};

// OG-415: the clip and time a melee clock shows (its held last clip while down); no clip before its first selection.
std::pair<const CityAnimationClip*, double> cityMeleeClip(const CityActor& actor, const CityMeleeState& melee);
// OG-487: whether CityRender draws a fight NPC or the payphone attacker from its melee clock for a car hit, over the
// defeat clip and the ranged model's aim: alive with NPC::setHitByCar's +356 0x400 (until the 164 get-up ends), or dead
// after a Character::die (+236 0x2000 / 0x4000: Character::hitByCar's NPC::die(false); CityRender's other deaths run
// none and draw the defeat clip).
bool cityCarHitClipShown(int32_t health, const CityMeleeState& melee);
// OG-457: the clip and time CityRender draws the player with from its Character clock (playerCombat): any clip there
// (the punched reactions 83..86 / 162 / 164, Character::punch / kick's 90..95 / 144, the combat idle 89 and 96, its
// way back to the idle); none at -1 (PlayerTest's own animations: the idle 165, the run) or without the clip.
std::pair<const CityAnimationClip*, double> cityPlayerCombatClip(const CityActor& actor,
                                                                 const struct CityPlayback& playback);
// OG-461: the frame's virtual stick events from the on-foot movement (Win32TouchInput::movement): a held movement is
// an EvStickMove with a magnitude above 0, its return to none EvStickReleased. `active` is the stick reaching the
// player's handler at all: on foot, no blocking tutorial and no cinematic (COnFootControlHandler::onEvent 0x32ed5d
// returns in one). `wasHeld` is the previous frame's move, updated here.
struct CityStickEvents {
    bool moved = false;
    bool released = false;
};
CityStickEvents cityStickEvents(bool active, bool held, bool& wasHeld);


struct CityFightOpponent {
    CityPlayerPose pose;
    CityMeleeState melee; // OG-415: the melee AI's Character / NPC words
    int32_t health = 100;
    double defeatMs = 0;
    // An NPC::attackTarget(LevelObject*) 0x2fe339 is due or was issued: ActorAttack (29, the first update issues
    // it on the player), opcode 46 (0x33ac02) or a GuardController's state 8 (both issue it at once). OG-423: no
    // hit sets it any more; NPC::notifyAttacked's EvNPC 9 reaches only an AIManager controller.
    bool attacking = true;
    bool taggedForKill = false;
    std::optional<std::string> rangedTarget;
    enum class Side { neutral, friendly, hostile };
    Side side = Side::neutral;
    bool aiming = false;
    bool scriptedMelee = false;
    double shotCooldownMs = 0;
    bool disablePending = false;
    bool disabled = false;
    // OG-697: a target of the tail's mission conditions (script 25's Loco_00 of SpyTarget and Loco_01): the mission's scene moves and draws him, so he takes
    // no NPC::Update of his own; the player's lock, shots, punches and the cars and explosions reach him as any other.
    bool spied = false;
    // OG-181: NPC +424 (the actor's NPC::Load faction word; AttackAsGood/Bad store 1 / 2).
    std::optional<int32_t> faction;
    // OG-480: the NPC's place in GameObjectManager list 0: the CityPlayback::listZeroAdds sequence its Enable
    // (LevelObject::enable 0x316faa -> GameObjectList::Add 0x314b0c, which appends) took (spawnFightOpponent).
    std::uint64_t listZeroAdded = 0;
};

// OG-435: the Vehicle (VEHICLE.md "OG-435") of a CityRender car that is not the CityPlayback car: a SpawnPoint traffic
// or parked car, the race rival, the Cooper's car. It lives in its terrain's PhysicAttributes::s_world with the
// CityPlayback car's Vehicle, and the CityPlayback car's frame steps them all (CityVehicleWorld). A car a CityRender
// mover drives follows the mover (CityVehiclePhysics::follow); a parked car is the Vehicle alone.
struct CityVehicleBody {
    std::shared_ptr<CityHeightmapContext> context; // the world `physics` lives in (declared first: outlives it)
    std::shared_ptr<CityVehiclePhysics> physics;
    // Vehicle::Load / OnSpawn (CreateBody 0x30fac9) at the pose, when the car has no Vehicle in the terrain's world.
    void attach(const CityActor& actor, const CityTerrain& terrain, const std::array<float, 3>& position, float yaw,
                std::optional<size_t> groundTriangle, bool following, std::optional<int32_t> health = std::nullopt);
    // Before the mover's frame: true when the mover moves the car; false when the pose words now hold the Vehicle's
    // pose (a parked car, or a held follower: CityVehiclePhysics::follow).
    // A follower whose hold just ended first takes the Vehicle's pose, then moves from there.
    bool moverFrame(const CityTerrain& terrain, std::array<float, 3>& position, float& yaw,
                    std::optional<size_t>& groundTriangle);
    // After the mover's frame: the Vehicle follows the mover's pose; a car whose hold began writes the Vehicle's pose
    // back instead. Returns true when the car followed.
    bool follow(const CityTerrain& terrain, std::array<float, 3>& position, float& yaw,
                std::optional<size_t>& groundTriangle, double deltaMs);
    CityVehicleFrame frame() const;
    // OG-469: SpawnPoint::spawn 0x3067d5's car part. OnSpawn (attach: Vehicle::init -> CreateBody at the spawn pose,
    // PhysicAttributes::Init on its ground triangle); a parked group (11, cmp #0xb at 0x3069a6) stops there. A traffic
    // group (3) then gets Vehicle::setSpeed 0x3069ac and AIManager::addAI(vehicle, 0) 0x3069ba (spawnTraffic, one
    // GetNextRandomPos lrand48 from playback.random48, inside the playback's AiScope). OG-531: a car of kind 3 (+240)
    // gets its CopVehicleController there (AIManager::addAI 0x340398); its pursuit's on-foot target is the AIManager's
    // player LevelObject (adoptPlayerScene at the player's pose). Returns true when the vehicle AI drives the car (its
    // pose is then the Vehicle's: moverFrame answers false).
    bool spawn(const CityActor& actor, const CityTerrain& terrain, const std::array<float, 3>& position, float yaw,
               std::optional<size_t> groundTriangle, int32_t groupType, CityPlayback& playback, const CityOpening& opening);
};

struct CityRace {
    explicit CityRace(const CityVehiclePose& initial) : rival(initial) {}
    // Race::evaluate 0x338891: the player's checkpoint progression and the opponent's finish. OG-460: `player` is the
    // car of PlayerTest::getVehicle (the vehicle word), NULL when the player holds none. OG-441: the rival is driven
    // by its Vehicle's VehicleController (CityVehiclePhysics::raceOpponent); `rivalWaypoint` is its Vehicle's
    // getCurrentWaypoint and `rivalFinished` Race::evaluate's opponent test (path size == current waypoint).
    bool update(const CityPostFightScene::MissionCheckpoint& route, const CityVehiclePose* player,
                std::int32_t rivalCurrentWaypoint, bool rivalFinished);

    CityVehiclePose rival;
    CityVehicleBody rivalBody; // OG-435
    bool rivalStarted = false; // OG-441: Race::addOpponent ran (the rival's Vehicle has its path and controller)
    size_t playerWaypoint = 0, rivalWaypoint = 0;
    int rank = 0;
    bool finished = false;
};

// OG-539: a blocking cinematic command of a timeline cinematic's script section, at its scene time. CinematicStart (15,
// Script::executeCommand 0x33b614) runs setState(1) at 0x33bd84 and then (0x33bd94 -> 0x33b62c) returns 0 until
// ScriptManager +16 is 2, which ScriptManager::update's bar switch stores (setState(2) at 0x33f936) once the +0x2c
// AnimObject's +88 bars-down animation is over (0x33f91c..0x33f932); CinematicEnd (16, 0x33b3e6) runs setState(3) at
// 0x33c16c and then returns 0 until +16 is 0 (0x33b3f4), which the bar switch stores (0x33f958) once the +84 bars-up
// animation is over (0x33f93e..0x33f954). So the script's next commands wait for the span: the timeline's clock is held
// at the command until the block is released (cityTimelineBlockReleased). `afterDialogue`: the block comes after the
// dialogue lines at its own time (a 16 directly after a Dialog), not before them (a 15 before the scene's first Dialog).
// In scripts 17..36 no Dialog shares a 15's time before it and none shares a 16's time after it.
struct CityTimelineBlock {
    uint32_t timeMs = 0;
    bool afterDialogue = false;
};

// OG-539: a timeline block's release (CityTimelineBlock): nullopt while +16 holds it; once released, the frame time left
// after the retail update whose bar switch released it (the commands after the block run from there).
using CityTimelineRelease = std::function<std::optional<double>(size_t)>;

// OG-556: the scene-time spans of one timeline cinematic run whose commands Script::execute read while ScriptManager
// +0x14 was set (areBlockingCommandsSkipped 0x33d03d, after skipCutscene 0x33d3f1): each span is (from, to], the clock
// before and after an advance with `skipping` (CityPlayback::advance), so a command at a span's start had already run
// and one at its end was read in the skipped run. The commands that test +0x14 consult it at their time:
// ActorWalkTo / ActorRunTo (25 / 26: 0x33b394 / 0x33b1fc -> ScriptManager::moveObject 0x33f0f9 at 0x33ba06 / 0x33bac0)
// and CarDriveTo (52: 0x33ab0a -> moveObject at 0x33ba96) place their object on the target at once instead of moving it
// (cityCinematicWalkSkipped, cityCinematicVehiclePose); CamSet (12: 0x33b5e8) enters mode 3 with transition 0.0f
// (literal 0x33b77c) instead of argument2 / 1000.0f (CityCameraTimeline::advance).
struct CityCinematicSkips {
    std::vector<std::pair<double, double>> spans;
    bool skipped(double commandMs) const;
    bool empty() const { return spans.empty(); }
};

// OG-579: a level car (a named Vehicle a script enabled, or the opening's) that is in the world while another car is the
// CityPlayback car. In the original every car is a Vehicle in the GameObjectManager lists and PlayerTest +0xc0 only points at
// one of them; CityPlayback::vehicle is the car the player drives (or the running script's car while the player is on foot),
// and every other level car lives here with its own Vehicle. `pose` is the same CityVehiclePose (its physics included), so a
// car changes places without losing a word. LevelObject +4 bit 0x400: `released` (Release, opcode 23) or pose.rewindKept.
struct CityLeftCar {
    size_t actor = 0; // opening.actors
    CityVehiclePose pose;
    bool released = false;
    bool disposable() const { return released || pose.rewindKept; }
};

struct CityPlayback {
    double elapsedMs = 0;
    std::optional<CityRace> script33Race;
    size_t nextDialogue = 0;
    std::optional<size_t> activeDialogue;
    std::vector<double> dialogueHoldMs;
    // OG-539: the timeline's blocking cinematic commands (CityTimelineBlock): the next one not reached yet, and the one
    // the clock is held at until it is released.
    size_t nextBlock = 0;
    std::optional<size_t> heldBlock;
    // OG-556: this timeline run's skipped command spans (CityCinematicSkips), recorded by advance(..., skipping).
    CityCinematicSkips skippedCommands;
    std::optional<CityPlayerPose> player;
    std::optional<double> timeAfterCheckpointMs;
    std::optional<CityVehiclePose> vehicle;
    // OG-148: the player Character's camera offset (Character get/setCameraOffset vt+0xcc/+0xc8).
    // PlayerTest::ResetPlayerTest sets (0,1,0); FollowCamera init, resync and drag rewrite it.
    std::array<float, 3> playerCameraOffset{0, 1, 0};
    // OG-179: PlayerTest facing (Character +0x38). ResetPlayerTest stores GetFront() into it
    // (storeTeleportedPlayerFacing). OG-618: Character::updateAnimation's +150 directional branch reads its X / Y
    // (CityPlayerAnimationHost::animationStoredDirection); the pose yaw still drives the walk.
    std::array<float, 3> playerFacing{0, 0, 0};
    // OG-622: PlayerTest +308 (0x134; the ctor's 0): PlayerTest::move's camera offset weight.
    float playerUnknown308 = 0;
    // Explosion::s_cameraShakeTimer (ms). drawExplosion sets 1000; CameraManager::update decays it.
    float cameraShakeTimer = 0;
    bool enteredVehicle = false;
    double timeAfterEntryMs = 0;
    bool payphoneActive = false;
    bool payphoneReached = false;
    bool scriptedVehicleExit = false;
    // OG-604: the car button is the CDrivingControlHandler's (CityRender's cityDrivingButtonRaise), so drive()'s
    // `interact` no longer exits a seat. False (a playback no CityRender drives, or OPENGANGSTAR_OG527_LEGACY_EXIT=1):
    // the pre-OG-604 stand-in exit (`interact` below 90 cm/s, the 210 cm side ground test).
    bool carButtonOnHandler = false;
    // OG-602: the walk to the car door is PlayerTest's (CityRender's door feed runs RetailPlayer::updateMoveTo, the one
    // PlayerTest::moveTo body): drive() no longer enters at the press; it reports the press (carEnterPressed) for
    // PlayerTest::initDriving, and the door animation starts from updateCarInteraction case 1's Vehicle::openDoor
    // (beginPlayerCarEntry). False (a playback no CityRender drives, no player car clips, or
    // OPENGANGSTAR_OG602_LEGACY_DOOR_FEED=1): drive()'s immediate entry at the press.
    bool doorWalkOnPlayerTest = false;
    // OG-602: this frame's car button reached the on-foot handler (drive() past its gates, carButtonAccepted) with the
    // car not occupied; the door feed's enter press. Reset by the caller before drive() (OG-623: before
    // stepPlayerDoorBeforeFeed, which reports it with doorStepBeforeDrive).
    bool carEnterPressed = false;
    // OG-623: CityRender's door feed runs in PlayerTest::Update's place (the move-to block 0x304f5a..0x305354 and
    // updateCarInteraction 0x3054b2 before updateAnim 0x30539a and CControlManager::update 0x304fc2, all before
    // GS3DStuff::update's b2World::Step 0x2e095a): the caller ran stepPlayerDoorBeforeFeed (the door clip's advance and
    // the enter press) and the feed before drive(), so drive() neither advances the door clip nor reads `interact`.
    // Set by the caller each frame; false (a playback no CityRender drives, the legacy door feed, or
    // OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER=1): drive() advances the door clip and reports the press itself.
    bool doorStepBeforeDrive = false;
    // OG-602: Character destination (+0x60, setDestination by PlayerTest::moveTo 0x3024b4) and adjustedDestination
    // (+0x6c, PlayerTest::Update's CheckDestination 0x304f46, read by moveTo 0x3024cc) of the player.
    std::array<float, 3> playerDestination{0, 0, 0};
    std::array<float, 3> playerAdjustedDestination{0, 0, 0};
    // OG-615: Character +0x74 (PlayerTest +0x78), Character::CheckDestination's reachable byte (no production reader
    // yet: PlayerTest::moveTo reads adjustedDestination only).
    bool playerDestinationReachable = false;
    // OG-602: moveTo's run (anim 188, setAnim's force = Character +149) moves the player this frame (runPlayerMoveTo):
    // walk() leaves the pose's run clip to it. OG-614: the run is on the player's Character clock
    // (playerMoveToRunAnimation).
    bool playerMoveToRun = false;
    std::optional<CityActorAttack> payphoneAttack;
    std::optional<CityPlayerPose> payphonePursuer;
    CityMeleeState payphoneMelee; // OG-415: the payphone attacker's melee AI words
    // OG-415: the player Character's animation words the melee AI reads and Character::punched writes (its punched
    // reactions 83..86 / 162, -1 and 164; PlayerTest's other animations are not on this clock).
    CityMeleeState playerCombat;
    // OG-415: device->getTimer()->getRealTime() for the melee AI (the playback's accumulated frame time, ms),
    // lrand48 (the application stream, bound by the renderer each frame), the sounds the AI played this frame
    // (SoundManager playEx ids, drained by the renderer), NPC::triggerCombatSFX's s_combatSFXTimer and the
    // Character::m_bloodSplash position last shown (OG-668: drawn by the renderer's CityItemDrops::bloodSplash).
    uint32_t meleeRealTimeMs = 0;
    // OG-480: GameObjectList::Add 0x314b0c's order of list 0: the last sequence number handed out (nextListZeroAdd) to
    // an object appended to list 0 (a SpawnPoint spawn, a fight opponent's Enable, a payphone NPC's Enable).
    std::uint64_t listZeroAdds = 0;
    std::uint64_t nextListZeroAdd() { return ++listZeroAdds; }
    // OG-482: the list-0 place of each payphone cinematic NPC script 17 enabled (its Enable: LevelObject::enable
    // 0x316f55 appends a disabled object through GameObjectManager::Add 0x31502c; Loco_00's level record has +4 0x244,
    // bit 0 clear, so it is disabled until then). A Disable takes it out. The payphone attacker's list-0 place.
    std::map<std::string, std::uint64_t, std::less<>> payphoneEnabled;
    RetailRandom48* random48 = nullptr;
    std::vector<int32_t> meleeSounds;
    int32_t combatSfxTimer = 0;
    std::optional<std::array<float, 3>> bloodSplash;
    // OG-668: the splash of a playback without the renderer's item world (CityBloodSplashRecord), created by its first
    // Character's hit. Copies of this playback share it (detachedCopy does not).
    std::shared_ptr<CityBloodSplash> bloodSplashRecord;
    // OG-422: NPC +392 (the weapon type NPC::equipWeapon creates) of the NPCs an NPCWeapon (82, 0x33a616:
    // NPC::SetWeapon 0x2fda11) set this session, by name; any other NPC keeps NPC::Load's record value. The NPC
    // objects outlive their scripts, so the value carries through a chain of scenes.
    std::map<std::string, int32_t, std::less<>> npcWeaponTypes;
    // OG-422: the armed NPCs' Character::shoot 0x2f55d1 output: GS3DStuff's BulletTraceManager (PlayBulletTrace
    // 0x2f083d draws lrand48; OnAnimate 0x2f064d each fight update; OG-431: CityRender renders it), the shots
    // Weapon::shoot fired, the last CHudManager hit warning side and the last Weapon::drawMuzzleFlash origin.
    std::shared_ptr<CityBulletTraces> bulletTraces;
    uint32_t npcShots = 0;
    std::optional<int32_t> hitWarning;
    // OG-431: every CHudManager hit warning side Character::shoot raised since the renderer last took them (the
    // HitWarning::hit timers CityRender's CHudManager starts), and the renderer's BulletTraceManager impact scenes and
    // driver (city_combat_draw.h; NULL: the impact calls are only recorded and render throws).
    std::vector<int32_t> hitWarnings;
    RetailBulletTraceHost* bulletTraceView = nullptr;
    std::optional<std::array<float, 3>> muzzleFlash;
    // OG-422: CameraManager::getPosition 0x331ff1 / getLookAt 0x332001 of the renderer's last camera update (the
    // CHudManager hit warning Character::shoot raises when it hits the player); bound by the renderer each frame.
    std::optional<std::array<float, 3>> cameraPosition, cameraLookAt;
    // OG-423: Factions::s_factions (the renderer's one table, CityRender::factions), read by
    // GameObjectManager::getAttackableTarget 0x3160d9 and NPC::isHostileTo 0x2fe0e9; bound by the renderer.
    const RetailFactions* factions = nullptr;
    // OG-423: the AIManager (EventManager, controllers) of the fight NPCs Enable gave a controller (city_view.cpp);
    // created at the first one. Copies of this playback share it (detachedCopy does not).
    std::shared_ptr<CityFightAi> fightAi;
    // OG-501: the SpawnPoint pedestrians' side of the AIManager (city_view.cpp): the NPC of each controller
    // SpawnPoint::spawn's AIManager::addAI(npc, 0) 0x306966 gave a pedestrian (addPedestrianAi). Created at the first
    // one. Copies of this playback share it (detachedCopy does not).
    std::shared_ptr<CityPedestrianAi> pedestrianAi;
    // OG-463: the session's one AIManager and EventManager (CityAiManager, city_vehicle_physics.h): the fight NPCs'
    // controllers (fightAi is its NPC side) and the CityRender cars' VehicleControllers (the vehicle world binds it in
    // stepVehiclePhysics / bindAiWorld). Created at the first use; copies share it (detachedCopy does not).
    std::shared_ptr<CityAiManager> ai;
    std::shared_ptr<CityAiManager> aiManager();
    // OG-463: PlayerTest::getVehicle 0x301231 as the AI reads it (the CityPlayback car while it answers true). The
    // renderer binds the native PlayerTest's (cityPlayerVehicleIsPlaybackCar); empty: the car's occupancy.
    std::function<bool()> playerHoldsCar;
    // OG-635: +0xf0 bit 0x400 (the car's occupancy) with PlayerTest::getVehicle non-NULL, the pair most vt+0xbc call sites
    // test: false in a cinematic while +0x178 is clear, unless blocking commands are skipped, and during the entry clips,
    // where the occupancy is already set and the native PlayerTest holds no vehicle yet.
    bool playerSeatedInHeldCar() const { return vehicle && vehicle->occupied && (!playerHoldsCar || playerHoldsCar()); }
    // OG-646: PlayerTest +0xf0 bit 0x400 itself, as MissionConditionStayWithin::evaluate 0x338236 reads it: the renderer
    // binds the native PlayerTest's (RetailPlayer::flags240 & inVehicleFlag). Empty: the car's occupancy. During the exit
    // clip the occupancy is still set while stopDriving 0x3047ee has cleared the bit.
    std::function<bool()> playerInVehicleFlag;
    // OG-646: the mission conditions' own position reads for a player who stands at `own`: `frame`.playerPosition is
    // StayBetween's (retailStayBetweenPlayerPosition), stayWithinPosition StayWithin's (retailStayWithinPlayerPosition).
    void missionConditionPlayer(RetailMissionConditionSlots::Frame& frame, const std::array<float, 3>& own) const;
    // OG-485: PlayerTest +372 (the car-interaction state) as ContactListener::Add's player guard reads it (0x320404):
    // the renderer binds the native PlayerTest's. Empty: reached by a contact, throws.
    std::function<int32_t()> playerCarState372;
    // OG-636: PlayerTest +0xf0 bit 0x400 (updateCarInteraction case 5's orr 0x3042b4, stopDriving's bic 0x3047ee) as
    // playerTestMeshHidden reads it for the driving half of +0xf0 bit 0x800: the renderer binds the native PlayerTest's
    // (RetailPlayer::flags240 & inVehicleFlag). Empty: the car's occupancy.
    // OG-639: the bit itself, stored by playerTestHideMesh: the renderer binds the native PlayerTest's
    // RetailPlayer::flags240 & 0x800 (& inVehicleFlag under OPENGANGSTAR_OG639_LEGACY_NO_MESH_BIT=1; the car's occupancy
    // without the player car clips, no native PlayerTest).
    std::function<bool()> playerTestSeatFlag;
    // OG-639: the native PlayerTest's copy of PlayerTest +0xf0 (RetailPlayer::flags240) as playerTestHideMesh stores bit
    // 0x800 into it (true: orr, false: and 0xfffff7ff). The renderer binds it with the player car clips (the native
    // PlayerTest, whose flags240 PlayerTest::Respawn's 0x304a2e store also zeroes only then). Empty: no native PlayerTest.
    std::function<void(bool)> playerTestMeshStore;
    // OG-531: PlayerTest +312 (nearVehicle, false) / +368 (moveToTarget, true) as the AIManager reads them
    // (CityAiManager::Player::object312 / object368): NULL for the empty word, the CityPlayback car's Vehicle for the
    // word naming it, CityAiManager::foreignObject for an object the AI holds no LevelObject for. The renderer binds the
    // native PlayerTest's words. Empty: reached, throws.
    std::function<RetailLevelObject*(bool moveToTarget)> playerObjectWord;
    // OG-485: the Characters' persistent Box2D bodies in the vehicle world of the terrain's heightmap (VEHICLE.md
    // "OG-485"): PlayerTest's (PlayerTest(b2World*) 0x303701) and each fight NPC's and the payphone attacker's from its
    // Enable (Character::initPhysic 0x2f4465) until its disable or NPC::Update's dead release. A Character's position is
    // its body's (Character::updatePosition 0x2f42cd): the player's after the world frame's physics loop
    // (PlayerTest::UpdateSceneNode 0x2e0ad2), an NPC's in its NPC::Update (NPC::UpdateSceneNode 0x2fffce); its walk and
    // root motion set the body's velocity. A copy (detachedCopy) has none; copies of a playback share them.
    std::shared_ptr<CityCharacterBodies> characterBodies;
    // OG-485: create, bind and release the bodies for this frame's Characters (no heightmap: none). `create` false (the
    // walk's and the NPC::Update's calls): only while the renderer has enabled them (a playback stepped by no world
    // frame, as a unit test's, keeps the pre-OG-485 poses).
    void prepareCharacterBodies(const CityOpening& opening, const CityTerrain& terrain, bool create = true);
    // OG-485: the vehicle world's frame count while this playback has a body (nullopt: no body).
    std::optional<std::uint64_t> characterWorldFrames(const CityTerrain& terrain) const;
    // OG-485: GS3DStuff::update's physics part when no car stepped the world since `before` (characterWorldFrames
    // before the frame's drive): CityVehicleWorld::stepCharacters around the player. Returns whether it stepped.
    bool stepCharacterWorld(const CityOpening& opening, const CityTerrain& terrain, double deltaMs,
                            std::optional<std::uint64_t> before);
    std::size_t characterBodyCount() const;
    // OG-487: the live persistent body of a Character by its body key ("Player", a fight NPC's name, "payphone:" and the
    // payphone attacker's name; NULL: none): the tests' way to its ContactListener host.
    CityCharacterBody* characterBody(std::string_view key);
    // OG-485: frames whose world frame stepCharacterWorld ran, and car hits ContactListener::Add's characterVehicle
    // delivered to a CityPlayback Character (the smoke probes' counts).
    std::uint64_t characterWorldSteps = 0;
    std::uint64_t characterCarHits = 0;
    // OG-617: cleanVehicleTargets' stores: NPC +260 cleared (NPC::SetTarget(NULL)) and Character +196 cleared (the smoke
    // probes' counts).
    std::uint64_t cleanedVehicleTargets = 0, cleanedLastHitVehicles = 0;
    // OG-442: the SpawnPoint pedestrians' bodies (VEHICLE.md "OG-442"). The renderer owns each pedestrian's pose and NPC
    // words (its SpawnPoint slot); `pedestrian` resolves a slot to them at each call (NULL pose: the slot is empty).
    struct PedestrianSlot {
        CityPlayerPose* pose = nullptr;
        CityPedestrianNpc* npc = nullptr;
    };
    std::function<PedestrianSlot(size_t)> pedestrian;
    // SpawnPoint::spawn 0x3067d5's OnSpawn -> NPC::init 0x2fdaad -> Character::initPhysic 0x2f4465 (the pose is the spawn
    // point's after SetPosition: Character::SetPosition 0x2f2c61 places the body there). Creates the playback's bodies
    // when the renderer has not yet (prepareCharacterBodies); no heightmap or player: no body (throws for a slot that
    // has one).
    void spawnPedestrianBody(const CityOpening& opening, const CityTerrain& terrain, size_t slot);
    // GameObjectManager::despawn 0x316579 -> NPC::OnDespawn 0x2fee69 -> Character::OnDespawn 0x2f2a0c -> vt+0x80
    // NPC::clean 0x2fd869 -> Character::clean 0x2f3039 -> cleanPhysic 0x2f2fe1 (DestroyBody), and every other release of
    // the slot (ClearAllSpawnInstances). No body: nothing. OG-501: first NPC::OnDespawn's EvNPCDespawn (AIManager::onEvent
    // 0x340741) / NPC::clean's AIManager::removeAI 0x3407e5 of the pedestrian's controller (none: nothing).
    void releasePedestrianBody(size_t slot);
    // OG-501: SpawnPoint::spawn 0x3067d5's AIManager::getInstance()->addAI(npc, 0) (0x306966) for the s_type-5 object it
    // spawned in `slot`, after its OnSpawn (spawnPedestrianBody). NPC +428 0 gets a CivPassiveController (civ_passive,
    // state 1) and 6 one on npc_scripted (AIManager::addAI 0x340455), whose NPC is the pedestrian (CityPedestrianAi).
    // OG-524: +428 1 / 2 a CivAgressiveController and 3 a CopController (AI.md "OG-524"). No SpawnPoint metatype has +428
    // 5 (GuardController) or another value; one is refused (logic_error).
    // OG-537: `initial` is addAI's StateID (Character::exitVehicle 0x2f6001's addAI(npc, 8) for a +428 3 crew NPC).
    void addPedestrianAi(const CityOpening& opening, const CityTerrain& terrain, size_t slot, uint32_t initial = 0);
    // OG-537: the crew NPC of a police car's CopVehicleController EvNPCVehicle 23 case in `slot` (a crew slot the renderer
    // placed, whose body spawnPedestrianBody made): GameObjectManager::spawnNPCInVehicle 0x316331's Character::
    // initInVehicle 0x2f48b1 into `car` (hide, setVehicle, Vehicle::setDriver(this), +236 |= 0x400, removeCollisions,
    // SetPosition(the car's), the seat rotation, the body at the left door's seat point and the seated clip). Returns the
    // crew's AIManager NPC (CityPedestrianAi's adapter of the slot, no controller yet), whose getOutOfVehicle the
    // controller calls next.
    RetailAiNpc& pedestrianInitInVehicle(const CityOpening& opening, const CityTerrain& terrain, size_t slot,
                                         const std::shared_ptr<CityVehiclePhysics>& car);
    // OG-686: the driver Vehicle::initializeDriver 0x30a8bd made (an NPC pedestrianInitInVehicle seated in `slot`):
    // Character::positionInVehicle 0x2f4a79, Character::show 0x2f4659, and Character::setAnimation 0x2f1d91 of the clips
    // PlayerTest's pull-out selects on him (7, 30, 32), whose end is Character::hijacked 0x2f64b9.
    void pedestrianPositionInVehicle(size_t slot, bool left);
    void pedestrianShow(size_t slot);
    void pedestrianSetAnimation(size_t slot, int32_t id, float speed, bool loop, bool rootMotion, bool directional);
    // The SpawnPoint slot of the NPC that is Vehicle +696 (getDriver); none for no driver or the player.
    std::optional<size_t> vehicleDriverSlot(const RetailVehicle& car) const;
    std::uint64_t driversHijacked = 0; // the probe's count of Character::hijacked
    std::uint64_t vehiclePunches = 0;  // Vehicle::applyDamage(5) of a punch on a car (0x2f72b6)
    // OG-537: the probes' counts: spawnNPCInVehicle's crew (initInVehicle), its Character::getOutOfVehicle 0x2f4ead,
    // Character::exitVehicle 0x2f6001 (at the exit clip's end) and exitVehicle's AIManager::addAI(npc, 8) CopController.
    std::uint64_t crewSeated = 0, crewGetOuts = 0, crewExitVehicles = 0, crewCopControllers = 0;
    std::uint64_t crewExitsReplaced = 0; // OG-689: Character::Update's 0x2f4148 (no exitVehicle: a dead crew's 175)
    // OG-537: getOutOfVehicle's Vehicle::openDoorFromInside on a car without door animators (open item).
    std::uint64_t crewDoorsUnanimated = 0;
    // OG-501: the state of the controller of the pedestrian in `slot` (nullopt: it has none).
    std::optional<uint32_t> pedestrianAiState(size_t slot) const;
    // OG-524: whether the pedestrian in `slot` has an AIManager controller (AIManager::addAI kept it: +428 0..3 or 6).
    bool pedestrianHasAi(size_t slot) const;
    // NPC::Update 0x2ffe0d's body part for the pedestrian in `slot` (its list-0 update): the pose a placement moved is
    // placed (Character::SetPosition), the pose is the body's (NPC::UpdateSceneNode 0x2fffce), and alive its velocities
    // are zeroed (0x2ffef4..0x2ffefc) before the walk sets the root velocity. NULL: no body (none was made, or OG-489
    // NPC::Update's dead release destroyed it).
    CityCharacterBody* pedestrianBodyUpdate(size_t slot);
    // OG-489: one NPC::Update 0x2ffe0d of the pedestrian in `slot` (its list-0 update, `elapsedMs` its elapsed time):
    // the body part (pedestrianBodyUpdate), Character::Update 0x2f405d's death (health 0 without +236 0x2000 / 0x4000:
    // NPC::die(true)), the down part (UpdateCarPosIfUnderWheel's isUnderCar damage, +448, the 164 get-up after 2999 ms),
    // the dead body's DestroyBody at animation -1, Character::updateAnimation and NPC::switchAnim 0x2fd995 at a clip's
    // end, the dead body's fade (+420) and its forceDespawn, and the down return. The CityPedestrianWalk stand-in for
    // the pedestrian's controller walks only when this NPC::Update reaches its AI part: alive, not down, no +356 0x400
    // (0x300206) and no clip of its own in progress (VEHICLE.md "OG-489").
    struct PedestrianUpdate {
        CityCharacterBody* body = nullptr; // the walk's body (pedestrianBodyUpdate; NULL without one)
        bool walk = false;                 // the stand-in walk takes this frame
        // GS3DStuff::forceDespawn 0x2db721 (GameObjectManager::despawn 0x316579) at the fade's end: the caller despawns
        // the slot as checkForDespawn's despawn does, and nothing of this object runs after.
        bool despawn = false;
    };
    PedestrianUpdate updatePedestrian(const CityOpening& opening, const CityTerrain& terrain, size_t slot,
                                      int32_t elapsedMs);
    std::size_t pedestrianBodyCount() const;
    // OG-427: one shape b2World::Query 0x32f7e4 of Explosion::applyExplosionDamage 0x32f769 returned from this playback's
    // CityRender world (PhysicAttributes::s_world), by its PhysicsBodyData owner (0x32f80a).
    struct ExplosionShape {
        RetailVehicle* vehicle = nullptr;  // a Vehicle of the world (CityVehicleWorld::vehicleOfOwner)
        std::optional<size_t> pedestrian;  // a SpawnPoint pedestrian's body (its slot)
        bool character = false;            // the player's or a fight NPC's body (the scratch query's victims)
    };
    // OG-427: the query over the box (metres), at most 100 shapes in query order; shapes without PhysicsBodyData or owner
    // (the static Plane and Jump bodies) are left out, as the loop skips them. Throws std::logic_error without the
    // terrain's world, or for an owner that is no CityRender LevelObject of the world.
    std::vector<ExplosionShape> explosionShapes(const CityTerrain& terrain, float lowerX, float lowerY, float upperX,
                                                float upperY) const;
    // OG-427: NPC::notifyAttacked 0x2fed45 with a NULL source (Explosion::applyExplosionDamage's NPC::applyDamage) of the
    // pedestrian in `slot`: no SetTarget (0x2fed4e), EvNPC {16, 9, the pedestrian} through the session's AIManager (the
    // WantedLevelManager first, as a car hit's notifyAttacked). Throws for a slot without a body entry.
    void pedestrianNotifyAttacked(size_t slot);
    // OG-509 review: NPC::notifyAttacked 0x2fed45 with a NULL source (Explosion::applyExplosionDamage's NPC::applyDamage)
    // of the fight NPC or payphone attacker `name`: the CityPlayback melee AI's (meleeNotifyAttacked: no SetTarget, EvNPC
    // {16, 9, the NPC} through the session's AIManager, its WantedLevelManager and the NPC's own controller). Throws for
    // a name that is no fight body.
    void fightNpcNotifyAttacked(const CityOpening& opening, const CityTerrain& terrain, std::string_view name);
    // OG-509 review: how many shapes of the Vehicle `actor`'s car would have at the pose (Vehicle::Load 0x30ff41's
    // CreateBody 0x30fac9 in a scratch PhysicAttributes::s_world with a scratch CityVehicleWorld, nothing of the
    // terrain's world touched) b2World::Query 0x32f7e4 returns for the box (metres): a CityRender car pose whose Vehicle
    // CityRender has not built (the CityPlayback car before its first drive, the Cooper before its chase). Throws as
    // CityVehicleBody::attach does without the terrain's heightmap or the actor's records.
    static size_t scratchVehicleShapes(const CityActor& actor, const CityTerrain& terrain,
                                       const std::array<float, 3>& position, float yaw,
                                       std::optional<size_t> groundTriangle, int32_t health, float lowerX, float lowerY,
                                       float upperX, float upperY);
    // OG-427: Explosion::applyExplosionDamage 0x32f769's world-body victims (retail_mission_car_explosion.h) of an
    // explosion whose source Vehicle is `source` (NULL: a source with no Vehicle in the world), appended to `victims`:
    // each SpawnPoint pedestrian with a live body (its NPC words from `pedestrian`: health, +4, +236, +428, and
    // notifyAttacked = pedestrianNotifyAttacked) and each Vehicle of the terrain's world but the source
    // (vehicleApplyDamage = its RetailVehicle::applyDamage, the position its GetPosition). `vehicleName` names a Vehicle
    // for the stops' messages (empty: "a CityRender Vehicle"). No world: nothing.
    void appendExplosionWorldVictims(const CityTerrain& terrain, const RetailVehicle* source,
                                     std::vector<RetailCityExplosionVictim>& victims,
                                     const std::function<std::string(const RetailVehicle&)>& vehicleName = {});
    // OG-427: the world query of those victims (explosionShapes, the scratch Characters' and the source's shapes left
    // out, each other shape matched to its victim by identity; a Vehicle or pedestrian shape without one throws). The
    // query keeps references to this playback, `terrain` and `victims`.
    RetailCityExplosionWorldQuery explosionWorldQuery(const CityTerrain& terrain, const RetailVehicle* source,
                                                      const std::vector<RetailCityExplosionVictim>& victims);
    // OG-442: NPC +428 of a SpawnPoint pedestrian as an EvNPC subject (the WantedLevelManager's onEvent 0x343141 read;
    // nullopt: no pedestrian of this playback).
    std::optional<std::int32_t> pedestrianNpcCategory(const RetailLevelObject* subject) const;
    // OG-442: car hits on a SpawnPoint pedestrian (ContactListener::Add's characterVehicle; also in characterCarHits),
    // and the pedestrian bodies spawnPedestrianBody made (the smoke probes' counts).
    std::uint64_t pedestrianCarHits = 0;
    std::uint64_t pedestrianBodySpawns = 0;
    // OG-442: AchievementManager::recordRanOverPed 0x345a49 (NPC::setHitByCar(true) 0x2fef75): the renderer binds its
    // AchievementManager. Empty: reached, throws.
    std::function<void()> recordRanOverPed;
    // OG-509: the Explosion callees of a CityRender car whose own Vehicle::explode 0x3130a1 runs (a world car's dead
    // timer, CityVehicleCallees): Explosion::applyExplosionDamage 0x32f769 and its owner check over the CityRender
    // LevelObjects, and Explosion::drawExplosion 0x32f6dd. The renderer binds them; empty: reached, throws.
    std::function<void(RetailVehicle&, const std::array<float, 3>&, float, int32_t)> worldCarExplosionDamage;
    std::function<void(RetailVehicle&, const std::array<float, 3>&, float)> worldCarExplosionPreflight;
    std::function<void(const std::array<float, 3>&, const std::array<float, 3>&)> drawExplosion;
    // OG-509: CityVehicleCallees with this playback's world callees (the application lrand48 / Randomizer, SoundManager,
    // the driver's death, EvPlayer, getVehicle's cinematic NULL and the explosion callees above).
    struct CityVehicleCallees worldCallees();
    // OG-489: AchievementManager::recordDeath 0x345ba5 of an NPC (Character::die 0x2f2d95's last call): NPC +428 and, for
    // +428 5 and 6 only, NPC::isCop 0x2fd635 (RetailAchievementState::recordNpcDeath). Empty: reached, throws.
    std::function<void(std::int32_t category, bool cop)> recordNpcDeath;
    // OG-565: AchievementManager::recordDeath 0x345ba5's player branch (0x345bfc: incrementStat(5, 1)), Character::die's
    // last call for the player (RetailAchievementState::recordPlayerDeath). Empty: reached, throws.
    std::function<void()> recordPlayerDeath;
    // OG-490: Item::drop 0x2fc851's owner (the renderer's CityItemWorld). NULL: NPC::die's drop throws.
    CityItemDrops* itemDrops = nullptr;
    // OG-496: Application +0x50, the Player's WeaponManager (the renderer's CityPlayerWeapons). NULL: the player has
    // only Fists (MeleeFists, as before OG-496).
    CityPlayerArmory* playerArmory = nullptr;
    // OG-496: the probes' counts of the player's gun use: PlayerTest::shoot 0x303b6d calls that fired (Character::shoot
    // returned true), Character::shooted calls of those shots on a Character, Character::checkForWeaponReload 0x2f207d
    // reloads, and PlayerTest::attack presses / holds the player's current weapon refused (a weapon type whose clips
    // CityRender's player does not carry: counted by type, open item).
    std::uint64_t playerShots = 0, playerShotHits = 0, playerReloads = 0;
    std::map<int32_t, std::uint64_t> playerUnboundGunAttacks;
    // OG-504: the probes' counts of sniping: CControlManager::enterSniping / exitSniping calls, PlayerTest::snipe
    // 0x30577d shots (and those whose CastRay hit a category-5 Character), FPSCamera::enter / exit (the hideMesh /
    // showMesh pair) and the sniper / camera tutorial pushes.
    std::uint64_t snipingEnters = 0, snipingExits = 0, playerSnipes = 0, playerSnipeHits = 0;
    std::uint64_t fpsEnters = 0, fpsExits = 0, sniperTutorials = 0;
    // OG-504: the CControlManager side of sniping on the CityRender player (CControlManager.cpp, SniperControlHandler.cpp
    // through RetailSnipingControls / RetailSniperControlHandler, the world session's code). The renderer binds the
    // callees outside the playback each frame (CHudManager, CameraManager / FPSCamera, ScriptManager, MenuManager); an
    // unbound one throws naming the original when reached.
    struct SnipingHooks {
        std::function<bool()> inCinematic;                       // ScriptManager::isInCinematic 0x33d04d
        std::function<bool()> tutorialsEnabled;                  // ScriptManager +78
        std::function<void()> hudSniping;                        // CHudManager::sniping 0x323abd
        std::function<void()> hudWalking;                        // CHudManager::walking 0x323b01
        // CameraManager::enterMode(mode, PlayerTest::GetPlayer(), seconds, flags) 0x3322bd (the Player only).
        std::function<void(int32_t mode, float seconds, int32_t flags)> cameraEnterMode;
        std::function<int32_t()> cameraMode;                     // CameraManager::getInstance +0x10
        std::function<void(int32_t fov)> fpsZoom;                // FPSCamera::zoom(int) 0x333f59
        std::function<void(float)> fpsIncVerticalAngle;          // FPSCamera::incVerticalAngle 0x333db9
        // MenuManager::setTutorialIds, getDepth, popAll(bool), push("Tutorial", true) (the Tutorial caption).
        std::function<void(int32_t text, int32_t title)> setTutorialIds;
        std::function<int32_t()> menuDepth;
        std::function<void(bool)> popAllMenus;
        std::function<void()> pushTutorial;
        // FPSCamera::enter 0x333f71's PlayerTest::_SetTarget(NULL, false) part the playback does not own (the
        // payphone attacker's lock, CityRender::payphoneTargetLocked).
        std::function<void()> clearPlayerTarget;
    };
    SnipingHooks snipingHooks;
    std::shared_ptr<CitySniperState> sniper; // made at the first sniping call; copies of this playback share it
    // OG-504: CControlManager +0 == +0xc: the SniperControlHandler is the active handler (from enterSniping's switch
    // to exitSniping's). While it is, COnFootControlHandler gets no event: no walk, attack, lock, car or weapon button.
    bool sniperHandlerActive() const;
    // OG-504: the file-static `fov` of SniperControlHandler.cpp (never reset by the original; a rebuilt playback
    // starts it at 50 again).
    int32_t sniperFov() const;
    // OG-504: the attack button while the SniperControlHandler is active, as CityRender's inputs reach it: the
    // attack VirtualButton (+0x7c, type 0: F, gamepad Y, a touch begun on it) pressed / held / released, the exit
    // sight VirtualButton (+0x78, type 10: Esc, a touch released on it) released, and the keyboard keys
    // SniperControlHandler::onKeyboardEvent 0x32f201 reads (EvKeyboard presses: Q / E zoom, W / S / arrows the
    // vertical angle, A / D / arrows the Player's rotation; F is the attack button above).
    struct SniperInput {
        bool attackPressed = false, attackHeld = false, attackReleased = false;
        int exitSightReleases = 0;
        std::vector<int32_t> keys;
    };
    // OG-504: one frame of the SniperControlHandler (its onEvent for the frame's events) and CControlManager::update
    // 0x32d72d's sniper part (updateSniping: the death bits, the health, Character::isDown end it), unless the update
    // is skipped (controlUpdateSkipped: a cinematic). Only while sniperHandlerActive.
    void stepSniping(const CityOpening& opening, const CityTerrain& terrain, const SniperInput& input);
    // OG-504: FPSCamera::enter 0x333f71 / exit 0x3340c1 on the Player (CityCameraHost's fpsEnter / fpsExit rows).
    void fpsEnter(const CityOpening& opening, const CityTerrain& terrain, bool payphoneTargetLocked);
    // A playback without CityRender holds no payphone lock (CityRender::payphoneTargetLocked).
    void fpsEnter(const CityOpening& opening, const CityTerrain& terrain) { fpsEnter(opening, terrain, false); }
    void fpsExit(const CityOpening& opening, const CityTerrain& terrain);
    // OG-504: FPSCamera::scroll's and SniperControlHandler's PlayerTest::SetRotation(GetRotation() * quaternion(0, 0,
    // angle)): the Player's yaw, less the angle (authoredPoseYaw, OG-659).
    void rotatePlayer(const CityOpening& opening, float angleRadians);
    // OG-504: PlayerTest::Update 0x304ec9 takes its 0x304f92 branch (Character +0xec & 0x800: PlayerTest::hideMesh,
    // FPSCamera::enter's), which skips the on-foot part (the weapon reload, the lock block, updateAnim, the floor).
    // OG-639: the Character clock's copy of the word (playerCombat.movementFlags), which playerTestHideMesh stores for
    // startDriving / stopDriving too: sniping or seated after case 5's enterCar (updateAnim 0x30539a is on the on-foot
    // path only; Character::setAnimation 0x2f1dba refuses on this clock).
    bool playerMeshHidden() const { return (playerCombat.movementFlags & 0x800u) != 0; }
    // OG-639: PlayerTest::hideMesh 0x300d85 (true: +0xf0 |= 0x800 at 0x300d8e, before the scene node's vt+0x50
    // setVisible(false) 0x300d9e) / showMesh 0x301595 (false: +0xf0 &= 0xfffff7ff at 0x30159e, before setVisible(true)),
    // the word's store on both of CityRender's copies of the player's Character word: the Character clock's
    // (playerCombat.movementFlags) and the native PlayerTest's (playerTestMeshStore, RetailPlayer::flags240). Callers:
    // FPSCamera::enter 0x333fa6 / exit 0x3340de (fpsEnter / fpsExit) and startDriving 0x303b26 / stopDriving 0x3047cc
    // (CityPlayerCarHost::hideMesh / showMesh). The setVisible is the drawing's (citySurfaceVisible, poseCityActors,
    // vehicleCharacterFrame). Under OPENGANGSTAR_OG639_LEGACY_NO_MESH_BIT=1 the native copy is left alone.
    void playerTestHideMesh(bool hidden);
    // OG-631: PlayerTest::Update 0x304ec9 reaches its 0x304f92 test on every pass (the turnToward, animation-id and death
    // branches all rejoin 0x304f28 / 0x304f72 / 0x304f84) and takes the on-foot path 0x305104 unless Character +0xec &
    // 0x800 (PlayerTest::hideMesh while sniping, or driving): here a player with the payphone route, not seated in an
    // occupied car, mesh shown. The weapon reload and the lock block (updatePlayerLock) act only on that path. The
    // player's health is not tested (the death branches 0x30501e / 0x30505e go on to 0x304f84).
    // OG-636: "not seated, mesh shown" is playerTestMeshHidden's test.
    bool playerTestOnFootPath(const CityOpening& opening) const;
    // OG-636: the 0x304f92 test itself (`lsls r1, r3, #0x14` of PlayerTest +0xf0: bit 0x800). Its only writers are
    // PlayerTest::hideMesh 0x300d85 (orr 0x800) and showMesh 0x301595 (and 0xfffff7ff), called from FPSCamera::enter
    // 0x333fa6 / exit 0x3340de and the sniper's debug keys 0x32f29c / 0x32f290 (the sniping half, playerMeshHidden) and
    // from PlayerTest::startDriving 0x303b26 / stopDriving 0x3047cc (the driving half). startDriving runs only inside
    // updateCarInteraction case 5 (CControlManager::enterCar 0x304282 -> 0x32d3ac), whose orr of +0xf0 0x400 (0x3042b4)
    // follows in the same call; stopDriving clears 0x400 (0x3047ee) right after its showMesh. PlayerTest::Respawn
    // 0x304a2e and Character::init 0x2f1728 zero the whole word (0x800 and 0x400 together; OG-636 review). So at every
    // 0x304f92 test the driving half equals +0xf0 0x400 (playerTestSeatFlag). OPENGANGSTAR_OG636_LEGACY_HIDDEN_MESH_FEED=1
    // keeps the pre-OG-636 driving half, the car's occupancy.
    // OG-639: the bit is stored (playerTestHideMesh): the Character clock's copy (playerMeshHidden, both halves), or the
    // native PlayerTest's (playerTestSeatFlag: RetailPlayer::flags240 & 0x800). OPENGANGSTAR_OG639_LEGACY_NO_MESH_BIT=1
    // keeps the OG-636 stand-in, +0xf0 0x400, for the driving half (the binding's).
    bool playerTestMeshHidden() const;
    // OG-504: Character::checkForWeaponReload 0x2f207d on the Player (the on-foot part of PlayerTest::Update).
    // OG-630 / OG-631: with weaponReloadBeforeLock it also marks the reload for this pass's updatePlayerLock; a second
    // reload before that lock block throws std::logic_error.
    void checkPlayerWeaponReload(const CityOpening& opening, const CityTerrain& terrain);
    // OG-630 / OG-631: PlayerTest::Update's on-foot path (0x305104) runs Character::checkForWeaponReload 0x30510a before
    // the lock block 0x3051f0..0x30523a, both before updateAnim 0x30539a and CControlManager::update 0x304fc2. Set by
    // CityRender for an object pass that runs the reload (checkPlayerWeaponReload) right before the lock block
    // (updatePlayerLock), ahead of updatePlayerAnimation: every unblocked pass whose control part runs before the world
    // step (sniping passes since OG-630, the others since OG-631). updatePlayerLock then throws std::logic_error unless
    // that reload ran since the last lock block, and punchLocoOpponent / punchPayphoneOpponent run no reload of their own.
    // False (OPENGANGSTAR_OG631_LEGACY_ONFOOT_RELOAD=1 on a pass not sniping, OPENGANGSTAR_OG630_LEGACY_SNIPER_RELOAD=1,
    // the legacy control order, or a playback no CityRender drives): nothing is checked, and the reload runs after the
    // lock block, at the end of the attack path or in the sniper branch, as before OG-631 / OG-630.
    bool weaponReloadBeforeLock = false;
    bool weaponReloadMarked = false;
    // OG-633: PlayerTest::Update's on-foot path runs the lock block 0x3051f0..0x30523a before the move-to block 0x3052c8
    // and the +372 dispatch 0x305354 (updateCarInteraction 0x3054b2 / finishedStopDriving 0x30549e). Set by CityRender
    // for an object pass whose lock block (updatePlayerLock) runs between the door feed's CheckDestination part and its
    // move-to and dispatch part: every unblocked pass with the door feed before the world step. updatePlayerLock then
    // marks the block (a second block before the door feed throws std::logic_error), and the door feed's move-to part
    // (requirePlayerLockBeforeDoorFeed) throws std::logic_error unless that block ran since the last feed. False
    // (OPENGANGSTAR_OG633_LEGACY_DOOR_BEFORE_LOCK=1 and the toggles implying it, a blocked pass, or a playback no
    // CityRender drives): nothing is checked.
    bool doorFeedAfterLock = false;
    bool playerLockMarked = false;
    void requirePlayerLockBeforeDoorFeed();
    // OG-499: PlayerTest::Update 0x304ec9's lock block found the locked fight NPC dead and ran PlayerTest::onObjectKilled
    // 0x304c05 on it (the probes' count).
    std::uint64_t playerLockKills = 0;
    // OG-637: the lock block's PlayerTest::orientTowards calls (0x3056d0) and those that returned aligned (the byte
    // 0x3056d6 stores to PlayerTest +0x163; no code in the .so reads +0x163, so CityRender keeps only this count).
    std::uint64_t playerLockTurns = 0, playerLockTurnsAligned = 0;
    // OG-497: PlayerTest::switchWeapon runs (playerSwitchWeapon) and its NPC::notifyTargeted calls.
    std::uint64_t playerWeaponSwitches = 0, playerTargetNotifications = 0;
    // OG-489 / OG-490: the probe count of the Item::drop calls NPC::die made on CityRender's path.
    std::uint64_t droppedItemCount = 0;
    // OG-489: the probes' counts: pedestrians NPC::die reached, pedestrians a shot's Character::shooted reached, 164
    // get-ups that ended (switchCombatAnimation's setHitByCar(false)), isUnderCar damage, dead bodies DestroyBody
    // released, and fades that ended in forceDespawn.
    std::uint64_t pedestrianDeaths = 0, pedestrianShotHits = 0, pedestrianGetUps = 0, pedestrianUnderCarDamage = 0,
                  pedestrianBodyReleases = 0, pedestrianFades = 0;
    // OG-501: the probes' counts: a pedestrian controller's PhysicAttributes::GetNextRandomPos calls (CivPassiveController::
    // switchState(5), each one lrand48 roll and more, alive or not), its NPC::flee 0x2fea79 calls that found the pedestrian
    // alive, the arrivals of their run (NPC::Update's movement branch: EvNPC 1), and ContactListener's reissued
    // Character::runToLocation of a fleeing pedestrian (its retarget against an ownerless body).
    std::uint64_t pedestrianRandomPositions = 0, pedestrianFlees = 0, pedestrianFleeArrivals = 0, pedestrianRunReissues = 0;
    // OG-524: the probes' counts of the SpawnPoint pedestrians' attacking controllers (CopController,
    // CivAgressiveController): NPC::attackTarget(LevelObject*) calls, NPC::Update attack-branch frames (NPC::attackTarget()
    // 0x2ff5d1), _detect calls, the wait branch's EvNPC 5 and the movement branch's arrivals of a run their controller
    // issued (CopController state 10); and their callees not ported on CityRender's path (counted by name, never silent).
    std::uint64_t pedestrianAttackTargets = 0, pedestrianAttackFrames = 0, pedestrianDetects = 0, pedestrianWaitEnds = 0,
                  pedestrianRunArrivals = 0;
    std::map<std::string, std::uint64_t> pedestrianUnboundCalls;
    // OG-487: car hits on a fight NPC or the payphone attacker (ContactListener::Add's characterVehicle; also in
    // characterCarHits), the fight NPCs NPC::die reached (Character::hitByCar's die(false)), and their 164 get-ups that
    // ended after a car hit (switchCombatAnimation's setHitByCar(false)): the probes' counts.
    std::uint64_t fightNpcCarHits = 0, fightNpcDeaths = 0, fightNpcGetUps = 0;
    // OG-485: PlayerTest +384 (Character::hitByCar's setPlayerHitByCar; switchCombatAnimation's 164 end clears it).
    bool playerHitByCar = false;
    // OG-565: PlayerTest::Update 0x304ec9's death branch (updatePlayerDeath): its Character::die calls and the last death
    // sound it played (138 or 127), for the probes.
    std::uint64_t playerDeaths = 0;
    std::int32_t playerDeathSound = -1;
    // OG-532: PlayerTest +424 (byte +0x1a8), the arrest flag: NPC::_arrest 0x2fd6c1 stores 1 (0x2fd6e8) unless +417 is set
    // (never: only the PlayerTest ctor 0x303700 stores +417, 0); ScriptManager::update 0x33f511 turns it into s_failure 2
    // (0x33f916, CityMissionHost::playerUnknown424); PlayerTest::Respawn 0x3049e5 clears it (0x304a36, cityRespawnPlayer).
    bool playerArrested = false;
    // OG-532: NPC::_arrest 0x2fd6c1 calls (NPC::_detect 0x2ff51e) and those that stored +424 = 1.
    std::uint64_t npcArrestCalls = 0, npcArrests = 0;
    // OG-532: PlayerTest::_SetTarget(NULL, true) 0x301261 of NPC::_arrest (0x2fd6de): the CityRender part the playback does
    // not own (the payphone attacker's lock and CameraManager::enterMode(0, player, 0.3, 0) when the camera is in mode 1 or
    // flags240 & 0xfe is clear). Bound by bindCityPedestrians' owner; a call without it throws.
    std::function<void()> arrestClearPlayerTargetScene;
    // OG-463: the AIManager calls of one CityPlayback (its PlayerTest answers and the fight NPCs' scope) installed for
    // the guard's lifetime; nests.
    class AiScope {
    public:
        AiScope(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain);
        ~AiScope();
        AiScope(const AiScope&) = delete;
        AiScope& operator=(const AiScope&) = delete;
        CityAiManager& manager() { return *held; }

    private:
        std::shared_ptr<CityAiManager> held;
        std::unique_ptr<CityAiManager::Player> player;
        std::unique_ptr<CityAiManager::PlayerScope> scope;
        std::shared_ptr<CityFightAi> fight;
        struct FightScope;
        std::unique_ptr<FightScope> fightScope;
    };
    // OG-463: EventManager::raise(EvPlayer {22, state}) 0x35494d through the session's AIManager: the WantedLevelManager
    // (CityAiManager::wanted), the fight NPCs' controllers and the VehicleControllers, in attach order.
    void raisePlayerEvent(const CityOpening& opening, const CityTerrain& terrain, int32_t state);
    // OG-463: bind the vehicle world of `terrain` to this playback's AIManager (before an AI call on its cars).
    void bindAiWorld(const CityTerrain& terrain);
    // OG-444: a copy for a test step to update on its own (the script 36 harness): its own AIManager instead of this
    // playback's, so its updates cannot move this playback's controllers. A RetailAiManager cannot be copied, so a
    // playback whose AIManager holds an NPC controller is refused (logic_error) rather than shared. OG-469: vehicle
    // controllers (AI traffic) stay with this playback's vehicle world, which refuses the copy's manager (bindAi
    // throws), so the copy cannot step those cars and its updates cannot reach them. The copy also starts
    // without bullet traces and without bulletTraceView (OG-438 review). playerPhysicAttributes stays shared.
    CityPlayback detachedCopy() const;
    // OG-423: opcode 46 0x33ac02: setNextAnimation(-1) and NPC::attackTarget(NULL) on every faction 1 / 2 NPC.
    void factionsAttack(const CityOpening& opening, const CityTerrain& terrain);
    // OG-439: the fight NPCs go (each NPC::clean 0x2fd869 calls AIManager::removeAI 0x3407e5): the opponents and this
    // playback's AIManager with their controllers, so no stale controller outlives its NPC.
    void clearFightOpponents();
    // OG-423: the state of the controller AIManager::addAI(NPC*, 0) 0x340455 gave a fight NPC at its Enable
    // (a GuardController for NPC +428 == 5); nullopt without one (+428 6 or -1).
    std::optional<uint32_t> fightAiState(std::string_view name) const;
    // The player's punched reaction in progress blocks the walk while it is one Character::setAnimation 0x2f1d91 does
    // not interrupt (86, 164: retailAnimationCanBeInterrupted; PlayerTest::move 0x3026b9 returns over it). OG-457: it
    // is no CControlManager lock (no Character::punched path calls CControlManager::lock 0x32d1bd), so the attack
    // button's press and release still reach COnFootControlHandler during it (controlsLocked).
    bool playerReactionLocked() const;
    // OG-461: whether the stick moves the player (the walk): onEvent 0x32ed5d passes EvStickMove to handleStickMove
    // 0x32e615 (PlayerTest::move) only while unknown12 is set (attackControl.stickEnabled) and no CControlManager
    // lock holds (controlsLocked); PlayerTest::move 0x3026b9 returns over 86 / 164 (playerReactionLocked).
    bool playerStickAccepted() const;
    // OG-457 / OG-461: the CControlManager lock (+0x14). While it holds, COnFootControlHandler::onEvent 0x32ed5d
    // returns: no stick move, stick release, attack press or release or lock press reaches a handler. OG-465: it is
    // the lock word alone (`controlLockWord`: controlLock / controlUnlock); the car door action locks and unlocks it
    // (beginDoorAction / endDoorAction) like the script locks, so any unlock during the door action ends it.
    bool controlsLocked() const;
    // OG-461: CControlManager::lock 0x32d1bd: the active handler's releaseKeyboardKeys (the on-foot handler's four
    // movement keys: the port reads the movement from Win32TouchInput each frame and the lock drops it, so there is
    // no key to release), then +0x14 = 1.
    void controlLock();
    // OG-461: CControlManager::unlock 0x32d445: with the on-foot handler active (the player not seated, `[r0] ==
    // [r0 + 4]`) COnFootControlHandler unknown12 = 1 (the stick enable), then +0x14 = 0. Its callers on this path:
    // the player's 164 end (Character::switchCombatAnimation 0x2f555a), the car door's end, the script locks' ends
    // (syncScriptControlLock) and GSFailure::dtor 0x2e1fc2 / PlayerTest::Respawn 0x304b96 (the retry).
    void controlUnlock();
    // OG-461: the script locks, once per frame from the frame loop before the frame's input (onEvent runs from the
    // event pump, before the states update): ScriptManager::setState 0x33f1ed locks when a cinematic starts
    // (0x33f288) and unlocks when it ends (0x33f42a); Script::executeCommand's FadeOut 42 (0x33ae90 each step,
    // 0x33c9ac at its start) and FadeIn 41 (0x33aeea, 0x33c9f2) lock while the fade runs and unlock at its end unless
    // a cinematic runs (0x33c936 -> 0x33cb54, 0x33c95a -> 0x33cb9c). `inCinematic` is ScriptManager::isInCinematic,
    // `fadeRunning` a script FadeOut / FadeIn in progress.
    void syncScriptControlLock(bool inCinematic, bool fadeRunning);
    // OG-466: GSFailure::dtor 0x2e1f65's statements that reach the playback, in its order: CControlManager::unlock
    // (0x2e1fc2, controlUnlock), then the player's vt+0xc PlayerTest::Stop 0x301a3d (0x2e1fce, playerTestStop). The
    // dtor's CHudManager::show (0x2e1fb0) and ScriptManager::resume (0x2e1fb8) precede them; the CityRender owns both,
    // and the CityRender's part of Stop's _SetTarget (cityPlayerClearTargetScene) follows. `holdsVehicleWord`: the
    // Character vehicle word +0xc0 is set (cityPlayerHoldsVehicleWord). OG-605: `payphoneTargetLocked` is
    // CityRender::payphoneTargetLocked (the other half of PlayerTest +0x108, for Stop's _SetTarget notify).
    void failureScreenDestroyed(const CityOpening& opening, const CityTerrain& terrain, bool holdsVehicleWord,
                                bool payphoneTargetLocked);
    // A playback without a CityRender scene (no opening / terrain bound): Stop's _SetTarget(NULL, false) cannot reach
    // NPC::notifyTargeted, so a fight Character lock throws (clearPlayerTargetWithoutScene).
    void failureScreenDestroyed(bool holdsVehicleWord);
    // OG-466: PlayerTest::Stop 0x301a3d on the playback, in order: Character::Stop 0x2f1d3d (0x301a42: the walk ends);
    // with the Character vehicle word +0xc0 (0x301a4a) the car's vt+0x70 Vehicle::Stop 0x309ead (0x301a52: its speed);
    // the body velocity +0xb8 +0x40/+0x44/+0x48 = 0 (0x301a5c..0x301a64: the pose's walk is its only motion); then
    // _SetTarget(NULL, false) (0x301a68): clearPlayerTarget.
    void playerTestStop(const CityOpening& opening, const CityTerrain& terrain, bool holdsVehicleWord,
                        bool payphoneTargetLocked);
    void playerTestStop(bool holdsVehicleWord);
    // OG-466: PlayerTest::_SetTarget(NULL, false) 0x301261 on the playback: the player's fight lock target goes.
    // OG-605: first the old target's NPC::notifyTargeted(false) (notifyPlayerTargetReleased), as _SetTarget does before
    // its +0x108 store and Lock::setTarget. Callers: Stop (playerTestStop), Respawn (cityPlayerClearTarget), NPC::_arrest
    // (the arrest adapter) and FPSCamera::enter (fpsEnter).
    void clearPlayerTarget(const CityOpening& opening, const CityTerrain& terrain, bool payphoneTargetLocked);
    // OG-605: PlayerTest::_SetTarget 0x301261's old-target block 0x30126e..0x30128c / 0x301302..0x301308: +0x108 read,
    // a category-5 object (a fight Character, or the payphone attacker once ActorAttack made its Character) gets
    // NPC::notifyTargeted(false, this + 4) 0x2fedad: WeaponManager::getCurrentWeapon read (0x2fedc8, unused on this
    // branch), EvNPC {16, 4, npc} raised (0x2fedec), no +312 store. OPENGANGSTAR_OG564_NO_RELEASE_NOTIFY=1 skips it.
    void notifyPlayerTargetReleased(const CityOpening& opening, const CityTerrain& terrain, bool payphoneTargetLocked);
    // OG-605: PlayerTest +0x108 as a CityMeleeState: the fight Character lock (locoLockTarget, while it names a fight
    // Character), else, with CityRender's payphone lock, the payphone attacker's Character (from ActorAttack on).
    // nullptr: +0x108 is NULL, or the payphone lock names WaitForLock's placement before ActorAttack (no Character here:
    // `payphoneLockWithoutCharacter`).
    CityMeleeState* playerLockMelee(bool payphoneTargetLocked, bool* payphoneLockWithoutCharacter = nullptr);
    // OG-605 probes: notifyTargeted(false) calls made, and _SetTarget(NULL) calls whose +0x108 was the payphone lock before
    // ActorAttack (WaitForLock's NPC has no Character on CityRender: no EvNPC raised, counted).
    std::uint64_t playerTargetReleaseNotifications = 0, playerTargetReleaseWithoutCharacter = 0;
    // OG-605: CityRender::payphoneTargetLocked as NPC::_arrest's _SetTarget(NULL, true) reads it (bindCityArrest).
    std::function<bool()> arrestPayphoneTargetLocked;
    // OG-604 / OG-607: the two statements of CDrivingControlHandler::onEvent's no-door exit that read the terrain (the
    // CityRender answers of RetailCarButtonSidewalkExitHost, world_host_controls_foot.h):
    // - sidewalkMaterial: PhysicAttributes::MATERIAL_TYPE_SIDEWALK (GOT 0x970, ldrh at 0x32e226), LoadArrays' value in
    //   the terrain's heightmap navigation (CityNavigation::materialBuffers). No heightmap throws "unbound".
    // - randomDestination: PhysicAttributes::GetRandomDestination 0x31aa5d(material, triangle, position, minimum, maximum)
    //   (0x32e248: 0, 0) over that heightmap with the application lrand48 stream (random48). `triangle` is its output
    //   for the following PhysicAttributes::Init. No heightmap or no random48 throws.
    std::uint16_t sidewalkMaterial(const CityTerrain& terrain) const;
    std::array<float, 3> randomDestination(const CityTerrain& terrain, std::uint16_t material, std::uint16_t& triangle,
                                           const std::array<float, 3>& position, float minimum, float maximum);
    // OG-604: PhysicAttributes::GetHeight 0x31ff49(position, 0, false) on the player's PhysicAttributes (+0x1c), as
    // updatePlayerFloor's query (the pose's ground triangle follows its selection). Before the first Init it throws.
    float playerPhysicHeight(const CityTerrain& terrain, const std::array<float, 3>& position);
    // OG-604: Vehicle::Load's door dummies of the playback car (retailDrivingDoorNode) were missing when its Vehicle was
    // made (stepVehiclePhysics): the car button's canGoToPoint would read a NULL door there (the original's crash).
    std::uint64_t doorlessVehicleLoads = 0;
    // OG-461: CControlManager +0x14 as lock / unlock write it (the ctor and GS3DStuff::load 0x2e04a6 clear it).
    bool controlLockWord = false;
    // OG-461: the cinematic and the script fade syncScriptControlLock saw last frame.
    bool scriptLockCinematic = false;
    bool scriptLockFade = false;
    // OG-457: Character::goFromCombatToIdle 0x2f27c9 on the player (retailCharacterGoFromCombatToIdle): +240 &=
    // 0xf3ffffff, then 89 selects 96 (combat_hand_to_idle), any other animation the idle 165.
    void playerGoFromCombatToIdle(const CityOpening& opening, const CityTerrain& terrain);
    // OG-497: PlayerTest::switchWeapon(unarmed) 0x3016b5 on the Player (retailPlayerSwitchWeapon), the weapon button's
    // COnFootControlHandler::handleWeaponSwitched 0x32e589 (switchWeapon(false)):
    // * PlayerTest +0x1f8 (`switchLocked`, Revive's lockSwitchWeapon 0x300e6d) set: return, nothing else (false);
    // * CHudManager::switchWeapon() 0x3238ad (unarmed: switchWeapon(int)(0) 0x323d19) through playerArmory: nextWeapon(1)
    //   (the next unlocked weapon in list order, the weapon limit, the in-car usability), the HUD button's setWeaponAnim,
    //   WeaponManager::swapWeapon and Ammo::setWeapon;
    // * Character::switchWeapon 0x2f28ed on the Player (retailCharacterSwitchWeapon): from one of the twenty combat
    //   clips, +240 |= 0x400000 and goFromCombatToIdle (the combat-to-idle clip; its end's Character::ready 0x2f26ad
    //   takes the new weapon's ready clip), else goToIdle when (+240 & 0xfe) == 0;
    // * the Player's target (PlayerTest +0x108, Character +260: playerCombat.target) of category 5 (a fight Character):
    //   NPC::notifyTargeted(true, Player) 0x2fedad (NPC +312 = the Player; EvNPC(16, the current weapon isGun ||
    //   isProjectile ? 3 : 4, npc) to the AIManager controllers);
    // * getWeapon (WeaponManager::getCurrentWeapon) then Weapon::show 0x3303d1 (the gun scene's setVisible).
    // Needs the Player (`player`, the opening's payphone route) and a loaded playerArmory: without them it throws (the
    // original's Player and Application +0x50 always exist; the renderer only routes the button in play).
    bool playerSwitchWeapon(const CityOpening& opening, const CityTerrain& terrain, bool switchLocked, bool unarmed);
    // OG-453: the player's Character::punch 0x2f710d / kick 0x2f6fb9 clip in progress (90..95, 144 on the player's
    // clock, playerCombat.clock): it blocks the walk; Character::punch / kick run only from 89 or the idle 165.
    bool playerPunching() const;
    // OG-453: PlayerTest::_SetTarget(target, true) 0x301261's Character::goToCombatIdle 0x2f2581 (0x3012c4) on the
    // player when a lock is taken (acquireTarget, the camera tap): Fists select 89 on the player's clock.
    void playerGoToCombatIdle(const CityOpening& opening, const CityTerrain& terrain);
    // OG-495: Character::goToIdle 0x2f1cfd on the player (ScriptManager::setState State1): unless isCurrentAnimation
    // (getSpecificAnimation(165)) (+124: the clock's -1 is PlayerTest's idle 165), vt+0xa0 setAnimation(165, 1, true,
    // false, false) under its guards (combatSetAnimation: a punched reaction it may not interrupt defers it to
    // +0xf4). False: no player pose or no payphone route (MeleeNpc's Fists), so nothing was evaluated.
    bool playerGoToIdle(const CityOpening& opening, const CityTerrain& terrain);
    // OG-495: PlayerTest vt+0x98 Character::setNextAnimation 0x2f1f35 on the player's Character clock: +0xf4
    // (playerCombat.clock.nextAnimation) = id unless +0xec (movementFlags) has 0x800 (0x2f1f40).
    void playerSetNextAnimation(int32_t id);
    // OG-453: the COnFootControlHandler / CControlManager words of the on-foot Fists attack button. The release
    // time (unknown28[2], handleAttackReleased 0x32e69d), unknown45 (CControlManager::update 0x32d72d: now <=
    // release + 500, the press's PlayerTest::attack(!unknown45) `first`), the buffered press unknown28[3] (a press
    // while +240 has 0x10000000) and unknown44 (the buffered press raised).
    struct AttackControl {
        // The CControlManager ctor 0x32d235 zeroes unknown28[2]; against the device's real time (getRealTime) that
        // never opens the window, which the playback's clock (meleeRealTimeMs, from 0) would: unset until a release.
        std::optional<uint32_t> releaseMs;
        bool combo = false;
        bool buffered = false;
        bool autoPressed = false;
        // OG-457: CControlManager +0x18 combatTimestamp, stamped by every attack press (0x32e7ae) and release
        // (0x32e6ba) and zeroed by the lock button when a target is held (handleLockPressed 0x32e5b2). Unset is the
        // ctor's 0 (0x32d24e), which against the device's real time is more than 5000 ms ago.
        std::optional<uint32_t> combatMs;
        // OG-457: PlayerTest +0x164 combatMode: CControlManager::enterCombat 0x32d4cc (after each attack press) sets
        // it; CControlManager::update's 5000 ms exit (exitCombat 0x32d1ec) clears it.
        bool combatMode = false;
        // OG-457: COnFootControlHandler +0xc unknown12, the stick enable (onEvent passes a stick move only while it is
        // set): the ctor sets it, handleAttackPressed clears it (0x32e7cc), CControlManager::update sets it when no
        // punch clip runs and no press is buffered (0x32d856), CControlManager::unlock sets it.
        bool stickEnabled = true;
        // OG-496: the gun branch's words. COnFootControlHandler +0x10 (handler state: 0 idle, 1 pressed, 2 held), and
        // CControlManager +0x1c (handleAttackReleased 0x32e6e2 stores combatTimestamp there with a gun; the press
        // 0x32e78e and CControlManager::update 0x32d844 zero it; update re-enables the stick 250 ms after it,
        // 0x32d836), +0x20 (the press stores the previous combatTimestamp there, 0x32e79a) and +0x2e (the held
        // button's 500 ms flag, handleAttackHeld 0x32e740; the press clears it, 0x32e794).
        int32_t handlerState = 0;
        std::optional<uint32_t> gunReleaseMs;
        std::optional<uint32_t> previousCombatMs;
        bool heldLong = false;
    };
    AttackControl attackControl;
    // OG-496: the attack button (F, gamepad Y) is down this frame without being pressed in it: VirtualButton's
    // EvVirtualButton Held (COnFootControlHandler::handleAttackHeld 0x32e6f9). Set by the renderer each frame.
    bool attackButtonDown = false;
    // OG-480 review: CControlManager::update 0x32d72d returns at once in a cinematic (isInCinematic at 0x32d73e, before
    // the combat exit, the 500 ms combo window and the buffered press). The cinematic frames' object pass sets this
    // around PlayerTest::Update's melee part, so only the frame's events (dropped under the cinematic lock) reach the
    // attack input then.
    bool controlUpdateSkipped = false;
    // OG-482: ScriptManager::isInCinematic 0x33d04d as this frame's list-0 walk reads it (the frame loop sets it as
    // the frame starts, from the cinematic the previous frame's ScriptManager::update left): NPC::Update's cinematic
    // branches (0x2ffe84: a controller-less attacking NPC stops attacking and raises EvNPC 0xd; 0x2ffea4: the
    // adjusted destination is the destination) and NPC::_detect's +356 0x800000.
    bool inCinematic = false;
    // OG-484: PlayerTest::getVehicle 0x301231 is NULL for this object pass's Vehicle frame (isInCinematic, the
    // player's +0x178 clear, no skipped blocking commands): CityVehicleCallees::playerVehicleHidden of drive()'s world
    // frame. The frame loop sets it before each object pass's Vehicle part.
    bool playerVehicleHidden = false;
    // OG-541 review: ScriptManager::areBlockingCommandsSkipped 0x33d03d (the mission cinematics' +0x14) for the same
    // object pass: CityVehicleCallees::blockingCommandsSkipped (Vehicle::immobilize 0x30a23e / mobilize 0x30a3f4).
    bool blockingCommandsSkipped = false;
    // OG-461: PlayerTest +0x148, which PlayerTest::resumeAttacking 0x3015b9 sets to 1 (the ctor 0x30375c zeroes it);
    // no function of the library reads it.
    int32_t playerResumeAttack = 0;
    static constexpr int32_t playerMaxHealth = 300;
    static constexpr int32_t playerMaxArmor = 200;
    int32_t playerHealth = playerMaxHealth;
    int32_t playerArmor = 0;
    int32_t playerCash = 0;
    std::array<bool, 13> openingMissionsPaid{};
    int32_t payphoneOpponentHealth = 100;
    double payphoneDefeatMs = 0;
    std::map<std::string, CityFightOpponent, std::less<>> locoOpponents;
    std::optional<std::string> locoLockTarget;
    // OG-507: Lock +4 cleared by Character::die (Lock::setTarget(NULL), 0x2f2eae) while PlayerTest +0x108
    // (locoLockTarget) still names that Character, until the lock block lets it go (updatePlayerLock).
    std::optional<std::string> lockTargetDied;
    bool payphoneDisablePending = false;
    bool payphoneOpponentDisabled = false;
    bool nextMissionVehicleActive = false;
    bool postLcVehicleActive = false;
    // OG-579: between the payphone mission and script 18's intro the player took a parked SpawnPoint car. No script runs
    // that names the opening car (script 17's MissionOver, or a Continue, whose load leaves every level car disabled), so
    // the parked car is the one drive() steps, without the opening's vehicle tutorial gate.
    bool openingCarLeft = false;
    // OG-579: a checkpoint load disabled the opening car with every other level car (+4 0x244 at load).
    bool openingCarDisabledAtLoad = false;
    // OG-579: the level cars other than the CityPlayback car, by level name (one name is one Vehicle).
    std::map<std::string, CityLeftCar, std::less<>> leftCars;
    // The car of level name `name`: the CityPlayback car or a left one; NULL when it is not in the world.
    CityVehiclePose* namedCar(const CityOpening& opening, std::string_view name);
    const CityVehiclePose* namedCar(const CityOpening& opening, std::string_view name) const;
    // Before the frame's world step: a left car's pose another owner changed (a script's MoveTo or Stop, a repair) goes to
    // its Vehicle, as stepVehiclePhysics does for the CityPlayback car; a car without a Vehicle in this world gets it.
    void pushLeftCars(const CityOpening& opening, const CityTerrain& terrain);
    // After it: each left car's pose is its Vehicle's (it coasts, is hit, burns and explodes on its own Vehicle::Update).
    void readLeftCars(const CityTerrain& terrain, double deltaMs);
    void pushVehiclePose(const CityActor& actor, const CityTerrain& terrain, CityVehiclePose& car);
    void readVehicleFrame(const CityTerrain& terrain, CityVehiclePose& car, const CityVehicleFrame& frame, double deltaMs);
    bool nextMissionVehicleAcquired = false;
    RetailMissionConditions missionConditions;
    bool protectionRegistered = false;
    std::optional<int32_t> missionFailure;
    // OG-462: GSFailure::update's press popped the failure screen (popState 0x2e2206); the failed attempt waits for
    // the next ScriptManager::update's rewindRunningScripts (0x33f6a2), which rewindFailedAttempt stands for.
    // missionFailure stays set until then, so the world stays as GSFailure left it in the press frame.
    bool failureAcknowledged = false;
    // OG-468: the press popped GSFailure and the rewind has not run yet: GS3DStuff::update 0x2e078d runs again, its
    // object pass (PlayerTest::Update 0x2e08a4, the Vehicle steps) before the rewinding ScriptManager::update (0x2e0a46).
    bool rewindPending() const { return missionFailure.has_value() && failureAcknowledged; }
    uint32_t missionFailureCount = 0;
    int32_t longestJumpMeters = 0;
    uint32_t visitedJumpRamps = 0;
    unsigned highestVehicleSpeedKmh = 0;
    int32_t drivenCentimeters = 0;
    uint32_t drivenKilometers = 0;
    // OG-425: PlayerTest +476 / +480 (current drift / jump distance) and the finished drifts.
    int32_t driftDistance = 0;
    int32_t jumpDistance = 0;
    std::vector<int32_t> finishedDrifts; // AchievementManager::recordDrift arguments, drained by the renderer
    uint32_t destroyedVehicles = 0;      // AchievementManager::recordDestroyedVehicle calls, drained by the renderer
    // OG-425: SoundManager for the player car's Vehicle sounds (bound by the renderer each frame; null without
    // an audio device).
    RetailAudio* audio = nullptr;
    // OG-435: EventManager::raise(EvPlayer {22, state}) of ContactListener::Add (a metatype-38 car touched the
    // player's car: state 4); the renderer binds CityRender's EvPlayer receiver (the WantedLevelManager).
    std::function<void(int32_t)> playerEvent;
    double failureElapsedMs = 0;

    // OG-456: the press is GSFailure::update 0x2e20dd's: taken once its +8 timer (1000 ms) has run out, whether or not
    // the caption animation is over. OG-462: the press only pops GSFailure (failureAcknowledged); it rewinds nothing.
    // GSFailure::update calls no ScriptManager rewind and the dtor only resumes the ScriptManager (0x2e1fb8).
    bool acknowledgeFailure(double deltaMs, bool pressed);
    // OG-462: the failed attempt's rewind, at the first ScriptManager::update after the press (s_failure set:
    // rewindRunningScripts 0x33ec05 at 0x33f6a2, then s_failure = 0). Returns false unless a press acknowledged the
    // failure. OG-149: `mission`/`missionHost` are the one Mission whose conditions are missionConditions
    // (retailMissionClearConditions is the only clear). OG-443: a retry that rebuilds the playback keeps
    // missionConditions' CHudManager and PlayerTest bindings (the Application owns both).
    // With nextMissionVehicleActive (a scripted mission whose script enabled the car) the playback is not rebuilt: the
    // player, the cash, the paid missions and the health stay, and the car stays only when `playerSeatedInCar`, the
    // Script::rewind 0x3399f1 test of an action-active Vehicle (0x339be0..0x339c32: not Vehicle::isDead, it is
    // PlayerTest::getVehicle, flags240 & 0x400 and Character::getVehicle): then +4 |= 0x400, else Vehicle::disable
    // (vt+0x78 at 0x339afa). Otherwise the playback is rebuilt from the opening handoff (the port's stand-in for the
    // rewound opening script; MISSIONS.md "OG-462").
    bool rewindFailedAttempt(const CityOpening& opening, RetailMission& mission, RetailMissionHost& missionHost,
                             bool playerSeatedInCar, bool scriptCar = true);
    // OG-561: ScriptManager::rewindRunningScripts 0x33ec05 while no mission attempt runs (the route's main script at its
    // entrance WaitCheckpoint): the failure is over (GSFailure's press acknowledged it) and nothing of the playback is
    // rebuilt or dropped. Returns false without an acknowledged failure.
    bool rewindRunningScriptsOnly(RetailMission& mission, RetailMissionHost& missionHost);
    void advance(const CityOpening& opening, double deltaMs, bool pressed);
    void advance(const std::vector<CityDialogue>& dialogue, uint32_t durationMs, double deltaMs, bool pressed);
    // OG-539: the timeline advance with the scene's blocking cinematic commands (CityTimelineBlock). The clock stops at
    // the earliest block it reaches (a 15 before the dialogue lines at its time, a 16 after them) and stays there while
    // `released(index)` is nullopt; once released the commands after the block run from the block's time with the
    // frame time left after the retail update whose bar switch released it (`released`'s value), as Script::execute
    // runs them in the update the command returns 1. A block reached from an earlier clock is held just below its
    // time, so the entries at its own time come after it; a block whose time the clock already stood at (the scene's
    // start, or after a Dialog hold at the same time) holds at its time.
    // OG-541: `skipping` is ScriptManager::areBlockingCommandsSkipped 0x33d03d (+0x14 > 0, after skipCutscene 0x33d3f1).
    // Then every blocking command of the section returns at once (Wait 57 stores unknown40 = -1, Dialog 56 clears slot 2,
    // its arrow and portrait and returns true, FadeIn / FadeOut end), so Script::execute runs the section's commands in
    // this update up to the next blocking cinematic command: the clock goes from where it stands to the next block (a 16)
    // in one call, no dialogue line holds it and none stays up; a held block still holds (CinematicStart 0x33b62c waits
    // for +16 == 2 whether or not commands are skipped).
    void advance(const std::vector<CityDialogue>& dialogue, const std::vector<CityTimelineBlock>& blocks,
                 uint32_t durationMs, double deltaMs, bool pressed, const CityTimelineRelease& released,
                 bool skipping = false);
    // OG-539: one step of the above without skipped commands (the advance's body before OG-541).
    void advanceSection(const std::vector<CityDialogue>& dialogue, const std::vector<CityTimelineBlock>& blocks,
                        uint32_t durationMs, double deltaMs, bool pressed, const CityTimelineRelease& released);
    // `forward`: PlayerTest::move's horizontal basis, player - CameraManager::getPosition()
    // (or target - player with a target); cityCameraMoveForward supplies it.
    // OG-622: with `move` (CityRender, playerMoveOnClock set) a held stick is PlayerTest::move 0x3026b9: the turn, the clip
    // and its rate on the Character clock and the +0xf0 mode byte; updatePlayerAnimation's root motion then moves the
    // body. A frame without a stick stores nothing: the run goes on until playerStopMoving or playerCharacterStop, as in
    // the original. Without `move` (a playback no CityRender drives, or OPENGANGSTAR_OG622_LEGACY_WALK=1) it is the
    // pre-OG-622 stand-in: the pose faces the stick and runs at CityOpening::runSpeed.
    void walk(const CityOpening& opening, const CityTerrain& terrain,
              std::array<float, 2> input, double deltaMs, const std::array<float, 3>& forward,
              const std::optional<CityPlayerMove>& move = std::nullopt);
    // OG-622: PlayerTest::stopMoving 0x3019c9 on the player's Character clock (COnFootControlHandler::handleStickReleased
    // 0x32e5ed): the run's or the walk's stop clip and mode 1. Without playerMoveOnClock only the pose's walk ends.
    void playerStopMoving(const CityOpening& opening, bool fast);
    // OG-622: Character::Stop 0x2f1d3d on it: mode 1, then setAnimation(getSpecificAnimation(212), 1.0f, false, false,
    // false). Without playerMoveOnClock only the pose's walk ends.
    void playerCharacterStop(const CityOpening& opening);
    // OG-622 review: PlayerTest::Respawn's tail 0x304ba4..0x304bd6 on it: setAnimation(-1), setAnimation(165, 1.0f, false,
    // false, false), +0xf8 (the next animation) = -1. Nothing without playerMoveOnClock (the clock kept its clip before).
    void playerRespawnAnimation(const CityOpening& opening);
    // OG-465: the shop button (COnFootControlHandler::onEvent 0x32ed5d, button released -> handleEnterShopPressed
    // 0x32e5bd -> Shop::trigger(true) of PlayerTest's closest shop): on foot, alive, inside the entrance marker and no
    // CControlManager lock (onEvent drops every button but the skip under one). A punch does not refuse it.
    bool canEnterShop(const CityCheckpoint& entrance) const;
    bool creditOpeningMission(size_t mission, int32_t reward);
    bool buyShopService(CityShopService service, uint32_t price);
    void damagePlayer(int32_t amount, bool bypassArmor = false);
    // OG-465: `interact` is the car button's press (enter or exit) as the frame's event pump delivered it:
    // COnFootControlHandler / CDrivingControlHandler::onEvent drop it under a CControlManager lock (carButtonAccepted).
    // drive() itself runs every frame, punch or not: GS3DStuff::update steps every Vehicle and PlayerTest::Update
    // its car interaction. An entry over an interruptible clip replaces it (PlayerTest::moveTo's run, 0x3024a2).
    CityDoorSounds drive(const CityOpening& opening, const CityTerrain& terrain,
                         std::array<float, 2> input, double deltaMs, bool interact);
    // OG-465: whether the car button reaches its handler (COnFootControlHandler::onEvent 0x32ed5d -> handleEnterCarPressed
    // 0x32e5d9 -> PlayerTest::initDriving(true); CDrivingControlHandler::onEvent's exit): no CControlManager lock. No
    // punch gate: initDriving 0x301911 tests only isInCinematic.
    bool carButtonAccepted() const;
    // OG-623 (doorStepBeforeDrive): drive()'s door part, run by the caller before the door feed: past drive()'s own gates
    // (the car placed, the opening checkpoint's tutorial time, not exploded) the car button's lock test as the frame
    // started (carButtonAccepted), the player's door clip advance (in the original the clip is on the player's Character
    // clock, which updateAnim advances after the +372 dispatch; here the feed's phase steps follow it, as they followed
    // drive()) with its end (endDoorAction) and close sound, then, with no door clip playing, the enter press
    // (carEnterPressed) for the feed's CControlManager::update part.
    CityDoorSounds stepPlayerDoorBeforeFeed(const CityOpening& opening, const CityTerrain& terrain, double deltaMs,
                                            bool interact);
    // OG-602: the CityPlayback part of the player's car entry at the door: onTargetReached's +356 clear (0x3017b8) as the
    // playback's attackControl holds it, the occupancy, the entry side and the car_open_door clip with its sound (true
    // when the clip exists and started). drive()'s immediate entry (legacy) and Vehicle::openDoor 0x313a7d of
    // updateCarInteraction case 1 (doorWalkOnPlayerTest) share it.
    bool beginPlayerCarEntry(const CityOpening& opening, size_t side);
    // OG-602: PlayerTest::setAnim(188)'s Character::setAnimation 0x2f1d91 over the playback's clock (cityPlayerRunReplacesClip).
    void playerRunReplacesClip();
    // OG-614: PlayerTest::setAnim 0x305661's Character::setAnimation 0x2f1d91 on the player's one Character clock while the
    // walk to the car door is PlayerTest's (doorWalkOnPlayerTest): `run` (the native PlayerTest now plays 188, moveTo's
    // setAnim(getSpecificAnimation(188), true, true, false, 1.0f) at 0x3024a2) selects getSpecificAnimation(188) on
    // playerCombat with its loop, +149 and +150, whose root motion Character::updateAnimation 0x2f3489 then drives
    // (updatePlayerAnimation: any clip with +149); the native PlayerTest's next animation (moveTo's 165 at the door, the
    // door clips, Stop) replaces it, and this clock goes back to PlayerTest's own animations (-1), as
    // cityPlayerRunReplacesClip leaves it. playerMoveToRun: the run is on the clock.
    void playerMoveToRunAnimation(const CityOpening& opening, bool run, bool loop, bool rootMotion, bool directional,
                                  float speed);
    // OG-602: PlayerTest::orientTowards 0x302241 on the player pose: retailPlayerOrientTurn over LevelObject::GetRight and
    // direction.normalize(), the node rotation * quaternion(0, 0, angle), then facing = GetFront. Returns aligned.
    bool orientPlayerTowards(const std::array<float, 3>& direction, float unknown336);
    // OG-646: the Player's in-place turn. Character +0x110 (direction), +0x11c (speed) and +0x120 (turning).
    struct PlayerTurn {
        std::array<float, 3> direction{};
        float speed = 0;
        bool turning = false;
    } playerTurn;
    // Character::setTurnDirection 0x2f2119.
    void playerSetTurnDirection(const std::array<float, 3>& direction) { playerTurn.direction = direction; }
    // Character::startTurn 0x2f1781: with a non-zero direction the speed, the turning byte and setAnimation(201, 1.0f,
    // true, false, false).
    void playerStartTurn(const CityOpening& opening, const CityTerrain& terrain, float speed);
    // PlayerTest::Update 0x304eec..0x304f26 and 0x305460..0x30548e, its first step: while turning,
    // Character::turnToward(direction, speed) 0x2f22d5; once aligned setAnimation(getSpecificAnimation(165), 1.0f, false,
    // false, false) and the turn is cleared.
    void updatePlayerTurn(const CityOpening& opening, const CityTerrain& terrain);
    // LevelObject::GetPosition of the objects this playback moves, by script name: the Player (seated or not: his scene
    // node's position), the car and the fight NPCs; nullopt for any other.
    std::optional<std::array<float, 3>> scriptObjectPosition(const CityOpening& opening, std::string_view name) const;
    // What MoveTo (24) of the Player reaches (RetailTravelHooks objectFront / playerSetTurnDirection / playerStartTurn /
    // movePlayer). `teleport` is ScriptManager::moveObject 0x33f0f9 of him to a Transformation. A target that is not a
    // Transformation has no GetFront or teleport here and throws. Everything passed must outlive the hooks.
    void bindPlayerScriptMove(RetailTravelHooks& travel, const CityOpening& opening, const CityTerrain& terrain,
                              const RetailScriptTransformations& transformations,
                              std::function<void(const CityCinematicPlacement&)> teleport);
    // OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1 only (OG-614 put the run on the Character clock: playerMoveToRunAnimation):
    // the OG-602 STAND-IN (partial; OG-602 review follow-up): replaces Character::updateAnimation 0x2f3489's root motion
    // of moveTo's run (+149 set, +150 clear: the sampled root delta in the node's frame, ROOT_MOTION.md), not ported
    // for the player. It moves the pose at the run clip's root speed (cityPlayerRunSpeed, a constant, not the sampled
    // per-frame delta) along the pose's front, through the body as walk()'s run (the same stand-in), with walk()'s
    // CityRender ground and wall guards; the velocity is set after this frame's world step (a one-frame lag). The
    // caller gates it on anim 188 with +368 set (the original applies the root motion of any clip with +149). `run`:
    // the run is on this frame (playerMoveToRun); its first frame off ends the pose's run clip.
    void runPlayerMoveTo(const CityOpening& opening, const CityTerrain& terrain, double deltaMs, bool run);
    // OG-602: Vehicle::isDoorClear 0x30a731(left, PlayerTest +184) of `vehicle` with the player's collision body as the
    // ignored body. OG-615: PlayerTest +184 is CityCharacterBody::collisionBody (kept with or without its collisions);
    // none (no player body made, or its world gone): NULL.
    bool playerDoorClear(const RetailVehicle& vehicle, bool left);
    // OG-615: PlayerTest::Update's CheckDestination 0x304f5a (Character::CheckDestination 0x2f2135, the Character at
    // PlayerTest +4) over the player's body (CityCharacterBody::checkDestination): destination +0x60 from the pose's
    // GetPosition, writes adjustedDestination (+0x6c) and playerDestinationReachable (+0x78). Throws without the player's
    // body or its PhysicAttributes (PlayerTest's +0x1c, allocated by PlayerTest(b2World*) 0x3038ba..0x3038c8).
    void checkPlayerDestination();
    // OG-602: the CityPlayback car's Vehicle for PlayerTest::moveTo's door dummies and Vehicle::isDoorClear. The original's
    // car has its Vehicle from Vehicle::Load; CityRender creates it at the car's first step, so a car never stepped
    // (a parked car not yet entered) gets it here (loadVehiclePhysics), and steps from then on as every GS3DStuff::update
    // Vehicle does (drive()'s parked-car step).
    RetailVehicle& playerCarVehicle(const CityOpening& opening, const CityTerrain& terrain);
    // OG-602: EventManager::raise(EvNPCVehicle {19, +8 id, +12 vehicle}) 0x35494d through the session's AIManager.
    void raiseNpcVehicleEvent(const CityOpening& opening, const CityTerrain& terrain, int32_t id, RetailLevelObject* vehicle);
    // OG-465: the car door action and its CControlManager lock, the word (Character::openVehicleDoor 0x2f508c /
    // 0x2f50be, PlayerTest::updateCarInteraction 0x3041a2 and PlayerTest::stopDriving 0x3047c6 lock at its start;
    // PlayerTest::updateCarInteraction 0x304288 and finishedStopDriving 0x301e9a unlock at its end).
    void beginDoorAction(size_t side, bool exiting, bool alreadyOpen = false);
    // OG-546: Vehicle::closeDoor 0x30a58d of PlayerTest::switchAnim 0x303bb9 (cases 9..12) on the CityPlayback car: a
    // SpawnPoint car's door, or a level car's that an NPC left open (its own moves with doorAction).
    void closePlayerCarDoor(bool left);
    // Vehicle::isDoorClosed 0x307e79 (left, right) of a car with door animators.
    std::array<bool, 2> playerCarDoorsClosed() const;
    void endDoorAction(bool keepLock = false); // OG-707: keepLock: PlayerTest::finishedStopDriving unlocks
    // OG-686: Character::setAnimation 0x2f1d91 of the player's clip `id` (26 / 28) in updateCarInteraction case 12.
    void beginDriverThrow(const CityOpening& opening, int32_t id);
    // The door action goes back to the open clip's end: +372 12 / 13 and 3 have not started the enter clip yet.
    void holdDoorOpen(const CityOpening& opening);
    // OG-623: drive()'s gates (the opening car actor and checkpoint, the player, the car placed and not retired, the
    // tutorial time), shared by drive() and stepPlayerDoorBeforeFeed: the car, or NULL.
    CityVehiclePose* driveGatedCar(const CityOpening& opening, const CityTerrain& terrain);
    // OG-623: the player's door clip advance of drive() / stepPlayerDoorBeforeFeed (its end: endDoorAction and the close
    // sound). True while a door clip with the player car clips still plays (drive()'s early return).
    bool advancePlayerDoorAction(const CityActor& actor, const CityOpening& opening, CityVehiclePose& car, double deltaMs,
                                 CityDoorSounds& sounds);
    // ---- OG-608: the car button's jump-out above 18 km/h (PlayerTest::stopDriving 0x304856..0x304864, then
    // PlayerTest::updateCarInteraction case 9 0x30449c..0x30457e, case 10, switchAnim's cases 7 / 8 0x303e76..0x303eec and
    // case 11's finishedStopDriving), the CityPlayback parts CityRender's CityPlayerCarHost answers with.
    // Vehicle::openDoorFromInside 0x3139f9's door clip on `side` (CityVehiclePose::jumpOutDoor, restarted by a second
    // call as setDoorAnim restarts the timeline), at the Vehicle's doorAnimationScale `rate`. False without the car.
    bool beginJumpOutDoor(const CityOpening& opening, size_t side, float rate);
    // Case 9's Character::SetPosition 0x2f2c61 (vt+0x40 at 0x3044c2) of the left door dummy's absolute position
    // (`door`): the pose stands there at the ground's height under it (PlayerTest::Update's PhysicAttributes::GetHeight
    // 0x3053bc), facing the scene rotation PlayerTest::stopDriving's setRotation gave it (`yaw`, CityRender degrees). CityRender's
    // seat (CityVehiclePose::occupied, which draws the seated player) is left here: Vehicle::stopDriving's setDriver(0)
    // at the press, with that exit's gear 1 and lights off; the car keeps its speed (no Vehicle::immobilize on this path).
    void placeJumpOutPlayer(const CityTerrain& terrain, const std::array<float, 3>& door, float yaw);
    // Case 9's b2Body::SetXForm 0x3044f6 of PlayerTest +184 (the player's CityCharacterBody), (GetPosition X / 100,
    // GetPosition Y / 100), angle 0.0f. False without the player's body (the original's NULL +184 faults).
    bool syncPlayerBodyToPosition();
    // Case 9's facing (Character +0x38) = -LevelObject::GetRight 0x317855 of the car (`right`; 0x30451c..0x304532: the
    // sign words flipped by `adds 0x80000000`).
    void facePlayerAwayFromVehicleRight(const std::array<float, 3>& right);
    // Character::setAnimation 0x2f1d91 (vt+0xa0) of the jump-out clips 7 / 8 (case 9's 0x304550: 7, doorAnimationScale,
    // loop false, +149 true, +150 false) and of switchAnim's -1 after them (0x303eea) on the player's Character clock
    // (playerCombat), which CityRender draws (cityPlayerCombatClip) and whose end runs PlayerTest::switchAnim.
    bool playerJumpOutAnimation(const CityOpening& opening, const CityTerrain& terrain, int32_t id, float speed, bool loop,
                                bool rootMotion, bool directional);
    // PlayerTest::switchAnim 0x303bb9's cases 7 / 8 (0x303e76) at the jump-out clip's end on the player's clock
    // (updateAnim 0x303fe9 -> switchAnim): the native PlayerTest's body (RetailPlayer::switchAnim), bound by CityRender
    // (CityPlayerCarHost). Empty: the clip end throws (no PlayerTest to answer it).
    std::function<void()> playerCarSwitchAnim;
    // ---- OG-595: the player pulled out of the driver's seat by an NPC (WANTED.md "OG-595").
    // PlayerTest::stopDriving 0x304701(state, left) on the native PlayerTest, which Character::throwOutDriver 0x2f4d6e
    // calls with (14, true): bound by CityRender with the player car clips. Empty: there is no PlayerTest that could end
    // the pull-out, so no NPC goes to the player's car (vehicleApproachHolds counts it).
    std::function<void(int32_t state, bool left)> playerStopDriving;
    // Character::positionInVehicle 0x2f4a79(left) of the player (SetPosition at the seat point of the left door) and the
    // scene rotation of PlayerTest::stopDriving 0x3047b4: the player leaves CityRender's seat there. `yaw`: degrees.
    void placeThrownOutPlayer(const CityTerrain& terrain, const std::array<float, 3>& seat, float yaw);
    // An NPC whose Character::openVehicleDoor 0x2f4fed locked the controls (0x2f508c) and immobilized the car while the
    // player sat in it, until his throwOutDriver. Deviation: nothing in the original unlocks or mobilizes when he never
    // gets there (killed, hit or despawned during the door clip), and the player stays locked in the car for good.
    // stepDriverPulls gives both back then.
    struct DriverPull {
        std::string attacker;
        std::weak_ptr<CityVehiclePhysics> car;
        bool locked = false, immobilized = false; // who found the controls free / the car mobile before
    };
    std::vector<DriverPull> driverPulls;
    void stepDriverPulls(const CityOpening& opening, const CityTerrain& terrain);
    bool playerThrownOut = false; // from placeThrownOutPlayer to the thrown-out clip (30..33): the body collides with nothing
    // The probes' counts.
    std::uint64_t vehicleApproaches = 0, vehicleDoorsOpened = 0, playerThrowOuts = 0, driverThrowOuts = 0;
    std::uint64_t driverPullsReleased = 0, playerThrownClipEnds = 0;
    std::map<std::string, std::uint64_t> vehicleApproachHolds; // NPC::goToVehicle calls that did nothing, by reason
    // The jump-out's counters: case 9's door placements, the clip ends switchAnim took, and the root displacement the
    // clip moved the pose by (cm, summed; Character::updateAnimation's +149 root motion, see updatePlayerReaction). OG-614:
    // the distance PlayerTest::UpdateSceneNode's read of the body moved the pose by after each world step with 7 / 8 on
    // the player's clock (the body the root velocity drives).
    uint64_t jumpOutPlacements = 0, jumpOutClipEnds = 0;
    float jumpOutRootTravelCm = 0;
    // OG-614: PlayerTest::Update's updateAnim 0x30539a runs before GS3DStuff::update's physics loop: CityRender runs it in
    // its object pass's Vehicle part before drive() and the world step (updatePlayerAnimation), and updatePlayerFight
    // leaves it. False (a playback no CityRender drives, or OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1): updatePlayerFight
    // runs it after the world step, as before OG-614.
    bool playerAnimationBeforeWorldStep = false;
    // OG-622: PlayerTest's own idle and run are on the player's Character clock, as every other animation: walk's `move`,
    // playerStopMoving and playerCharacterStop select them, goToIdle's 165 (166) is kept, and updatePlayerAnimation takes
    // a live player's -1 (CityRender's door and seat clips, which it draws itself, and a new playback) to the idle. False
    // (a playback no CityRender drives, or OPENGANGSTAR_OG622_LEGACY_WALK=1): the clock's -1 stands for them. Set by
    // CityRender each frame with playerTargetLocked, PlayerTest +0x162 of the payphone attacker's lock, which
    // PlayerTest::switchAnim reads at a stop clip's end (the fight lock is locoLockTarget).
    bool playerMoveOnClock = false;
    bool playerTargetLocked = false;
    // OG-614: PlayerTest::updateAnim 0x303fe9 on the on-foot branch (not with hideMesh's +0xec 0x800, OG-504), with the
    // opening's player Character (CityOpening::payphone): updatePlayerReaction.
    void updatePlayerAnimation(const CityOpening& opening, const CityTerrain& terrain, double deltaMs);
    // OG-626: PlayerTest::Update's CControlManager::update 0x304fc2 (reached from updateAnim's block by `b 0x304fbe` at
    // 0x30541e) runs after updateAnim 0x30539a and before GS3DStuff::update's b2World::Step 0x2e095a: CityRender runs its
    // part (the frame's punch, lock and weapon presses, the stick events, the on-foot or sniper handler's update) in its
    // object pass's Vehicle part right after updatePlayerAnimation, before drive() and the world step. Set by the caller
    // each frame; false (a playback no CityRender drives, or OPENGANGSTAR_OG626_LEGACY_CONTROL_ORDER=1 and the legacy
    // toggles that imply it): the part runs after the world step, as before OG-626.
    bool controlUpdateBeforeWorldStep = false;
    // OG-626: with controlUpdateBeforeWorldStep, the check at the start of that part: this frame's updatePlayerAnimation
    // ran, and the world (the terrain's vehicle world: drive()'s car frame or stepCharacterWorld) has taken no frame
    // since. Throws std::logic_error otherwise. Each updatePlayerAnimation allows one such check.
    void requireControlUpdateBeforeWorldStep(const CityTerrain& terrain);
    // OG-626: the vehicle world's frame count at this frame's updatePlayerAnimation (requireControlUpdateBeforeWorldStep).
    bool animationFrameMarked = false;
    std::optional<std::uint64_t> animationWorldFrames;
    // OG-425: one game frame of the car's original Vehicle (CityVehiclePhysics) with the drive input (throttle
    // input[1], screen-right steering input[0]; zero for an empty car), and the pose / statistics it writes.
    void stepVehiclePhysics(const CityActor& actor, const CityTerrain& terrain, CityVehiclePose& car,
                            std::array<float, 2> input, double deltaMs);
    // OG-602: stepVehiclePhysics's creation of the car's Vehicle (Vehicle::Load), also run by playerCarVehicle.
    void loadVehiclePhysics(const CityActor& actor, const CityTerrain& terrain, CityVehiclePose& car,
                            std::optional<CityNavigation::TriangleRef> ground);
    // OG-686: `hasVehicle`: the pose takes an existing Vehicle over, which needs no ground under it.
    bool spawnVehicle(const CityActor& actor, const CityTerrain& terrain,
                      std::array<float, 3> position, float yaw, bool hasVehicle = false);
    // OG-579: the enabled car's pose itself, wherever it is kept. `listZeroKept`: spawnVehicle's kept list-0 place.
    std::optional<CityVehiclePose> enabledVehicle(const CityActor& actor, const CityTerrain& terrain,
                                                  std::array<float, 3> position, float yaw,
                                                  std::optional<std::uint64_t> listZeroKept, bool hasVehicle = false);
    // OG-295: the opening vehicle actor's car (the mission's Vehicle LevelObject, aHummer_00) at its
    // placed pose; drive() and activateNextMissionVehicle (vulkan.cpp) are its two callers.
    // openingVehicleRetired: after the LC mission's payout the parked car is gone until a later
    // mission's own staging (postLcVehicleActive). OG-579: and the opening car once the player left it for a parked
    // SpawnPoint car (openingCarLeft), until script 18's intro stages its own car.
    bool openingVehicleRetired() const
    {
        if (postLcVehicleActive) return false;
        return nextMissionVehicleActive ? openingMissionsPaid[1] : openingCarLeft;
    }
    bool placeOpeningVehicle(const CityOpening& opening, const CityTerrain& terrain);
    void advancePayphone(const CityOpening& opening, double deltaMs, RetailMission& mission,
                         RetailMissionHost& missionHost);
    // OG-179: a cinematic MoveTo(Player) to a non-vehicle target (placement.playerTeleport) is
    // PlayerTest::teleportTo 0x304895 on the one native PlayerTest (RetailPlayer, vulkan.cpp
    // teleportCityPlayer), seated or on foot. These are its player callees on this playback's pose:
    // sceneNode->setRotation (the pose yaw is authoredPoseYaw of the quaternion's toEulerDegree Z), Character::SetPosition
    // and PhysicAttributes::Init (the ground triangle; see the definition).
    void setTeleportedPlayerRotation(const std::array<float, 4>& rotation);
    // facing = LevelObject::GetFront() 0x31782d of the player: minus the second column of its
    // absolute transformation, here the pose yaw rotation.
    void storeTeleportedPlayerFacing();
    void setTeleportedPlayerPosition(const std::array<float, 3>& position);
    // OG-313: PhysicAttributes::Init 0x3200f9 is RetailHeightController::init (OG-197) on the
    // player's PhysicAttributes over terrain.heightmap; the pose's groundTriangle becomes the ground
    // index of the selected triangle. Init leaves the position as it is (see the definition).
    void initTeleportedPlayerPhysics(const CityTerrain& terrain, uint16_t material, uint16_t triangle,
                                     const std::array<float, 3>& position);
    // OG-324: PlayerTest::Update 0x304ec9's floor (0x30539e..0x3053ee, ACTOR_FLOOR.md), on frames where
    // Update takes its 0x304f92 branch (movementFlags 0x800 clear: the mesh is not hidden in a car):
    // floor = PhysicAttributes::GetHeight 0x31ff49(GetPosition(), 0, false) on the player's
    // PhysicAttributes (RetailHeightController::height), then the pose = (x, y, floor). Runs only on a
    // pose Init seeded (CityPlayerPose::physicInfoInit); see the definition.
    void updatePlayerFloor(const CityTerrain& terrain);
    // PhysicInfo[0] of the player's PhysicAttributes; null before the first Init.
    const RetailHeightState* playerPhysicInfo() const;
    // OG-340: the player's PhysicAttributes controller (its PhysicInfo and local cliff bodies); null
    // before the first Init.
    const RetailHeightController* playerPhysicAttributesController() const;
    // The player's PhysicAttributes (a one-slot RetailHeightController over a terrain's heightmap
    // context), created at its first Init; copies of this playback share it.
    std::shared_ptr<CityPlayerPhysicAttributes> playerPhysicAttributes;
    // OG-697: the scene's place of a tail target this frame (the first call makes his Character); NULL: he is no target
    // any more (an empty name: nobody is).
    void followSpiedTarget(const CityOpening& opening, const CityTerrain& terrain, std::string_view name,
                           const std::array<float, 3>* position);
    std::uint64_t spiedTargetAttacks = 0; // EvNPC 9 raised for such a target (MissionConditionStayBetween::onEvent)
    void spawnFightOpponent(const CityOpening& opening, const CityTerrain& terrain,
                            const CityCinematicPlacement& placement, bool attacking);
    // OG-422: NPCWeapon (82, 0x33a616) on a named NPC: NPC::SetWeapon 0x2fda11 (+392 = type, a gun gives way to
    // Fists) and NPC::equipWeapon(false, false) 0x2fe269 on its live fight Character, if any.
    void setNpcWeapon(const CityOpening& opening, const CityTerrain& terrain, std::string_view name, int32_t type);
    // OG-181: NPC +424 of a named NPC: a spawned fight opponent's live word (AttackAsGood/Bad
    // rewrite it), else the actor's NPC::Load word; nullopt for an object without one.
    std::optional<int32_t> npcFaction(const CityOpening& opening, std::string_view name) const;
    // The player's lock and punch in a fight (OG-447). A lock press is PlayerTest::toggleLock 0x301359: a locked target
    // is let go (_SetTarget(0, true)); with none it only flips +0x161, which nothing reads, so it locks nothing. A
    // punch press is PlayerTest::attack 0x305a1d: acquireTarget 0x3035d1 first (no target: playerAttackableTarget
    // becomes the lock), then the punch. PlayerTest::Update 0x304ec9 lets a dead, hidden (disabled) or near-vertical
    // (more than cos 15 degrees off the horizontal) target go: updatePlayerLock, once per frame before this (OG-507).
    // OG-453: `released` is the attack button's release (COnFootControlHandler::handleAttackReleased 0x32e69d).
    // OG-457: `stickMoved` is a stick move this frame (the on-foot WASD / gamepad stick movement, EvStickMove with a
    // magnitude above 0): COnFootControlHandler::handleStickMove 0x32e615's resetStickState (unknown28[2] = 0 at
    // 0x32e63c) closes the 500 ms combo window. Each call also runs CControlManager::update's attack part, with its
    // 5000 ms combat exit (0x32d778..0x32d79e).
    // OG-461: `stickReleased` is the stick's release this frame (EvStickReleased: the movement went back to none):
    // COnFootControlHandler::handleStickReleased(false) 0x32e5ed, PlayerTest::resumeAttacking in combat. The lock
    // button is dropped during a CControlManager lock (onEvent 0x32ed5d).
    void punchLocoOpponent(const CityOpening& opening, const CityTerrain& terrain,
                          double deltaMs, bool pressed, bool lockPressed, bool released = false, bool stickMoved = false,
                          bool stickReleased = false);
    // OG-447: PlayerTest::getAttackableTarget(this, Fists, NULL) 0x303315 (the ported retailPlayerGetAttackableTarget)
    // over the enabled fight Characters (locoOpponents in name order, then the payphone attacker: its body once
    // ActorAttack made one, else `payphoneLock`'s placement) and the Player: an NPC with LevelObject +4 bit 2, alive,
    // not dying and on screen (viewFrustum), hostile to the player unless the weapon is Fists (always, here); with
    // Fists only within twice its range; the best (front . direction) * (1 - d2 / range2) (* 0.6 for NPC +428 1).
    std::optional<std::string> playerAttackableTarget(const CityOpening& opening, const CityTerrain& terrain,
                                                      const CityCinematicPlacement* payphoneLock = nullptr);
    // OG-447: the payphone fight's PlayerTest::attack -> acquireTarget: whether playerAttackableTarget takes the
    // attacker WaitForLock (108) waits on (`lockTarget`, its placement).
    bool acquirePayphoneLock(const CityOpening& opening, const CityTerrain& terrain,
                             const CityCinematicPlacement& lockTarget);
    // OG-449: CameraManager::tappedTarget 0x332f95's hit for a screen ray (retailVisibilityRayFromScreen):
    // getClickedTarget 0x332cf5 (the ported retailCameraClickedTarget) with primary set (s_type 5 only), then
    // without, over the list-0 objects playerAttackableTarget walks (the same order); a dead hit (vt+0x54) is none.
    // A candidate must be enabled, its scene node visible, on screen (viewFrustum), LevelObject +4 bit 2, alive and
    // skinned; its box is the skin mesh box (meleeSkinBox), padded by d2 / 40000 (doubled for s_type 5 when
    // `flags240 & 0xfe`). The name of the hit Character, or none.
    std::optional<std::string> tappedTarget(const CityOpening& opening, const std::array<std::array<float, 3>, 2>& ray,
                                            uint32_t flags240, const CityCinematicPlacement* payphoneLock = nullptr);
    // OG-447: LevelObject::isVisibleOnScreen 0x31696d's CameraManager camera SViewFrustum (the camera node of the
    // renderer's last CameraManager::update); bound by the renderer each frame. None: the lock throws. Held by
    // pointer so that city_view.h does not pull retail_visibility.h (and Box2D) into every includer.
    std::shared_ptr<const RetailVisibilityFrustum> viewFrustum;
    // OG-415: one frame of the melee AI: the player's punched reaction, the payphone attacker and every fight
    // opponent (NPC::Update's attack branch over the ported NPC::attackTarget()).
    void updateLocoFight(const CityOpening& opening, const CityTerrain& terrain, double deltaMs);
    // OG-477: updateLocoFight split as GS3DStuff::update runs it. updateFightNpcs is the fight NPCs' NPC::Update (the
    // payphone attacker and every fight opponent): updated in the list-0 walk right after their checkForDespawn
    // (0x2e0b44), ahead of PlayerTest::Update and the Vehicle updates (OG-480: the frame's walk interleaves them with
    // the SpawnPoint objects in list 0's Add order through updateFightNpc below; this whole-frame form keeps the
    // payphone attacker, then actor order); it
    // advances the melee clock (meleeRealTimeMs) for the frame. updatePlayerFight is PlayerTest::Update's part
    // (0x2e08a4): the player's punched reaction (updateAnim / switchAnim), then the BulletTraceManager animate pass. It
    // does not advance the clock. updateLocoFight is both, in its pre-OG-477 order (the reaction first).
    void updateFightNpcs(const CityOpening& opening, const CityTerrain& terrain, double deltaMs, bool advanceClock = true);
    // OG-480: updateFightNpcs split per NPC, for the list-0 walk in Add order. fightNpcObjects appends the fight NPCs
    // in list 0 (the payphone attacker once ActorAttack(attacker, Player) issued, every fight opponent not disabled) with
    // their Add sequence; updateFightNpc is one of them's NPC::Update (updateFightNpcs' body for it, with the frame's
    // clock already advanced: advanceMeleeClock).
    void fightNpcObjects(const CityOpening& opening, std::vector<CityListZeroObject>& objects) const;
    // OG-617: Vehicle::cleanTargets 0x30a491 (Vehicle::OnDespawn 0x310e75's vt+0xa0, 0x310ec2) of `car` over
    // CityRender's GameObjectManager list 0 (GetFirst(0), then +0xc). The category-5 objects run the shared body
    // retailVehicleCleanCharacterTargets in list 0's Add order: `objects` (the SpawnPoint slots with their Add
    // sequence; a slot without NPC words is no Character of this walk), the payphone attacker and the fight opponents in
    // list 0 (fightNpcObjects: a disabled one left list 0 and keeps its words, as in the original). Rows: +0x104 is
    // CityMeleeState::vehicleTarget (NPC::SetTarget(NULL): cityNpcSetTarget, vehicleTargetMaxHealth 0), +0xc4 the
    // Character's CityCharacterBody +196, vt+0xbc getVehicle a crew pedestrian's Character +188 (OG-537; a fight NPC
    // rides none). The category-3 objects (every Vehicle of the terrain's vehicle world: retailVehicleCleanVehicleTarget,
    // +0x8c) follow: each row reads and stores only its own object's words, so the two categories' order does not
    // change the result. A crew pedestrian seated in `car` throws (vt+0xb8 setVehicle(NULL) of a seated crew: no
    // despawn of a car with a seated crew is modelled, OG-537).
    void cleanVehicleTargets(const CityOpening& opening, const CityTerrain& terrain, RetailVehicle& car,
                             std::vector<CityListZeroObject> objects);
    // OG-617: Vehicle::OnDespawn 0x310e75's Player rows that CityPlayback holds (after cleanTargets and +0x8c = 0):
    // GetPlayer() +0xc8 (the player Character's +196, its CityCharacterBody's word) naming `car` = NULL (0x310f54), and
    // +0x108 (the player Character's +260, CityPlayback::playerCombat) naming `car` throws: its Character::SetTarget(NULL)
    // and PlayerTest::_SetTarget(NULL, true) 0x301261 (0x310f68..0x310f7a) have no CityRender receiver, and no CityRender
    // path stores a car in the player's +260.
    void cleanPlayerVehicleRows(RetailVehicle& car);
    void updateFightNpc(const CityOpening& opening, const CityTerrain& terrain, double deltaMs, const CityListZeroObject& npc);
    // OG-418: GS3DStuff::checkForDespawn 0x2dd0c1 (the ported retailGs3dCheckForDespawn) of one fight NPC (the payphone
    // attacker or a fight opponent) at its list-0 place (0x2e0880), ahead of its NPC::Update (0x2e0b44). Its +4 is
    // cityScriptCharacterFlags4 (the NPC record's word as LevelObject::enable / Character::init leave it, with Release's
    // 0x400: disablePending / payphoneDisablePending). Every retail NPC record is 0x240 or 0x244, so only a Released
    // fight NPC passes the +4 & 0x490 test (0x2dd0d4); a script that still holds the NPC (no Release) keeps it whatever
    // its distance. A Released one: dead (vt+0x54, health <= 0), or alive without the cop chase keep (NPC +428 == 3 with
    // +356 & 0x200 within 15000 cm of the player), goes once +4 & 0x800 (never set on an NPC) or its squared distance from
    // SpawnPoint::s_outterCenterCiv (this frame's `centers`) reaches 9000000. The despawn is GameObjectManager::despawn
    // 0x316579 of a named object: LevelObject::disable (disableFightNpc). A named NPC has no dead-body fade (NPC::Update
    // 0x2fff34: +0x1c != NULL skips 0x3005a8), so this is the only removal of a fallen fight NPC the script released.
    enum class FightNpcDespawn { kept, despawned, noPosition };
    FightNpcDespawn checkFightNpcForDespawn(const CityOpening& opening, const CitySpawnCenters& centers,
                                            const CityListZeroObject& npc);
    // OG-418: LevelObject::disable of a fight NPC (GameObjectManager::despawn's named branch, 0x3165b0, and the script
    // Disable): it leaves list 0 (disabled, no pending Release). Shared by checkFightNpcForDespawn and
    // GS3DStuff::forceDespawn(5) (forceDespawnCityObjects).
    void disableFightNpc(const CityOpening& opening, const CityListZeroObject& npc);
    void advanceMeleeClock(double deltaMs);
    void updatePlayerFight(const CityOpening& opening, const CityTerrain& terrain, double deltaMs);
    // OG-565: PlayerTest::Update 0x304ec9's death branch (0x304f72..0x3050e0, 0x305706..0x30575c): with neither death bit
    // (+0xf0 0x4000 / 0x2000) and health <= 0, unless in a hit-by-car clip (17..21, Character::isInHitByCarAnimation),
    // Character::die(!(seated || +384)) (`seated`: +0xf0 0x400 and Character::getVehicle, the caller's test), then
    // lrand48() % 2 selects sound 138 or 127 (SoundManager +140 = 1 around playEx). Returns whether die ran.
    bool updatePlayerDeath(const CityOpening& opening, const CityTerrain& terrain, bool seated);
    // The payphone fight's attack button (`locked`: the caller's payphone lock). OG-457: `stickMoved` as for
    // punchLocoOpponent; `acquireLock` is PlayerTest::attack's acquireTarget 0x3035d1 for a press the caller did not
    // see, CControlManager::update's buffered press (EvVirtualButton Pressed): with no lock it runs and returns the
    // lock state (empty: no acquire). OG-461: the on-foot attack button outside the fight scripts: with no payphone
    // attacker the press and release still reach COnFootControlHandler (the punch swings at nothing); `stickReleased`
    // as for punchLocoOpponent.
    // OG-499: PlayerTest::Update 0x304ec9's lock block over locoLockTarget: a dead target gets
    // PlayerTest::onObjectKilled 0x304c05 (cityPlayerOnNpcKilled: the kill line, EvPlayer(22) 0 / 7 / 1), then a dead,
    // hidden (disabled) or near-vertical target is let go. Returns the target kept (end: none); the caller stores it.
    // OG-637: `turn` as for updatePlayerLock (an alive, shown target first gets the block's orientTowards).
    std::map<std::string, CityFightOpponent, std::less<>>::iterator updateLocoLock(
        const CityOpening& opening, const std::optional<CityPlayerLockTurn>& turn = std::nullopt);
    // OG-507: PlayerTest::Update 0x304ec9's lock block 0x3051f0..0x305224 once per frame on foot (after the fight NPCs'
    // list-0 walk, before the attack path's presses and updatePlayerFight's updateAnim), whatever the path: over
    // locoLockTarget (updateLocoLock), else over the payphone attacker's lock (`payphoneTargetLocked`, the caller's):
    // the attacker's body once ActorAttack made one (dead: onObjectKilled, then let go; hidden or near-vertical: let go),
    // else `payphoneLock`, WaitForLock's placement (hidden or near-vertical: let go). Nothing in an occupied car.
    // OG-637: with `turn`, a target that is neither dead nor hidden first gets the block's PlayerTest::orientTowards
    // 0x3056d0 (0x30568a..0x3056d8: only when PlayerTest +0xf0 & 0xfe is clear, turn->flags240) of GetPosition - the
    // target's GetPosition, at turn->unknown336 (the +336 the pass stored at 0x3051c2, ahead of this block):
    // orientPlayerTowards, the one turn body. Then the near-vertical test (0x30523e). Without `turn` (the legacy orders:
    // OPENGANGSTAR_OG637_LEGACY_NO_LOCK_ORIENT=1 and the toggles implying it, and the callers that store no +336) no turn
    // runs, as before OG-637.
    void updatePlayerLock(const CityOpening& opening, bool& payphoneTargetLocked,
                          const CityCinematicPlacement* payphoneLock = nullptr,
                          const std::optional<CityPlayerLockTurn>& turn = std::nullopt);
    void punchPayphoneOpponent(const CityOpening& opening, const CityTerrain& terrain,
                               double deltaMs, bool pressed, bool locked, bool released = false, bool stickMoved = false,
                               const std::function<bool()>& acquireLock = {}, bool stickReleased = false);
    // The vehicle explosion and the opening's ProtectCar registration (Mission::registerCondition
    // through retailMissionRegisterCondition). The conditions are evaluated by Mission::update
    // state 4 only (OG-149), over missionConditionFrame.
    void updateMission(const CityOpening& opening, double deltaMs, RetailMission& mission);
    // RetailMissionConditionSlots::Frame over this playback: the world values the opening's
    // condition objects read (dialogue as the cinematic flag, the player or opening-vehicle
    // position, fight NPCs and the opening vehicle as targets). The target lookup reads the
    // playback when it is called.
    RetailMissionConditionSlots::Frame missionConditionFrame(const CityOpening& opening) const;
    // A Mission::fail since `presentedFailures` (Mission::failureCount) that no production failure
    // source reported: Mission::update's failing condition (failureCause = the condition's cause)
    // or a script's MissionFail. It becomes missionFailure = Mission::failureCause. Returns true
    // when it did; `presentedFailures` becomes the Mission's count.
    bool presentMissionFailure(const RetailMission& mission, int32_t& presentedFailures);
    // OG-458: script 33's wait race end (104, 0x339f64) once the race is lost (finished, rank != 1): MenuManager::
    // setText(12, -1), Race::reset 0x3386c9, ScriptManager::missionFail 0x33e8ad (Mission::fail 0x335d8d), and the
    // command returns false, so the script repeats it every tick (Race::reset leaves Race::evaluate false and
    // isPlayerWinner false, +0x14 = 0). Mission::fail moves only a running Mission (+4 >= 0, state 4) to state 6
    // (failures + 1), which the next ScriptManager::update's s_failure 1 turns into GSFailure: missionFailure = -1 then,
    // and true is returned. Any other Mission state gets only Mission::fail's nativeUnloadAllSounds (and the
    // bIsInCutscene clear), every tick: no failure screen and no retry. Nothing once missionFailure is set (the
    // GSFailure pauses the ScriptManager; the retry's rewind ends the race).
    bool failLostRace(RetailMission& mission, RetailMissionHost& missionHost);
    std::optional<float> payphoneBearing(const CityOpening& opening) const;
    std::optional<std::array<float, 3>> vehicleObjectivePosition(const CityOpening& opening) const;
};

// OG-466: Script::rewind 0x3399f1's keep test of an action-active Vehicle the rewound script enabled
// (0x339be0..0x339c32), on the CityPlayback car `car`. In order: not Vehicle::isDead 0x307b71 (vt+0x54: +920 health
// > 0); the car is PlayerTest::getVehicle (vt+0x1c, `getVehicleIsCar`); flags240 & 0x400 == 0x400 (0x339c1a);
// Character::getVehicle (vt+0xbc, the vehicle word) set. True: +4 |= 0x400 (0x339c32) and the car stays; false: Vehicle::disable (vt+0x78 at 0x339afa). `player` is the
// native PlayerTest with the player car clips; without them (nullptr) the car's occupancy is the whole state.
// OG-632: the vt+0xbc (0x339c26) goes through the non-virtual thunk 0x30121c to PlayerTest::getVehicle 0x301231
// (NULL in a cinematic while +376 is clear and no blocking commands are skipped), not to the plain vehicle word:
// RetailPlayer::getVehicle on `host`, called only once flags240 & 0x400 is set, as the original. `host` is the native
// PlayerTest's host, required with `player` and not read without it (nullptr then).
bool cityRewindKeepsPlayerCar(const std::optional<CityVehiclePose>& car, const RetailPlayer* player,
                              RetailPlayerHost* host, bool getVehicleIsCar);
// OG-466: GSFailure::update's camera test on the press (0x2e21c4..0x2e21e2): flags240 & 0x400 (0x2e21ce) and
// Character::getVehicle (vt+0xbc, 0x2e21dc) select CameraManager::enterMode(2, PlayerTest::getVehicle(), 0.0f, 0)
// (0x2e21fa), else enterMode(0, player, 0.0f, 0) (0x2e230c). Unlike Script::rewind's keep test it reads neither
// Vehicle::isDead nor which car the word names. `player` as for cityRewindKeepsPlayerCar (nullptr without the clips:
// the CityPlayback car's occupancy). OG-632: the vt+0xbc (0x2e21dc; also PlayerTest::Update's death test 0x30570c,
// which shares this test) is PlayerTest::getVehicle 0x301231 through the thunk 0x30121c, read on `host` as for
// cityRewindKeepsPlayerCar.
bool cityFailureCameraSeated(const std::optional<CityVehiclePose>& car, const RetailPlayer* player,
                             RetailPlayerHost* host);
// OG-628: GS3DStuff::update's guard of its GS3DStuff::checkVehicleProximity 0x2dc715 call (0x2e0c00). The call is
// reached when PlayerTest +372 is 0 (0x2e0a2a..0x2e0a34) and either flags240 & 0x400 is clear (0x2e0a1a..0x2e0a20) or
// it is set and the Character getVehicle (vt+0xbc at 0x2e0b98, through the non-virtual thunk 0x30121c to
// PlayerTest::getVehicle 0x301231: NULL in a cinematic while +376 is clear and no blocking commands are skipped) is
// NULL (0x2e0b9c -> 0x2e0a24). The getVehicle call is made only when 0x400 is set, as in the original.
bool cityCheckVehicleProximityRuns(const RetailPlayer& player, RetailPlayerHost& host);

// OG-495: ScriptManager::setState 0x33f1ed State1's search for the PlayerTest +0x13c car's new place (0x33f2ee..0x33f3c4):
// the scene octree's root list (every SpawnPoint root: CitySpawnScheduler's points, in district order) is walked for
// points whose group table (s_metatypesSpawnCst[+0x26]) has type 11 (a parked car); the 3D squared distance from
// `from` (the player's (PlayerTest +4) vt+0x30 GetPosition) is compared only once a point was kept (`best &&
// !(d < bestD)` skips), then SpawnPoint::hasCloseNeighbors 0x306d2d over `objects` (GameObjectManager list 0) skips a
// point with a neighbour. The nearest free point's index, or none (the original then reads +4 of the NULL point).
std::optional<size_t> cityNearestFreeParkedCarPoint(const CitySpawnScheduler& scheduler, const std::array<float, 3>& from,
                                                    const std::vector<CitySpawnNeighbor>& objects);
// OG-495: the rest of State1's PlayerTest +0x13c relocation (0x33f2c0..0x33f48e) on the CityPlayback car `car` that
// the word names. In order: the car's scene node vt+0x48 isVisible (a CityVehiclePose that exists is drawn: false is
// the caller's, for a car CityRender no longer holds); a driver (Vehicle +0x2b8: the CityPlayback car's occupant, the
// player) with Mission::getState() == 4 (`missionState`) ends it; a named car (+0x1c non-empty: every level car; a
// SpawnPoint car has no name) needs +4 & 0x400 (`released`: Release, Script case 23, or Script::rewind's kept seated
// car 0x339c32); then the search above, and at the
// nearest free point: pos = the point's +4..+0xc with pos.z = PhysicAttributes::GetHeight(car +0x18, pos, 0, false)
// 0x31ff49, vt+0x48 SetRotation(the point's +0x10 rotation) and vt+0x40 SetPosition(pos) (CityVehiclePhysics::place;
// the CityRender heading is the point's Z rotation, as the SpawnPoint spawn places a parked car). No Stop, no
// PhysicAttributes::Init. The car pose and its physics sync take the placed pose (stepVehiclePhysics then sees no
// other owner's teleport).
// OG-495: GS3DStuff::forceDespawn 0x2dc395's +4 & 0x490 test of a script-enabled Character (a fight NPC, the payphone
// attacker) on CityRender: LevelObject::Load's record word (`recordFlags4`, CityNpcRecord::flags4), LevelObject::enable
// 0x316f55's &= ~0x400 then |= 3, Character::init 0x2f1715's &= ~0x10 (Character::enable's init of an NPC), and
// Release's |= 0x400 (`released`, Script::executeCommand case 23 0x33b342).
bool cityScriptCharacterForceDespawned(uint32_t recordFlags4, bool released);
// OG-418: that +4 word itself, as GS3DStuff::checkForDespawn 0x2dd0c1 reads it (0x2dd0cc, 0x2dd10e).
uint32_t cityScriptCharacterFlags4(uint32_t recordFlags4, bool released);
enum class CityLastUsedCarRelocation {
    driverInMission, // Vehicle +0x2b8 set and Mission::getState() == 4 (0x33f43e..0x33f44e)
    notReleased,     // a named car without +4 & 0x400 (0x33f434..0x33f43c)
    noFreePoint,     // no type-11 SpawnPoint without close neighbours (the original's NULL best dereference)
    noVehicle,       // no original Vehicle yet (CityPlayback::drive creates it at the car's first frame): no
                     // PhysicAttributes for GetHeight
    relocated,
};
CityLastUsedCarRelocation cityRelocateLastUsedCar(CityVehiclePose& car, bool named, bool released, int32_t missionState,
                                                  const CitySpawnScheduler& scheduler, const std::array<float, 3>& from,
                                                  const std::vector<CitySpawnNeighbor>& objects);

// ---- OG-502: CityRender's CHudManager show / hide (HUD.md "OG-502") ----

// OG-502: ScriptManager::setState 0x33f1ed, the one body CityRender runs for every change of a ScriptManager +16 word
// (the failure cutscene scripts' and the mission cinematics': vulkan.cpp setCityScriptManagerState). The jump table
// 0x42f270 (`cmp r2, #6; bls 0x33f228`): State0 0x33f3fa, State1 0x33f430 (the statements at 0x33f246), State2 / State5
// 0x33f214 (the store only), State3 / State6 0x33f3c6, State4 0x33f234; a state above 6 takes the store only. Every path
// ends in the +0x10 store (0x33f214..0x33f218); an unchanged state returns at once (0x33f1fa..0x33f206).
//   State0: CHudManager::show 0x3235b1 (Application +0x4c; bIsInCutscene = 0, activeHud vt+0 show),
//     CameraManager::setTouchScreenInputs(true) 0x331de5, PlayerTest vt+0x98 setNextAnimation(-1, 1, false, false,
//     false), CControlManager::unlock (Application +0x48).
//   State4: bIsInCutscene = 1 and the +0x2c cinematicBars AnimObject's +0x10 = -1 (a plain store, not SetAnim), then
//     State1's statements.
//   State1: bIsInCutscene = 1, CHudManager::hide 0x323d69, showSkipButton 0x33d1b9, PlayerTest::_SetTarget(NULL,
//     false) 0x301261, Character::goToIdle 0x2f1cfd, CameraManager::setTouchScreenInputs(false) and updateUpVector(0)
//     0x332081, CControlManager::lock, WantedLevelManager storeWantedLevel 0x342a5d / resetWantedLevel 0x342f7d /
//     lock(0) 0x342a71, GS3DStuff::forceDespawn(3) and (5) 0x2dc395, then the PlayerTest +0x13c last-used Vehicle's
//     relocation (0x33f2b0..0x33f48e).
//   State3 / State6: hideSkipButton 0x33d195, (+0x4d set: resumeBlockingCommands 0x33d3d1 and +0x4d = 0:
//     resumeSkippedCutscene; OG-541: the mission cinematics' +0x14 / +0x4d on CityRender; for a Script VM owner the VM
//     host's, RetailMissionScriptHost::setManagerState, already ran before it called the World), WantedLevelManager
//     unlock / restoreWantedLevel, PlayerTest +0x179 = 0, bIsInCutscene = 0.
// `World` provides cinematicState / storeCinematicState (the owner's +16 word) and one method per callee above.
template <class World>
void cityScriptManagerSetState(World& world, int32_t state)
{
    if (state == world.cinematicState()) return;
    switch (state) {
    case 0:
        world.hudShow();
        world.setTouchScreenInputs(true);
        world.playerSetNextAnimation(-1);
        world.unlockControls();
        break;
    case 4:
        world.setInCutscene(true);
        world.storeBarsAnimation(-1);
        [[fallthrough]];
    case 1:
        world.setInCutscene(true);
        world.hudHide();
        world.showSkipButton();
        world.playerClearTarget();
        world.playerGoToIdle();
        world.setTouchScreenInputs(false);
        world.cameraUpdateUpVector(0.f);
        world.lockControls();
        world.storeWantedLevel();
        world.resetWantedLevel();
        world.lockWantedLevel(0);
        world.forceDespawn(3);
        world.forceDespawn(5);
        world.relocateLastUsedVehicle();
        break;
    case 3:
    case 6:
        world.hideSkipButton();
        world.resumeSkippedCutscene();
        world.unlockWantedLevel();
        world.restoreWantedLevel();
        world.clearPlayerUnknown377();
        world.setInCutscene(false);
        break;
    default: break;
    }
    world.storeCinematicState(state);
}

// OG-502 / OG-505: the ScriptManager +16 changes of CityRender's timeline cinematics (the payphone cinematic and the
// mission scenes, CityPayphonePlayback: each is a script's CinematicStart (15, 0x33b614: setState(1) at 0x33bd84) ..
// CinematicEnd (16, 0x33b3e6: setState(3) at 0x33c16c) section whose commands city_assets read into a track, with the
// two commands' scene times: CityMissionCinematic::cinematicStart / cinematicEnd, CityPayphoneRoute::cinematicStartMs /
// cinematicEndMs). `phase` is the scene the word was last set for (nullptr: none) and whether its 15 / 16 ran; `scene`
// is the one running now (nullptr: none); `startReached` / `endReached` say whether its time has reached its 15 / 16;
// `state` is the word. The 15 gives 1 (its +88 bars-down animation and the bar switch's State1 -> State2,
// 0x33f91c..0x33f936, are not modelled: the track draws the bars; the original's CinematicStart then blocks until
// State2, 0x33bd94 -> 0x33b62c, so the commands after the 15 wait for the bars-down span, which the tracks do not
// hold). The 16 gives CinematicEnd's 3 and then the bar switch's 0 (ScriptManager::update
// 0x33f91c..0x33f9a0: State3 sets +84 and moves to State0 once its animation is over): CityRender's track cinematics
// have no +0x2c bars AnimObject, so the two run in one frame (the bars-up span is not modelled; the original's
// CinematicEnd blocks until State0, so the commands after the 16 still come after the 0). A scene that leaves after its
// 15 and before its 16 ran (a 16 that is the scene's last command ends the scene in the frame it is reached; a scene
// replaced by another) gives 3 and 0 as it leaves; a replacing scene that has reached its 15 then gives 1. Nothing
// while nothing changes. A 15 while the word is not 0 (another owner's cinematic) throws std::logic_error.
// OG-539 (`barsSpan`): CityRender's mission cinematics have the +0x2c bars AnimObject and its bar switch
// (stepCityCinematicBars, vulkan.cpp: retailScriptManagerCinematicBarsStep over CityRender::cinematicBarsObject with
// CityRender::missionBarsAnimations' +84 / +88), and their timelines hold at the 15 / 16 until the switch releases them
// (CityTimelineBlock). Then the 15 gives 1 and the 16 gives 3 alone: the bar switch stores the State2 and the State0
// once the +88 / +84 animation is over, `startReached` / `endReached` are the timeline's blocks reached
// (CityPayphonePlayback::blockReached) and the scene does not leave while a block holds it. A scene that leaves (is
// replaced) between them still gives 3 and 0 at once (no retail scene does: cityTimelineBlocks gives every played scene
// its 16). Without `barsSpan` (OPENGANGSTAR_OG539_NO_BARS_SPAN=1, the review diagnostic) the 16 gives 3 and 0 together,
// as before OG-539.
// OG-541 (`skipping`: ScriptManager::areBlockingCommandsSkipped 0x33d03d as the 16 runs): CinematicEnd 0x33c164..0x33cb04
// reads it before setState(3) and then runs setState(0) at once (`skip = areBlockingCommandsSkipped(); setState(3); if
// (skip) setState(0);`), so a skipped 16 gives 3 and 0 together with the bars span too (no +84 bars-up span). State3's
// resume (resumeSkippedCutscene) clears the skip in between.
struct CityTimelineCinematicPhase {
    const void* scene = nullptr;
    bool started = false, ended = false;
};
std::vector<int32_t> cityTimelineCinematicStates(int32_t state, CityTimelineCinematicPhase& phase, const void* scene,
                                                 bool startReached, bool endReached, bool barsSpan = false,
                                                 bool skipping = false);

// OG-502: the CHudManager calls CityRender makes from its own state (vulkan.cpp syncCityHud), in this order:
//  1. GSWeaponShopMenu::ctor 0x2e3c49 / GSCarRepairMenu::ctor 0x2e1639 hide (CHudManager::hide 0x323d69 at 0x2e3c6e /
//     0x2e1654) when CityRender's weapon shop or repair menu comes on top of GS3DStuff, and their dtors' show
//     (GSWeaponShopMenu::dtor 0x2e3c1d / GSCarRepairMenu::dtor 0x2e1615: CHudManager::show 0x3235b1 at 0x2e3c2e /
//     0x2e1626) when it leaves: `shopMenuOnTop` against the last frame's `shopMenuHidHud`.
//  2. OG-506: CHudManager::driving 0x323b35 / walking 0x323b01 run where the original calls them: CControlManager::enterCar
//     0x32d3dc (PlayerTest::updateCarInteraction case 5, 0x304282) and CControlManager::exitCar 0x32d510
//     (finishedStopDriving 0x301e38, the jump-out 0x304574, teleportTo 0x3049bc, Respawn 0x304a70, Vehicle::disable
//     0x311128), and walking itself at teleportTo 0x3048e8 / Vehicle::disable 0x31111c: the native PlayerTest's host
//     calls (vulkan.cpp CityPlayerCarHost), not this frame sync. `seatWithoutPlayerTest` gives the seat only where no
//     PlayerTest call reaches CHudManager: without the player car clips (no native PlayerTest: the car's occupancy is
//     the whole seat state, bindRetailScriptWorld) and for a car RetailPlayerDoorFeed removed under the seated native
//     PlayerTest (its carRemoved reset, no original transition: a stand-in for Vehicle::disable's walking). nullopt:
//     the native PlayerTest owns the switch, and a seat that differs from the active IHud is left to its next call.
// `World` provides shopMenuOnTop, shopMenuHidHud / setShopMenuHidHud, seatWithoutPlayerTest, drivingHudActive and
// hudShow / hudHide / hudDriving / hudWalking.
template <class World>
void cityHudFrameSync(World& world)
{
    const bool menu = world.shopMenuOnTop();
    if (menu != world.shopMenuHidHud()) {
        if (menu) world.hudHide();
        else world.hudShow();
        world.setShopMenuHidHud(menu);
    }
    const std::optional<bool> seated = world.seatWithoutPlayerTest();
    if (seated && *seated != world.drivingHudActive()) {
        if (*seated) world.hudDriving();
        else world.hudWalking();
    }
}

// OG-506: CControlManager::enterCar 0x32d38d's CHudManager statements, after its PlayerTest::startDriving (0x32d3ac):
// the occupied Vehicle's +344 bit 23 (0x800000: the car's radio on, Vehicle(int) sets it) gives ToggleButton +0x68
// toggled (+0x40) = 1 and Radio +0x6c +0x54 &= ~1 (0x32d3ca..0x32d3d8), else toggled = 0 and +0x54 |= 1 (0x32d42c..
// 0x32d43a); then CHudManager::driving (0x32d3dc), whose CDrivingHud::show reads the Vehicle's metatype for its bit 4
// (the +128 radio button for metatypes 39 / 153 / 5). The MiniMap +0x44 store (0x32d3f4) is the caller's.
// `World` provides vehicleRadioOn, setRadioToggle and hudDriving.
template <class World>
void cityControlManagerEnterCarHud(World& world)
{
    world.setRadioToggle(world.vehicleRadioOn());
    world.hudDriving();
}

// OG-506: CarBar::update 0x327735 (a regUpdatableComponents entry, every frame): PlayerTest::GetPlayer, its flags240
// bit 10 (0x400, the seat: `lsls #0x15` at 0x327748) and the SavePrimaryInterface getVehicle (vt+0xbc, 0x327756); then
// fillLeft (+0x3c) = fillWidth (+0x38) - fillWidth * Vehicle::getHealth (vt+0x50) / getMaxHealth (vt+0x4c)
// (__aeabi_idiv 0x327784). Nothing changes without the player, the seat bit or the vehicle. A zero maximum health would
// reach __aeabi_idiv's division by zero: `World::zeroMaxHealth` counts it and the fill is left as it is (no CityRender
// car has one: Structs::Car +156). `World` provides playerPresent, seatFlag, vehicle (a pointer with health and
// maxHealth, or nullptr), carBar (RetailHudBar) and zeroMaxHealth.
template <class World>
void cityCarBarUpdate(World& world)
{
    if (!world.playerPresent() || !world.seatFlag()) return;
    const auto* vehicle = world.vehicle();
    if (!vehicle) return;
    if (!vehicle->maxHealth) {
        world.zeroMaxHealth();
        return;
    }
    world.carBar().updateCar(vehicle->health, vehicle->maxHealth);
}

// OG-539: the blocking cinematic commands of a timeline cinematic, in order: its CinematicStart (15) and CinematicEnd (16)
// (city_assets' CityMissionCinematic::cinematicStart / cinematicEnd, CityPayphoneRoute::cinematicStartMs / EndMs). A scene
// with a 15 and no recorded 16 (vanEscapeDebrief, script19SecondDebrief, script20Closing: the 16 directly follows the
// scene's last command, its Dialog) gets its 16 at the scene's end. Index 0 is the 15, index 1 the 16.
std::vector<CityTimelineBlock> cityTimelineBlocks(const CityMissionCinematic& scene);
std::vector<CityTimelineBlock> cityTimelineBlocks(const CityPayphoneRoute& route);
// OG-539: whether ScriptManager +16 (`state`) releases block `index` of cityTimelineBlocks: the 15 waits for State2 (the
// bar switch's State1 -> State2), the 16 for State0 (State3 -> State0).
bool cityTimelineBlockReleased(int32_t state, size_t index);

class CityPayphonePlayback {
public:
    bool advance(const CityPayphoneRoute& route, double deltaMs, bool pressed,
                 const std::function<void(const CityAudioCue&)>& audio);
    bool advance(const CityMissionCinematic& scene, double deltaMs, bool pressed,
                 const std::function<void(const CityAudioCue&)>& audio);
    // OG-539: the same with the scene's blocking cinematic commands (cityTimelineBlocks); `released` answers from
    // cityTimelineBlockReleased about the ScriptManager +16 the scene's 15 / 16 set (CityTimelineRelease). The scene is
    // not finished while a block holds it. OG-541: `skipping` (CityPlayback::advance): the skipped section's commands run
    // up to the next block in this call, its audio cues among them (OG-541 review: stops only; PlaySfx 60 / PlayMusic 62
    // play nothing while skipped).
    bool advance(const CityPayphoneRoute& route, double deltaMs, bool pressed,
                 const std::function<void(const CityAudioCue&)>& audio, const CityTimelineRelease& released,
                 bool skipping = false);
    bool advance(const CityMissionCinematic& scene, double deltaMs, bool pressed,
                 const std::function<void(const CityAudioCue&)>& audio, const CityTimelineRelease& released,
                 bool skipping = false);
    double elapsedMs() const { return timeline.elapsedMs; }
    // OG-556: the spans of this run's commands read while blocking commands were skipped (CityCinematicSkips).
    const CityCinematicSkips& skippedCommands() const { return timeline.skippedCommands; }
    std::optional<size_t> activeDialogue() const { return timeline.activeDialogue; }
    // OG-539: whether the clock has reached block `index` (held there or released past it), and the held one.
    bool blockReached(size_t index) const { return timeline.nextBlock > index; }
    std::optional<size_t> heldBlock() const { return timeline.heldBlock; }
    // OG-539: whether this playback runs with its blocks (the overloads with `released`, and one not advanced yet: the
    // frame that starts a scene presents it before its first advance); the smoke fixtures' playbacks advanced without
    // them keep the elapsed-time 15 / 16 and no bar switch.
    bool usesBlocks() const { return withBlocks.value_or(true); }
    // OG-540: a scene whose CinematicStart (15, block 0 at time 0) ran and was released before the scene started (the
    // 15 its script runs before the pre-scene commands): before the first advance, block 0 counts as reached. With
    // `releasedThisFrame` it stands as held, so the first advance asks `released` for the frame time left after the
    // releasing retail update (CityTimelineRelease); otherwise the scene's clock starts past it.
    void beginAfterCinematicStart(bool releasedThisFrame);

private:
    bool advance(const std::vector<CityDialogue>& dialogue, const std::vector<CityAudioCue>& cues,
                 uint32_t durationMs, double deltaMs, bool pressed,
                 const std::function<void(const CityAudioCue&)>& audio);
    bool advance(const std::vector<CityDialogue>& dialogue, const std::vector<CityAudioCue>& cues,
                 const std::vector<CityTimelineBlock>& blocks, uint32_t durationMs, double deltaMs, bool pressed,
                 const std::function<void(const CityAudioCue&)>& audio, const CityTimelineRelease& released,
                 bool skipping);
    CityPlayback timeline;
    size_t nextAudio = 0;
    std::optional<bool> withBlocks; // chosen by the first advance
};

class CityStartupPlayback {
public:
    explicit CityStartupPlayback(CityScriptProgram program, uint32_t startupScript);
    bool advance(const CityOpening& opening, double deltaMs, const std::function<void(const CityAudioCue&)>& audio,
                 bool skipRequested = false);
    const std::optional<CityCameraMove>& camera() const { return selectedCamera; }
    // OG-148: the Script VM's setSceneCamera + cameraEnterMode calls (selectCamera) in execution
    // order since the last take; the host routes them to its CameraManager before the update.
    std::vector<CityScriptCamera> takeCameraCommands() { return std::exchange(cameraCommands, {}); }
    double elapsedMs() const { return timeMs; }
    float brightness() const { return 1.f - opacity / 255.f; }
    bool showsBars() const { return barsVisible; }
    bool canSkip() const { return phase == RetailCinematicPhase::startup; }
    uint32_t beginMission(uint32_t script);
    // OG-502: the ScriptManager +16 values the startup stored since the last take, in order (each a ScriptManager::
    // setState 0x33f1ed call the host runs through cityScriptManagerSetState): the Script VM's setCinematicPhase
    // requests (CinematicStart / CinematicEnd: 4 and 6 for the startup; a skipped CinematicEnd requests 6 and then 0)
    // and the bar switch's 4 -> 5 and 6 -> 0 at the next update (ScriptManager::update 0x33f91c..0x33f9a0).
    std::vector<int32_t> takeStateChanges() { return std::exchange(stateChanges, {}); }

private:
    RetailScriptExecution scripts;
    uint32_t startupScript;
    RetailCinematicPhase phase = RetailCinematicPhase::gameplay;
    std::optional<CityCameraMove> selectedCamera;
    std::vector<CityScriptCamera> cameraCommands;
    double timeMs = 0;
    uint8_t opacity = 255;
    bool barsVisible = false;
    std::vector<int32_t> stateChanges; // OG-502
};

CityDrawData prepareCityView(const CityAssets& city, const CityOpening& opening);
// OG-172/OG-185: the city path's draw inputs for one actor model placed at the identity, exactly
// as prepareCityView appends an actor (appendScene; a vehicle also records its wheels, morphs and
// nodes). Every skinned mesh carries its rest-pose software-skinned stream, characters and
// vehicles alike. Used to prove these inputs against RetailActorScene, its deformation pipeline
// and the draw list (tests/city_actor_canonical.cpp, tests/retail_actor_scene_draw.cpp).
CityDrawData prepareCityActorModel(const CityAssets& city, const CityActor& actor, bool vehicle);

// OG-185: the one triangle rule shared by city_view's appendScene and retailActorSceneDrawList
// (SKINNING.md "Zero-weight vertices"). CColladaSkinnedMesh::skin leaves a vertex whose
// influences total zero nonfinite (0 * inf), and the original GL draw shows no triangle using
// it; Vulkan's result for a nonfinite position is not relied on. Appends the triangle list
// `indices` (source vertices [firstVertex, endVertex), drawn at base + index - firstVertex) to
// `out`, leaving out every triangle with a nonfinite `position(sourceIndex)`. Returns the number
// of indices appended.
template<class Position>
uint32_t cityAppendDrawnTriangles(std::vector<uint32_t>& out, const std::vector<uint16_t>& indices, uint32_t base,
                                  size_t firstVertex, size_t endVertex, const Position& position)
{
    if (indices.size() % 3) throw std::runtime_error("Actor mesh buffer is not a triangle list.");
    const auto first = out.size();
    for (size_t triangle = 0; triangle < indices.size(); triangle += 3) {
        bool finite = true;
        for (size_t corner = triangle; corner < triangle + 3; ++corner) {
            const auto index = indices[corner];
            if (index < firstVertex || index >= endVertex)
                throw std::runtime_error("Actor mesh buffer index outside its prepared vertex range.");
            for (const float component : position(index)) finite = finite && std::isfinite(component);
        }
        if (!finite) continue;
        for (size_t corner = triangle; corner < triangle + 3; ++corner)
            out.push_back(base + static_cast<uint32_t>(indices[corner] - firstVertex));
    }
    return static_cast<uint32_t>(out.size() - first);
}
// OG-511: the vertices one node of a SpawnPoint car's actor model gives its mesh (appendScene's per-node geometry,
// before its children's): `node` indexes actor.model.nodes, `firstVertex` is relative to the mesh.
struct CitySpawnNodeRange {
    size_t node, firstVertex, vertexCount;
};
struct CitySpawnMesh {
    size_t firstVertex, firstSurface, surfaceCount;
    std::shared_ptr<const CityActor> actor;
    std::vector<CityVertex> source;
    std::vector<CitySkinRange> skins;
    CityTerrain::VehicleFootprint footprint;
    std::vector<CityNodePlacement> nodes;
    std::vector<CitySpawnNodeRange> nodeRanges; // OG-511: a car's (empty for a pedestrian)
};
// OG-511: a SpawnPoint car's Vehicle scene over its drawn mesh (CityVehiclePhysics::explosionSceneNode), per node of the
// actor model: the relative transformation explode's +952 animator (added to the scene at 0x31312a) left (none: the
// authored one) and the node's own visible flag (the animator's CVisibility tracks); `wheelsHidden`: Vehicle::hideWheels
// 0x3090b0 (postExplosion), GS3DStuff::SetVisibility 0x2dc038 of the four wheel nodes, which recurses into their meshes.
struct CitySpawnCarScene {
    std::vector<std::optional<std::array<float, 16>>> relative;
    std::vector<bool> visible;
    bool wheelsHidden = false;
    bool skinning = true; // OG-546: Vehicle::enableSkinning's word: the body and interior skins follow the live joints
};
// None while the car's explosion animation does not run and its wheels are shown (the authored mesh is drawn).
// OG-546: nor a door is open.
std::optional<CitySpawnCarScene> citySpawnCarScene(const CitySpawnMesh& mesh, const CityVehiclePhysics& body);
// OG-546: whether a SpawnPoint car's interior surfaces (CitySurface::vehicleInterior) are drawn: Vehicle::toggleInterior
// 0x307e2d's word, true from a door's opening (or explode 0x3130a1) until onDoorClosed 0x3138d5 finds both doors closed.
// `body`: the car's Vehicle, NULL for a car without one (closed); `exploded`: the CityPlayback car's own explosion.
bool citySpawnCarDoorsShown(const CityVehiclePhysics* body, bool exploded);
// OG-546: whether a surface of its car_body-node is drawn with backface culling (Vehicle::enableBackfaceCulling 0x308045).
bool citySpawnCarSurfaceCulled(const CitySurface& surface, const CityVehiclePhysics* body, bool exploded);
// OG-511: Vehicle::grabSceneNode 0x310499's anchor of the p_smoke_00 / p_fire_00 pool nodes (dummy_p_smoke_00-node, their
// parent: RetailVehicle attaches both there) on the posed SpawnPoint car; none for a model without the dummy.
std::optional<CityParticleFrame> citySpawnSmokeFrame(const CitySpawnMesh& mesh, const std::array<float, 3>& position,
                                                     const std::array<float, 3>& rotation,
                                                     const CitySpawnCarScene* car = nullptr);
// OG-531: Vehicle +884, the cop_lights.bdae pool node Vehicle::grabSceneNode 0x310499 grabs for a car model with the smoke
// dummy and hangs under its cop_lights-node, for one SpawnPoint car slot whose model has that node (retail car_cop.bdae):
// its mesh nodes (appendScene's marker meshes of the pool scene under an identity root) and their surfaces, with the
// grab's SetMaterialFlag(siren, 2, false) (cityVehicleEffectChildFlags, siren).
struct CityCopLights {
    size_t firstSurface = 0, surfaceCount = 0;
    std::vector<CityCheckpointMesh> meshes;
};
CityCopLights appendCityCopLights(CityDrawData& draw, const CityAssets& city, const CityScene& scene);
// OG-531: cop_lights.bdae's AUTO_SceneAnims_Range clip (readCityParticleClip) plus its library's CVisibility tracks
// (SChannel property 3: the clip cuts transform classes only; CSceneNodeAnimator binds every library track of the
// pool scene by target, so the timeline's absolute time also drives each mesh node's visibility). A track naming no
// node of the scene stops the load.
CityAnimationClip readCityCopLightsClip(CityAnimationLibraries& libraries, const CityScene& scene);
// Whether a car model has the cop_lights-node mount (RetailVehicle's pooled.sirenMount: root.findUid("cop_lights-node")).
bool cityCarHasCopLightsMount(const CityScene& model);
// OG-531: the +884 node's timeline in one frame of `ms`, from UpdatePhysic's siren tail words (CityVehiclePhysics::
// Effects::siren / sirenLooping): none while the node is hidden (ISceneNode::OnAnimate / OnRegisterSceneNode skip it);
// otherwise restarted at each new jumpTo (`jumps`), advanced at the setScale scale and, while setLoop(true), wrapped from
// the end back to the start as CTimelineController::update does (RetailTimeline::update: start + fmod(excess, span));
// held at the end otherwise. Returns the time from the timeline's start (the AUTO_SceneAnims_Range clip time).
std::optional<float> cityVehicleSirenTime(const CityVehiclePhysics::Effects& effects, uint32_t& jumps, float& timelineMs,
                                          float ms);
// OG-531: the +884 node posed under the drawn SpawnPoint car's cop_lights-node at clip time `timeMs`: each pool node's
// transform tracks, and its CVisibility track (key k as applyAt reads it: visible while the key value is >= 1); a hidden
// node's mesh draws nothing (its vertex range collapsed).
void poseCityCopLights(const CitySpawnMesh& mesh, const std::array<float, 3>& position,
                       const std::array<float, 3>& rotation, const CitySpawnCarScene* car, const CityScene& scene,
                       const CityAnimationClip& clip, const CityCopLights& lights, float timeMs, CityVertex* vertices);
// OG-511 (OG-294's collapse, shared): a hidden node's vertices drawn as nothing (every position the range's first).
void cityCollapseVertexRange(CityVertex* first, size_t count);
// OG-511: a world car's p_smoke_00 / p_fire_00 pool node in one frame of `ms`, from the words its Vehicle::Update and
// explode wrote (CityVehiclePhysics::EffectNode). An invisible node is neither animated nor drawn (ISceneNode::OnAnimate
// and OnRegisterSceneNode test isVisible): none. Otherwise its timeline: restarted at each new jumpTo (`jumps`, the
// count the renderer saw), advanced by the scene's OnAnimate after GS3DStuff::update at the setScale scale
// (CTimelineController::update, held at the ends of the one-shot), returned clip-relative (`timelineMs` keeps it).
std::optional<float> cityVehiclePoolNodeTime(const CityVehiclePhysics::EffectNode& words, uint32_t& jumps,
                                             float& timelineMs, float ms);
// OG-511: the node's material type as drawn: Vehicle::grabSceneNode's SetMaterialType (25 the smoke, 13 the fire) or the
// fade's (25, GS3DStuff::SetMaterialType's recursion). No other type is ever written (std::logic_error).
CityMaterialMode cityVehiclePoolNodeMode(int32_t type);
std::vector<CitySpawnMesh> appendCitySpawnMeshes(CityDrawData& draw, const CityAssets& city,
                                                const CitySpawnPool& pool, FileSystemBase& assets,
                                                CityAnimationLibraries& libraries); // OG-389: the load's owner
// OG-537: `count` more meshes of the pool's `metatype` actor (the police car crew's FatCop: GameObjectManager::
// spawnNPCInVehicle 0x316331's NPC, which no SpawnPoint pool slot holds), appended to `meshes` (the crew slots after the
// pool's). Throws when no pool slot has the metatype.
void appendCitySpawnMeshCopies(CityDrawData& draw, const CityAssets& city, const CitySpawnPool& pool,
                               std::vector<CitySpawnMesh>& meshes, uint8_t metatype, size_t count);
// OG-686: the clips a car's driver plays when the player pulls him out (Vehicle::getSeatedAnimation 0x308f1d,
// getLeftThrownAnimation 0x308f4d, getLeftEjectAnimation 0x308fa5), by their anim_ingame index.
inline constexpr CityMeleeClipName cityDriverClipNames[] = {{7, "car_eject_low_left"}, {24, "car_seated_idle_hi"},
    {25, "car_seated_idle_low"}, {30, "car_thrown_out_hi_left"}, {32, "car_thrown_out_low_left"},
    // OG-595: the NPC who pulls a driver out: Character::openVehicleDoor 0x2f4fed's 22 / 23 and Vehicle::
    // getLeftThrowAnimation 0x308f7d's 26 / 28.
    {22, "car_open_door_left"}, {23, "car_open_door_right"}, {26, "car_throw_driver_out_hi_left"},
    {28, "car_throw_driver_out_low_left"},
    // The way to the door: Character::getSpecificAnimation 0x2f1a31's run (188), walk (202) and the Stop at the arrival (212)
    // for every context and weapon.
    {40, "civil_man_walk"}, {41, "civil_man_walk_to_idle"}, {48, "civil_woman_walk"}, {49, "civil_woman_walk_to_idle"},
    {166, "move_idle_armed2handed"}, {189, "move_run_armed2handed"}, {202, "move_walk"}, {203, "move_walk_armed2handed"},
    {204, "move_walk_armed2handed_to_idle_armed2handed"}, {212, "move_walk_to_idle"}};
// OG-595: the same clips for the opening's Characters (the fight NPCs, the payphone attacker, and the Player: thrown out).
void addCityPullOutClips(CityOpening& opening, CityAnimationLibraries& libraries);
// The anim_ingame clip `id`, checked to be `name`, bound to `model`: Character::setAnimation's ids are indexes there.
CityAnimationClip cityCharacterClip(const CityAnimationLibrary& library, const CityScene& model, int32_t id,
                                    const char* name);
// OG-686: `count` meshes of the NPC metatype `metatype`, which no SpawnPoint pool slot holds (the ambulance's driver 104),
// appended to `meshes` with the driver clips.
void appendCityDriverMeshes(CityDrawData& draw, const CityAssets& city, std::vector<CitySpawnMesh>& meshes,
                            uint8_t metatype, size_t count, FileSystemBase& assets, CityAnimationLibraries& libraries);
void poseCitySpawnMesh(const CitySpawnMesh& mesh, const std::array<float, 3>& position,
                       const std::array<float, 3>& rotation, double elapsedMs, CityVertex* target, bool walking = false,
                       std::pair<const CityAnimationClip*, double> clip = {}, // OG-489: cityPedestrianClip's clip
                       const CitySpawnCarScene* car = nullptr);              // OG-511: a car's Vehicle scene
// A SpawnPoint object's pose at its spawn (SpawnPoint::spawn 0x3067d5: SetRotation, SetPosition, the ground's height):
// none without ground within 300 cm of the point. OG-659: the record's authored yaw as the pose yaw.
std::optional<CityPlayerPose> citySpawnPointPose(const CitySpawnPoint& point, const CityTerrain& terrain);
// OG-490: the spawn object's scene root (LevelObject +0x10) as poseCitySpawnMesh places it: SetPosition, the spawn
// rotation (pose angles: authoredPoseRotation) with the pose's yaw, and the metatype scale; the matrix a child of that root (a Character's blood puddle)
// multiplies its relative transformation by.
std::array<float, 16> citySpawnRootMatrix(const CitySpawnMesh& mesh, const std::array<float, 3>& position,
                                          const std::array<float, 3>& rotation); // a RetailSceneMatrix
bool citySurfaceVisible(const CitySurface& surface, const CityOpening& opening, const CityPlayback& playback,
                        std::optional<double> payphoneMs = {}, std::optional<double> missionMs = {},
                        const CityMissionCinematic* missionScene = nullptr);
bool citySurfaceCullBackfaces(const CitySurface& surface, const CityPlayback& playback);

// OG-138: the original static city renderer as the production draw source.
// GS3DStuff::load step 4 compiles every collected city mesh node into one
// CBatchGridSceneNode (retail_batch_grid, BATCH_GRID.md) and each frame
// GS3DStuff::updateVisibility (retail_visibility, VISIBILITY.md) and the grid's
// OnRegisterSceneNode select what is drawn. The constructor builds both once at load
// and appends, per compiled batch, its vertices (expanded from the quantized batch
// layout: world-space float position, int16 texcoords * texScale + texBias, literal
// color0, the never-written normal slot ignored) and one CitySurface carrying the
// batch SMaterial. Indices are per frame: each registration's draws index the batch
// vertices with u16 values relative to `firstVertex`.
struct RetailBatchCityStream;
struct RetailBatchFrame;
struct RetailVisibilityCamera;
struct RetailVisibilityFrame;
struct RetailVisibilityWorld;
class RetailBatchGrid;
class RetailCityScene;
class RetailVisibilityHost;
class RetailVisibilityOctTree;
class CityStaticBatches {
public:
    // The City path: windowWidth is sWindowWidth at load step 4 (the surface width; drawAll sorts
    // above 800). It builds its own step-3 / step-4 city on a RetailCityScene it owns (OG-378: loadPart per
    // part, buildWorld, retailBatchCityStream, compileBatch's detachCompiled, RetailBatchGrid,
    // OctTreeAABB(city, 20)), the step-6 visibility arrays and a scene host (CityVisibilityHost) for update().
    // The switch-off CityRender has no RetailWorldSession, so that scene is the one owner of the city's
    // scene-node state on this path (cityScene()).
    CityStaticBatches(const CityAssets& city, CityDrawData& draw, int32_t windowWidth);
    // OG-286: fed from the world session (RetailWorldSession::city(), visibilityWorld(), batchStream(),
    // batchGrid() and octTree(): GS3DStuff::load step 4's objects). The grid is borrowed: its
    // CBatchGridSceneNode::OnRegisterSceneNode records persist in the session's object, the world's
    // one compiled grid node. It builds no visibility pass of its own: GS3DStuff::update runs
    // GS3DStuff::updateVisibility 0x2dd7e1 (RetailWorldSession::updateVisibility over the K23 host)
    // and the frame is drawn with draw(). `world`, `stream` and `tree` must be the ones `grid` was
    // compiled with; all of them must outlive this object.
    CityStaticBatches(const CityAssets& city, const RetailVisibilityWorld& world, const RetailBatchCityStream& stream,
                      RetailBatchGrid& grid, const RetailVisibilityOctTree& tree, CityDrawData& draw);
    ~CityStaticBatches();
    CityStaticBatches(const CityStaticBatches&) = delete;
    CityStaticBatches& operator=(const CityStaticBatches&) = delete;

    struct Batch {
        size_t surface;          // draw.surfaces index of the batch material
        uint32_t firstVertex;    // draw.vertices index of batch vertex 0
        uint32_t indexRegion;    // u16 element offset of this batch's per-frame index range
        uint32_t indexCapacity;  // retained index count (upper bound of one frame's list)
        bool opaque;             // batch index < opaqueBatchCount()
    };
    const std::vector<Batch>& batches() const;
    size_t firstSurface() const;
    size_t endSurface() const;
    uint32_t indexCapacity() const;

    struct Summary {
        size_t streamDraws = 0, registeredNodes = 0, filteredNodes = 0, filteredDraws = 0, textures = 0;
        size_t batches = 0, opaqueBatches = 0, segments = 0, vertices = 0, droppedDraws = 0;
        size_t billboardRoots = 0, customBillboards = 0, octreeNodes = 0;
        size_t reflectionBatches = 0, missingSecondCoordinates = 0;
        size_t billboardMeshNodes = 0, billboardSurfaces = 0, billboardVertices = 0;
    };
    const Summary& summary() const;

    struct Frame {
        const RetailBatchFrame* batches = nullptr;          // grid.frame registrations, original order
        const RetailVisibilityFrame* visibility = nullptr;  // updateVisibility renderables, original order
        uint64_t drawListDigest = 0;                        // retailBatchFrameDigest(*batches)
        uint64_t renderableDigest = 0;
        // OG-383: the billboard pose (draw(): per registered billboard mesh node, its stored
        // AbsoluteTransformation, posed vertices and draws). drawListDigest covers none of them.
        uint64_t billboardDigest = 0;
        size_t animatedBillboards = 0;                      // CustomBillboardSceneNodes the scene's last walk showed
        // OG-144: billboard subtrees are not compiled (BATCH_GRID.md); the visibility pass
        // returns them as renderables and their mesh nodes register after the batch grid
        // node. One entry per registered mesh buffer, registration order; `transparent`
        // entries join the transparent list.
        struct BillboardDraw { size_t surface; bool transparent; };
        std::vector<BillboardDraw> billboardDraws;
        // Vertex ranges [first, first + count) rewritten this frame (camera-facing pose).
        std::vector<std::pair<uint32_t, uint32_t>> posedVertices;
    };
    // One original frame (City path only; throws for a session-fed instance):
    //  1. GS3DStuff::update's updateVisibility over this object's pass and CityVisibilityHost (camera frustum
    //     box, elapsedMs);
    //  2. Application::_Draw's CCustomSceneManager::update root walk over the city's billboard roots (OG-378):
    //     RetailCityScene::animateBillboardRoot of each, in BuildRootNodes order, with `tick` as the walk time,
    //     the scene manager root as their parent (cityStaticBatchesRootParent) and the CameraManager camera's
    //     stored +0x24 translation (cameraStoredPosition: the value the previous walk's camera OnAnimate
    //     stored, because the camera follows the billboard roots in the root's Children) with its live target;
    //  3. the camera's own OnAnimate: its stored +0x24 translation becomes `camera.position`;
    //  4. draw() over this object's scene.
    // `tick` stands for both os::Timer::TickCount and the walk's virtual time on the switch-off path (the
    // batchTick stand-in, SCENE_MANAGER.md; OG-290 retires it). The city node and light walks are not composed
    // here: nothing on this path reads their state. `vertices` is the CityDrawData vertex array the billboard
    // ranges live in (posed in place).
    const Frame& update(const RetailVisibilityCamera& camera, uint32_t tick, uint32_t elapsedMs,
                        CityVertex* vertices = nullptr);
    // OG-286 / OG-378: the drawAll half of the frame (GS3DStuff::draw). `visibility` is this frame's
    // GS3DStuff::updateVisibility result. `scene` is the owner of the city's scene-node state whose root walk
    // already ran CustomBillboardSceneNode::OnAnimate this frame (RetailWorldSession::cityScene() on the
    // session, cityScene() on the City path); draw() runs no OnAnimate of its own. Then the batch grid's
    // OnRegisterSceneNode / render with `tick`, then the registered billboard mesh nodes at the stored
    // AbsoluteTransformation `scene` holds for them (a node whose value the scene model cannot determine
    // throws). `scene` must be the one this object's world was exported from (its billboard roots are
    // checked). The returned frame's `visibility` points at `visibility`.
    const Frame& draw(const RetailVisibilityFrame& visibility, const RetailCityScene& scene,
                      const RetailVisibilityCamera& camera, uint32_t tick, CityVertex* vertices = nullptr);
    // The City path's live city scene (throws for a session-fed instance: the session's is
    // RetailWorldSession::cityScene()).
    const RetailCityScene& cityScene() const;
    // The CameraManager camera's stored +0x24 translation as the City path's last root walk left it (before
    // the first walk: addCameraSceneNode 0x218a45's (0,0,0)).
    const std::array<float, 3>& cameraStoredPosition() const;
    // The City path's scene host (throws for a session-fed instance).
    const RetailVisibilityHost& cityVisibilityHost() const;
    bool sessionFed() const;
    // OG-286b: the drawable billboard mesh node `node` (its graph identity) as build() appended it: the mesh, its
    // vertex range (mesh-local until posed) and its surfaces, one per mesh buffer in buffer order. nullopt for any
    // other node.
    struct BillboardMeshRange {
        const CityMesh* mesh = nullptr;
        uint32_t firstVertex = 0;
        size_t firstSurface = 0, surfaceCount = 0;
    };
    std::optional<BillboardMeshRange> billboardMesh(uint32_t node) const;

private:
    struct State;
    std::unique_ptr<State> state;
    // The batch vertices / surfaces, the billboard records and the summary (both constructors).
    void build(const CityAssets& city, const RetailVisibilityWorld& world, const RetailBatchCityStream& stream,
               const RetailVisibilityOctTree& tree, CityDrawData& draw);
};
// OG-286b: the CitySurface of an SMaterial word image (RetailBatchMaterial, retail_batch_grid.h): the material type as
// the city material mode (an unsupported one throws), the layer-0 / layer-1 textures by name (`textureName` of the
// identity; a layer-2 / layer-3 texture throws), their texture matrices as texture transforms (a matrix beyond the
// 2D rows CityTextureTransform holds throws), the alpha-reference cutoff and the colour / flag words as its
// RetailMaterialState. The vertex streams, ranges and scene node are the caller's. CityStaticBatches' compiled batches
// and the switch-on frame's mesh draws build their surfaces through it.
struct RetailBatchMaterial;
CitySurface cityBatchMaterialSurface(const RetailBatchMaterial& material,
                                     const std::function<std::string(uint32_t)>& textureName);
// OG-286b: a billboard mesh's vertices at a stored AbsoluteTransformation (CColladaMeshSceneNode::render's
// setTransform(ETS_WORLD, +0x24)): positions, normals and reflection normals written to `vertices` (the range
// CityStaticBatches::billboardMesh names). Both frames pose their billboard mesh draws through it.
void poseCityBillboardMesh(const CityMesh& mesh, const std::array<float, 16>& absolute, CityVertex* vertices);
void poseCityVehicleObjective(const CityOpening& opening, const CityVehiclePose* vehicle,
                              const std::vector<CityCheckpointMesh>& meshes, double elapsedMs,
                              CityVertex* vertices);
void poseCityCheckpoint(const CityCheckpoint& checkpoint, const std::vector<CityCheckpointMesh>& meshes,
                        double elapsedMs, CityVertex* vertices, const std::array<float, 3>* position = nullptr);
void poseCityActors(const CityOpening& opening, const std::vector<CitySkinRange>& skins,
                    double elapsedMs, CityVertex* vertices);
void poseCityActors(const CityOpening& opening, const std::vector<CitySkinRange>& skins,
                    const CityPlayback& playback, CityVertex* vertices, std::optional<double> payphoneMs = {},
                    std::optional<double> missionMs = {}, const CityMissionCinematic* missionScene = nullptr,
                    const CityTerrain* terrain = nullptr, std::vector<CityArmedHand>* armedHands = nullptr,
                    const CityCinematicSkips* missionSkips = nullptr, const CityCinematicSkips* payphoneSkips = nullptr);
// OG-556: `missionSkips` / `payphoneSkips` are the mission scene's and the payphone cinematic's CityCinematicSkips: a
// skipped walk's actor stands on moveObject's target with its rotation (cityCinematicWalkSkipped) and plays no walk clip.
// OG-179: the reads PlayerTest::teleportTo makes of a MoveTo(Player) target Transformation
// (RetailPlayerTeleportTarget): its rotation and position fields and its authored GetMatID /
// GetTriID. Throws for a placement that is not a teleport.
RetailPlayerTeleportTarget cityTeleportTarget(const CityCinematicPlacement& target);
// OG-468: PlayerTest::Respawn's choice among the metatype-125 objects of GameObjectManager list 2 (0x304ac4..0x304b7a,
// loadCityRespawnTargets): first to last, the squared distance (dx * dx + dy * dy) + dz * dz from the player's
// GetPosition in floats; the first object is taken, a later one only when strictly nearer (__aeabi_fcmplt, so a NaN
// never replaces). Returns its index, or nothing for an empty list (no teleportTo call).
std::optional<size_t> cityNearestRespawnTarget(const std::vector<CityCinematicPlacement>& targets,
                                               const std::array<float, 3>& position);
const CityCinematicPlacement* cityPayphonePlacement(const CityPayphoneRoute& route,
                                                  std::string_view actor, double elapsedMs);
const CityMissionCinematic::Motion* cityCinematicMotion(const CityMissionCinematic& scene,
                                                       std::string_view actor, double elapsedMs);
std::optional<std::array<float, 3>> cityTailingActorPosition(const CityMissionCinematic& scene,
    std::string_view actor, const CityTerrain& terrain, double elapsedMs);
// OG-556: `skips` is the scene run's CityCinematicSkips (nullptr: none). A CarDriveTo (52) read while skipped is
// ScriptManager::moveObject 0x33f0f9 (0x33ab0a -> 0x33ba96): the car takes the target's GetRotation / GetPosition at the
// drive's time (SetRotation / SetPosition, no driveToLocation) and stays there.
std::optional<CityVehiclePose> cityStagedVehiclePose(const CityMissionCinematic& scene,
    std::string_view actor, const CityTerrain& terrain, double elapsedMs, const CityCinematicSkips* skips = nullptr);
std::optional<CityVehiclePose> cityCinematicVehiclePose(const CityMissionCinematic& scene,
    std::string_view actor, const CityVehiclePose& initial, const CityTerrain& terrain, double elapsedMs,
    const CityCinematicSkips* skips = nullptr);
std::array<float, 3> cityCinematicTravelPosition(const CityCinematicWalk& travel, double elapsedMs);
// OG-556: whether `travel` is an ActorWalkTo / ActorRunTo (25 / 26) its scene read while blocking commands were skipped
// (`skips`, nullptr: none): Script::executeCommand then calls ScriptManager::moveObject(actor, target) (0x33ba06 /
// 0x33bac0) instead of setTurnDirection + walkToLocation / runToLocation: an NPC takes the target's GetRotation and
// GetPosition (SetRotation vt+0x48, SetPosition vt+0x40), the Player PlayerTest::teleportTo 0x304895, both then
// PhysicAttributes::Init(GetMatID, GetTriID). The actor never walks: it stands on the target from the walk's time.
// ActorWalkPath / ActorRunPath (34 / 35, followsPath) test nothing and still walk.
bool cityCinematicWalkSkipped(const CityCinematicWalk& travel, const CityCinematicSkips* skips);
// OG-556: the walk's position at `elapsedMs` (cityCinematicTravelPosition), or moveObject's target position from the
// skipped walk's time on.
std::array<float, 3> cityCinematicTravelPosition(const CityCinematicWalk& travel, double elapsedMs,
                                                 const CityCinematicSkips* skips);
// OG-556: the one place where a scene's actor placement takes its motion (cityCinematicMotion) at `elapsedMs`: the
// walk's position, or for a skipped walk (cityCinematicWalkSkipped) moveObject's target position and rotation. Returns
// false (the placement unchanged) when the actor has no motion then.
bool cityApplyCinematicMotion(CityCinematicPlacement& placement, const CityMissionCinematic& scene, double elapsedMs,
                              const CityCinematicSkips* skips);
// OG-556: moveObject's target of a skipped Player walk as PlayerTest::teleportTo reads it (cityTeleportTarget): a
// MoveTo(Player)-style teleport placement at the walk's time. A walk whose target is not a Transformation (an actor
// target) has no production GetMatID / GetTriID and throws.
CityCinematicPlacement citySkippedWalkTeleport(const CityCinematicWalk& travel);
// OG-148: the production camera is the original CameraManager (retail_camera, CAMERA.md
// "Production integration"). One CityCameraWorld belongs to each loaded world. The cameras
// keep RetailCameraObject handles: `player` is the PlayerTest Character (CityPlayback::player,
// or the opening placement before it spawns), `vehicle` the player car (CityPlayback::vehicle)
// and lockTargetBase + i the i-th name in `lockTargets` (CityPlayback::locoOpponents).
struct CityCameraWorld {
    static constexpr RetailCameraObject player = 0;
    static constexpr RetailCameraObject vehicle = 1;
    static constexpr RetailCameraObject payphonePursuer = 2;
    static constexpr RetailCameraObject lockTargetBase = 3;
    CityCameraWorld();
    ~CityCameraWorld();
    CityCameraWorld(CityCameraWorld&&) noexcept;
    CityCameraWorld& operator=(CityCameraWorld&&) noexcept;

    RetailCameraManager manager;
    // lrand48 for CameraManager::update's shake (0x33283c / 0x332842 / 0x332848). OG-345: borrowed,
    // the application's one lrand48 stream (vulkan.cpp gameRandom48, seeded at Application::Init);
    // NULL until bound, and a shaken frame without it throws.
    RetailRandom48* random = nullptr;
    std::vector<std::string> lockTargets;
    // The player target PlayerTest::_SetTarget last reported (CityCameraTrackTarget).
    RetailCameraObject reportedTarget = retailCameraNull;
    // SoundManager::setListenerPos arguments of the last update (no production 3D listener).
    std::array<float, 3> listenerPosition{}, listenerLookAt{}, listenerUp{0, 0, 1};
    uint32_t vehicleCameraEnters = 0;  // Vehicle::onCameraEnter calls (radio start, see CAMERA.md)
    // OG-504: FPSCamera::updateTouchInputs 0x334389's inputs (the sniper's aim and pinch zoom): MenuManager::
    // consumedCursors and TouchScreenBase::getTouchIDList / getTouchPoint, in device-screen (569x320) points.
    std::function<bool()> menuConsumedCursors;
    std::function<std::vector<RetailCameraTouchPoint>()> touchPoints;
    uint32_t updates = 0;              // CameraManager::update calls since load
};

// The production state the RetailCameraHost answers read.
struct CityCameraScene {
    const CityOpening& opening;
    const CityTerrain& terrain;
    CityPlayback& playback;
    bool payphoneTargetLocked = false;  // CityRender::payphoneTargetLocked (payphone pursuer lock)
};

// GS3DStuff::load: step 5 setFarValue(9000), step 11 enterMode(0, player, 0, 0) and step 13
// setTouchScreenInputs(!isInCinematic). Every enterMode precedes the first update.
void cityCameraLoad(CityCameraWorld& world, const CityCameraScene& scene, bool inCinematic);
void cityCameraEnterMode(CityCameraWorld& world, const CityCameraScene& scene, int32_t mode,
                         RetailCameraObject target, float seconds, int32_t flags);
void cityCameraGoToSide(CityCameraWorld& world, const CityCameraScene& scene, bool left);
// CameraManager::goBehind 0x332201 (PlayerTest::initDriving 0x301911 passes +368, the car the
// player walks to): the FollowCamera moves behind its owner, facing `object`.
void cityCameraGoBehind(CityCameraWorld& world, const CityCameraScene& scene, RetailCameraObject object);
// Script CamSet 0x33b5c0: setSceneCamera(SceneCamera::Load), enterMode(3, 0, skip ? 0 : ms / 1000),
// setTouchScreenInputs(false).
void cityCameraSceneShot(CityCameraWorld& world, const CityCameraScene& scene, const CityCamera& shot,
                         int32_t transitionMs, bool skipped = false);
// Script CamDefault 0x33b552: setSceneCamera(0); enterMode(2, car, 0.1) for an enabled player car,
// else enterMode(0, player, ms / 1000); setTouchScreenInputs(true).
void cityCameraDefault(CityCameraWorld& world, const CityCameraScene& scene, int32_t transitionMs);
// PlayerTest::_SetTarget's camera calls for the production lock targets: a new target with
// changeCamera enters mode 1 (0.3 s); a cleared one returns to mode 0 (0.3 s) when the camera is
// in mode 1 or `flags240 & 0xfe` is clear.
void cityCameraTrackTarget(CityCameraWorld& world, const CityCameraScene& scene, uint32_t flags240);
// CameraManager::update(elapsed ms) with the poses after this frame's player/vehicle/script updates.
void cityCameraUpdate(CityCameraWorld& world, const CityCameraScene& scene, double elapsedMs);
// CameraManager::processTouch for the frame's camera drag (480x320 units), id 0. `point` is
// getTouchPoint(id) (480x320), which processTouch stores at +0x9c; none leaves it unchanged.
void cityCameraTouch(CityCameraWorld& world, std::array<float, 2> drag, uint32_t realTimeMs,
                     bool menuConsumedCursors, bool inCinematic,
                     std::optional<std::array<int16_t, 2>> point = std::nullopt);
// processTouchRelease and the original's double-tap action. A `tap` result is followed by
// cityCameraTap (the caller runs it: it needs the payphone lock state).
RetailCameraReleaseAction cityCameraRelease(CityCameraWorld& world, const CityCameraScene& scene,
                                            uint32_t realTimeMs, bool menuConsumedCursors, bool inCinematic,
                                            uint32_t flags240);
void cityCameraDoubleTap(CityCameraWorld& world, const CityCameraScene& scene, uint32_t flags240);
// OG-449: CameraManager::processTouchRelease 0x333095's tap action (0x333152..0x33319a). tappedTarget 0x332f95
// builds the ray from the stored touch point (+0x9c, 480x320: the device viewport) through the camera frustum
// (retailVisibilityRayFromScreen over playback.viewFrustum) and takes CityPlayback::tappedTarget's hit. Then, on
// foot (mode != 2) and only while the camera target (+0xc) is the player: a hit equal to PlayerTest::_GetTarget
// is let go (_SetTarget(0, true), as the double tap does); another hit becomes the target (_SetTarget(hit, true):
// locoLockTarget, or the payphone attacker, which the caller locks; cityCameraTrackTarget enters mode 1); a miss
// lets an existing target go. In a car (mode 2) the original's Lock::setTarget(hit) has no production Lock: none.
enum class CityCameraTapAction { none, locked, released };
struct CityCameraTap {
    CityCameraTapAction action = CityCameraTapAction::none;
    std::optional<std::string> target;  // the locked Character (`locked`)
};
CityCameraTap cityCameraTap(CityCameraWorld& world, const CityCameraScene& scene, uint32_t flags240,
                            const CityCinematicPlacement* payphoneLock);

// OG-454: the default Play path's camera finger: CHudManager::update 0x324399's default receiver (CameraManager) over
// the Windows camera inputs. Every touch (left button, right button, right stick) carries one shared sequence number.
// CHudManager passes the touch no HUD element claimed to processTouch (0x3245fc) in each frame it is active, and
// calls processTouchRelease (0x3245f6) in the first frame with none while CameraManager +0x99 (used) is set.
// Closed frames: a frame in which the camera took no touch (a caption, a menu, a cinematic, a failure screen) drops
// every touch begun before it: a pushed GameState's frames never run GSGameplay's CHudManager, and GS3DStuff::resume
// 0x2dc361 / wakeup 0x2dc32d (and GSBlockingTutorial::ctor 0x2e0cf5) clear the touch screen (TouchScreenBase::clear
// 0x34c399), after which the held touch's moves and its end reach nothing (touchMoved 0x34c78d returns for an
// inactive slot, getTouchIDList 0x34cbc1 lists only active ones). A cinematic frame clears as well:
// ScriptManager::update calls checkScreenPress 0x33f4c9 (at 0x33f8fa, unless a touch began on the skip button), which
// ends in clear.
struct CityCameraFinger {
    uint32_t frameSequence = 0;   // the last touch begun when this frame started
    uint32_t closedSequence = 0;  // touches up to this one began before a closed frame
    bool open = false;            // this frame's camera took touches
    bool dragHeld = false;        // a right-button / stick drag fed processTouch and is not released yet
    uint32_t held = 0;            // the left touch fed processTouch per frame and not released yet (0: none)
};
struct CityCameraFingerTap {
    uint32_t releaseMs = 0;
    uint32_t sequence = 0;
};
struct CityCameraFingerHold {
    uint32_t sequence = 0;
    std::array<int16_t, 2> point{};          // device-screen units (OG-508)
    std::array<int32_t, 2> displacement{};   // since the last frame
};
struct CityCameraFingerRelease {
    uint32_t touchMs = 0, releaseMs = 0;
    std::array<int16_t, 2> point{};
    std::array<int32_t, 2> net{};  // the release point - the first point
    uint32_t sequence = 0;
};
struct CityCameraFingerInput {
    uint32_t nowMs = 0;
    std::array<float, 2> drag{};    // the right button's / stick's displacement this frame (device-screen units)
    uint32_t dragSequence = 0;
    std::vector<CityCameraFingerTap> taps;          // right-button taps
    std::optional<CityCameraFingerHold> hold;       // the left touch, down at this frame
    std::vector<CityCameraFingerRelease> releases;  // left touches released since the last frame
};
// At the start of every CityRender gameplay frame (before any early return): a frame that left `open` false closes.
void cityCameraFingerFrameStart(CityCameraFinger& finger, uint32_t touchSequence);
// The frame's camera touches, in the walking frame's camera block. `blocked`: a GSBlockingTutorial caption holds the
// frame. A left tap runs cityCameraTap (`payphoneTargetLocked` follows its lock); a double tap on foot clears it.
void cityCameraFingerFrame(CityCameraWorld& world, CityCameraFinger& finger, const CityCameraFingerInput& input,
                           const CityOpening& opening, const CityTerrain& terrain, CityPlayback& playback,
                           bool& payphoneTargetLocked, const CityCinematicPlacement* payphoneLock, bool inCinematic,
                           bool blocked, uint32_t flags240);
// PlayerTest::move's horizontal basis: player - CameraManager::getPosition(), or target - player
// while the player has a target. Zero when degenerate.
std::array<float, 3> cityCameraMoveForward(const CityCameraWorld& world, const CityCameraScene& scene);
// Root height (Character +0x9c analog): the Bip01 world height above the placement in the
// player's gameplay clip (run while walking, a punch, otherwise the idle loop).
float cityPlayerRootHeight(const CityOpening& opening, const CityPlayback& playback);

// A decoded cinematic's CamSet/CamDefault sequence (city_assets CityCameraMove/followCameraMs).
// `advance` replays every command whose time the scene clock passed since the last call, in
// time order (CamSet before CamDefault at the same time), as the Script VM would have.
struct CityCameraTimeline {
    const void* source = nullptr;
    size_t next = 0;
    bool followed = false;
    void advance(CityCameraWorld& world, const CityCameraScene& scene, const void* timeline,
                 const std::vector<CityCameraMove>& moves, std::optional<uint32_t> followMs,
                 uint32_t followTransitionMs, double nowMs, const CityCinematicSkips* skips = nullptr);
    // OG-556: `skips` (the scene run's CityCinematicSkips): a CamSet read while blocking commands were skipped enters
    // mode 3 with transition 0 (Script::executeCommand 0x33b5e8..0x33b600); CamDefault (13) has no skip branch.
    // Marks the CamSets before `fromMs` as already executed by another script runner.
    void prime(const void* timeline, const std::vector<CityCameraMove>& moves, double fromMs);
};

// The Vulkan view-projection of the camera node: eye node.position, target node.target, up
// node.up (with OnRegisterSceneNode's +0.5 X adjustment), node.fov/near/far.
CityCameraMatrix cityCameraMatrix(const RetailCameraNode& node, float aspect, CityBounds* spawnQuery = nullptr);
void poseCityVehicle(const CityActor& actor, const CityVehiclePose& vehicle,
                     const std::vector<CityVertex>& source, const std::vector<CityWheelRange>& wheels,
                     const std::vector<CityVehicleMorphRange>& morphs, CityVertex* target,
                     const std::vector<float>& wheelOffsets = {}, const std::vector<CityNodePlacement>& nodes = {});
std::vector<float> cityVehicleWheelOffsets(const CityActor& actor, const CityVehiclePose& vehicle,
                                          const std::vector<CityWheelRange>& wheels, const CityTerrain& terrain);
// Vehicle::GetSpeed 0x307ba5: +976 (|velocity|, m/s) / 1000 * 3600 (km/h). The production car's
// speed is cm/s along its heading.
float cityVehicleGetSpeed(const CityVehiclePose& vehicle);
// OG-608: the CityPlayerPose yaw (degrees) of a Character scene rotation (X, Y, Z, W): its GetFront as the pose's front
// (sin yaw, -cos yaw), the convention PlayerTest::orientTowards' pose rotation uses.
float cityPlayerSceneYaw(const std::array<float, 4>& rotation);
// OG-269: the production owner of a PlayerTest car callee on a Vehicle (vulkan.cpp CityPlayerCarHost): the
// one CityPlayback car, the opening vehicle actor. Without it, or for any other name, the callee has no
// production owner: throws RetailScriptError "unbound host: <callee> (<vehicle> is not the production car)".
CityVehiclePose& cityPlaybackCar(CityPlayback& playback, const CityOpening& opening, const std::string& vehicle,
                                 const char* callee);
// OG-175: the genuine Vehicle (RetailVehicle) behind a script vehicle name in the CityRender path, the object
// RetailTravelHooks::driveWellVehicle adapts (MissionConditionDriveWell 0x337151 and opcode 86 DriveBad read and
// store its +511). Both scripts target PlayerTest::getVehicle, which is the CityPlayback car (the opening vehicle
// actor); its Vehicle is CityVehiclePose::physics, which CityPlayback::drive creates at the car's first frame.
// Null for any other name, and while that car has no Vehicle.
RetailVehicle* cityScriptRetailVehicle(CityPlayback& playback, const CityOpening& opening, std::string_view vehicle);
// OG-472: the observer `terrain`'s vehicle world calls with each Vehicle (CityPlayback car, traffic, Cooper) just
// before the port destroys it (CityVehicleWorld::setVehicleReleased); kept for a vehicle world created later. No
// heightmap: no vehicle world and no Vehicle yet, nothing is bound.
void cityBindVehicleReleased(const CityTerrain& terrain, std::function<void(RetailVehicle&)> released);
// OG-509: CColladaDatabase::constructAnimator for Vehicle::loadExplosion 0x309045 of the cars of the terrain's vehicle
// world created from now on (CityVehicleWorld::setExplosionAnimators; the renderer's one animator database).
void cityBindExplosionAnimators(const CityTerrain& terrain, RetailColladaAnimatorDatabase* database);
void updateCityVehicleSuspension(const CityActor& actor, CityVehiclePose& vehicle,
                                  const std::vector<CityWheelRange>& wheels, const CityTerrain& terrain,
                                  double deltaMs);
float cityOpeningBrightness(const CityOpening& opening, double elapsedMs);
float cityTrackBrightness(const std::vector<CityFade>& fades, double elapsedMs);
float retailMissionRevealBrightness(double elapsedMs);
std::optional<CityParticleFrame> cityVehicleSmokeFrame(const CityActor& actor, const CityVehiclePose& vehicle);
std::optional<std::array<CityParticleFrame, 2>> cityVehicleLightFrames(const CityActor& actor,
    const CityVehiclePose& vehicle, const std::vector<CityWheelRange>& wheels = {},
    const std::vector<float>& wheelOffsets = {});
void poseCityVehicleLight(const CityVehicleLightMesh& mesh, const CityParticleFrame& frame,
                          float opacity, CityVertex* vertices);
CityParticleFrame cityParticleFrame(const CityScene& scene, size_t node, const CityAnimationClip& clip,
                                    double elapsedMs, const CityParticleFrame& parent);
// RetailParticleSystem::renderData (getRenderData 0x2aa7a1) over the ETS_VIEW matrix as six
// nonindexed vertices per particle; materialColor is the node SMaterial+0x54 word. Returns the
// vertex count written.
size_t poseCityParticles(const RetailParticleSystem& system, const std::array<float, 16>& view,
                         uint32_t materialColor, CityVertex* vertices);
