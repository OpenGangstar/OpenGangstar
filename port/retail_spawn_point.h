#pragma once
// Original SpawnPoint (SpawnPoint.cpp, 0x3063a1..0x3077e0), OG-117:
//   add 0x3063a1, resetSpawnTime 0x306421, SetRotation 0x306475,
//   GetOutterSpawnCenter 0x3064e1 / GetInnerSpawnCenter 0x306525,
//   releaseSpawnObject 0x306569, CreateAllSpawnInstances 0x3065e5,
//   getSpawnObject 0x306735, spawn() 0x3067d5, Load 0x306b11,
//   hasCloseNeighbors 0x306d2d, SpawnPoint(int) 0x306df1,
//   ClearAllSpawnInstances 0x307029, UpdateSpawnCenters 0x307101,
//   canSpawn 0x307451, Update 0x307781,
// and the irr::os::Randomizer stream it consumes (rand 0x1e07ed, reset 0x1e0841).
// The original statics (s_spawnPoints, s_spawnPool, s_spawnedCops,
// s_spawnMetatypes, s_metatypesCount, s_metatypesSpawnCst and the six spawn
// centers) are ONE RetailSpawnPointSystem owned by the world. See SPAWN_POINT.md.
#include "city_assets.h"
#include "retail_game_object_manager.h"
#include "retail_level_object.h"
#include "retail_scene.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

// irr::os::Randomizer: the Irrlicht Park-Miller stream (rand 0x1e07ed), NOT the
// libc lrand48 stream (RetailRandom48). SpawnPoint only calls Randomizer::rand.
// One instance belongs to the application context; every Randomizer consumer
// borrows it. The seed word is .data 0x4b4ddc = 0x0f0f0f0f, which is also the
// value reset 0x1e0841 stores.
class RetailIrrlichtRandomizer {
  public:
    static constexpr std::int32_t initialSeed = 0x0f0f0f0f;
    RetailIrrlichtRandomizer() = default;
    RetailIrrlichtRandomizer(const RetailIrrlichtRandomizer &) = delete;
    RetailIrrlichtRandomizer &operator=(const RetailIrrlichtRandomizer &) = delete;
    std::int32_t rand();                       // 0x1e07ed
    void reset() { seed = initialSeed; }       // 0x1e0841
    std::int32_t state() const { return seed; }

  private:
    std::int32_t seed = initialSeed;
};

// Original SpawnPoint::SpawnConstants (.data). Field names keep the recovered
// offsets; the comments state how SpawnPoint.cpp reads each one.
struct RetailSpawnConstants {
    std::int32_t type;       // +0  GOM type-count category and spawnType
    std::int32_t unknown4;   // +4  canSpawn: typeCounts[type] limit
    std::int32_t retryMin;   // +8  resetSpawnTime after a refused canSpawn / Load
    std::int32_t retryMax;   // +12
    std::int32_t respawnMin; // +16 resetSpawnTime after spawn()
    std::int32_t respawnMax; // +20
    std::int32_t unknown24;  // +24 canSpawn: inner-center distance^2 minimum (i2f)
    std::int32_t unknown28;  // +28 not read by SpawnPoint.cpp
    std::int32_t unknown32;  // +32 canSpawn: outer-center distance^2 maximum (i2f)
    std::int32_t unknown36;  // +36 not read by SpawnPoint.cpp
};
inline constexpr RetailSpawnConstants retailSpawnCarConstants{3, 3, 500, 1000, 2000, 4000, 6250000, 3039, 32397042, 3900};
inline constexpr RetailSpawnConstants retailSpawnCivilianConstants{5, 3, 1000, 2000, 5000, 8000, 4000000, 1000, 9000000, 1700};
inline constexpr RetailSpawnConstants retailSpawnPrisonerConstants{16, 5, 1000, 2000, 5000, 8000, 4000000, 1000, 9000000, 1700};
inline constexpr RetailSpawnConstants retailSpawnParkedCarConstants{11, 2, 500, 1000, 2000, 4000, 6250000, 1500, 10240000, 3000};

using RetailSpawnVector = std::array<float, 3>;

// s_innerCenterCiv .. s_outterCenterParkedCar (UpdateSpawnCenters output).
struct RetailSpawnCenters {
    RetailSpawnVector innerCivilian{}, outerCivilian{}, innerCar{}, outerCar{}, innerParkedCar{}, outerParkedCar{};
};

// The PlayerTest / Vehicle objects SpawnPoint reads through virtual calls.
// Each call is a fresh read of the genuine object, as the original does.
class RetailSpawnPointActor {
  public:
    virtual ~RetailSpawnPointActor() = default;
    virtual RetailSpawnVector getPosition() = 0; // vt+0x30 GetPosition (sret)
    virtual RetailSpawnVector getFront() = 0;    // vt+0x3c GetFront (sret)
    virtual float getSpeed() = 0;                // vt+0x58 GetSpeed
};

// Owners outside SpawnPoint.cpp, all required, no defaults. Production binds
// them to CameraManager, PlayerTest, WantedLevelManager, AIManager and the
// spawned object's genuine PhysicAttributes / Vehicle parts.
class RetailSpawnPointHost {
  public:
    virtual ~RetailSpawnPointHost() = default;
    // CameraManager::getInstance()->getCamera(): vt+0xb0 getPosition and
    // vt+0x11c getTarget (both returned by reference).
    virtual RetailSpawnVector cameraPosition() = 0;
    virtual RetailSpawnVector cameraTarget() = 0;
    // PlayerTest::GetPlayer() vt+0x1c getVehicle (NULL when on foot) and the
    // Player's SavePositionInterface (PlayerTest+4), which is used when NULL.
    virtual RetailSpawnPointActor *playerVehicle() = 0;
    virtual RetailSpawnPointActor &player() = 0;
    virtual std::int32_t playerWord428() = 0;  // PlayerTest+428, read by spawn()'s cop choice.
    virtual std::int32_t wantedCopLimit() = 0; // WantedLevelManager::getInstance()+8.
    // object+24 PhysicAttributes::Init(material, triangle, position) 0x3200f9 and
    // GetHeight(position, 0, false) 0x31ff49 on the spawned object.
    virtual void physicInit(RetailLevelObject &, std::uint16_t material, std::uint16_t triangle,
                            const RetailSpawnVector &position) = 0;
    virtual float physicHeight(RetailLevelObject &, const RetailSpawnVector &position) = 0;
    // Category-3 (Vehicle) object: its +672 scene node vt+0xac setRotation(quat)
    // and vt+0xb4 setPosition, Vehicle::setSpeed 0x30bccd and
    // AIManager::addAI(Vehicle*, 0) 0x340305.
    virtual void vehicleNodeRotation(RetailLevelObject &vehicle, const RetailSceneQuaternion &) = 0;
    virtual void vehicleNodePosition(RetailLevelObject &vehicle, const RetailSpawnVector &) = 0;
    virtual void vehicleSetSpeed(RetailLevelObject &vehicle) = 0;
    virtual void addVehicleAI(RetailLevelObject &vehicle) = 0;
    // Category-5 (NPC) object: AIManager::addAI(NPC*, 0) 0x340455.
    virtual void addNpcAI(RetailLevelObject &npc) = 0;
    // LevelObject vt+0x80 clean on a non-Character object (Vehicle::clean
    // 0x310dcd, LevelObject::clean 0x3168b1). Character objects use
    // RetailCharacter::clean directly.
    virtual void clean(RetailLevelObject &) = 0;
    // `delete[] object->name; object->name = NULL` (LevelObject+28).
    virtual void releaseName(RetailLevelObject &) = 0;
};

class RetailSpawnPointSystem;

// One SpawnPoint (40-byte original object). Never owned by the GOM.
class RetailSpawnPoint {
  public:
    explicit RetailSpawnPoint(RetailSpawnPointSystem &); // SpawnPoint(int) 0x306df1
    RetailSpawnPoint(const RetailSpawnPoint &) = delete;
    RetailSpawnPoint &operator=(const RetailSpawnPoint &) = delete;

    void load(const RetailSpawnPointRecord &); // Load 0x306b11 (ends in add(this))
    void update(std::int32_t elapsed);         // Update 0x307781
    bool canSpawn() const;                     // 0x307451
    bool hasCloseNeighbors() const;            // 0x306d2d
    void spawn();                              // spawn() 0x3067d5
    void setRotation(const RetailSpawnVector &degrees); // SetRotation 0x306475
    const RetailSpawnVector &innerSpawnCenter() const;  // 0x306525
    const RetailSpawnVector &outerSpawnCenter() const;  // 0x3064e1

    const RetailSpawnVector &position() const { return positionValue; }      // +4
    const RetailSceneQuaternion &rotation() const { return rotationValue; }  // +16
    std::uint16_t materialId() const { return material; }                   // +32
    std::uint16_t triangleId() const { return triangle; }                   // +34
    std::int16_t spawnTime() const { return timer; }                        // +36
    std::uint8_t spawnGroup() const { return group; }                       // +38

  private:
    void resetSpawnTime(std::int32_t minimum, std::int32_t maximum); // 0x306421
    RetailSpawnPointSystem &system;
    RetailSpawnVector positionValue{};
    RetailSceneQuaternion rotationValue{};
    std::uint16_t material = 0, triangle = 0;
    std::int16_t timer = 0;
    std::uint8_t group = 0;
};

// The SpawnPoint statics, bound to the canonical GOM and the shared Randomizer.
// Construction is the static initializer (centers zero, empty list, NULL tables).
class RetailSpawnPointSystem {
  public:
    static constexpr std::size_t poolSize = 256;
    RetailSpawnPointSystem(RetailGameObjectManager &, RetailSpawnPointHost &, RetailIrrlichtRandomizer &,
                           const CityNavigation &);
    RetailSpawnPointSystem(const RetailSpawnPointSystem &) = delete;
    RetailSpawnPointSystem &operator=(const RetailSpawnPointSystem &) = delete;
    ~RetailSpawnPointSystem();

    // RetailGameObjectFactory::createSpawnPoint: new SpawnPoint(9) then Load.
    // The system keeps the object (the original leaks it to its registry and
    // the octree spawn roots); nothing is returned to the GOM.
    RetailSpawnPoint &create(const RetailSpawnPointRecord &);

    void createAllSpawnInstances();                       // 0x3065e5
    void clearAllSpawnInstances();                        // 0x307029
    void updateSpawnCenters();                            // 0x307101
    RetailLevelObject *getSpawnObject(std::int32_t metatype); // 0x306735
    void releaseSpawnObject(RetailLevelObject &);         // 0x306569

    // Every SpawnPoint ever loaded, in add(this) order. Index i is the spawn
    // root id that OctTreeAABB::BuildSpawnPointNodes (RetailVisibility) gives
    // the i-th s_spawnPoints entry; RetailVisibilityHost::updateSpawnPoint(i,
    // elapsed) is `point(i).update(elapsed)`.
    std::size_t pointCount() const { return points.size(); }
    RetailSpawnPoint &point(std::size_t index) { return *points.at(index); }
    // s_spawnPoints: emptied by CreateAllSpawnInstances (the points survive).
    const std::vector<RetailSpawnPoint *> &spawnPointList() const { return list; }

    const RetailSpawnCenters &centers() const { return center; }
    const std::array<RetailLevelObject *, poolSize> &spawnPool() const { return pool; }
    std::uint8_t spawnedCops() const { return cops; }
    bool tablesAllocated() const { return allocated; }
    std::uint8_t metatypesCount(std::uint8_t group) const;
    const std::vector<std::uint8_t> &spawnMetatypes(std::uint8_t group) const;
    const RetailSpawnConstants *spawnConstants(std::uint8_t group) const;

  private:
    friend class RetailSpawnPoint;
    const RetailSpawnConstants &constants(std::uint8_t group) const;
    RetailGameObjectManager &gom;
    RetailSpawnPointHost &host;
    RetailIrrlichtRandomizer &random;
    const CityNavigation &navigation; // PhysicAttributes::s_neighborsWrongWay
    std::vector<std::unique_ptr<RetailSpawnPoint>> points;
    std::vector<RetailSpawnPoint *> list;
    RetailSpawnCenters center;
    std::array<RetailLevelObject *, poolSize> pool{};
    std::uint8_t cops = 0;
    // s_metatypesCount / s_spawnMetatypes / s_metatypesSpawnCst (NULL until the
    // first Load; ClearAllSpawnInstances frees them again).
    bool allocated = false;
    std::array<std::uint8_t, 256> counts{};
    std::array<std::vector<std::uint8_t>, 256> metatypes{};
    std::array<const RetailSpawnConstants *, 256> spawnConstant{};
};
