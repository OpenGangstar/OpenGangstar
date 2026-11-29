#pragma once

#include "retail_level_object.h"
#include "retail_physics.h"
#include "retail_skin_bounds.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

class RetailActorSceneNode;
class RetailVehicle;

using RetailVehiclePoint = std::array<float, 3>;

// Literal original Irrlicht helpers the vehicle core uses (shared with tests):
// quaternion::toEulerDegree0x24f841, operator*(quaternion)0x24eb35 and
// operator*(vector3d)0x251d99.
RetailVehiclePoint retailVehicleToEulerDegree(const RetailSceneQuaternion &);
RetailSceneQuaternion retailVehicleMultiply(const RetailSceneQuaternion &q, const RetailSceneQuaternion &o);
RetailVehiclePoint retailVehicleRotate(const RetailSceneQuaternion &, const RetailVehiclePoint &);

// Original controller-written Vehicle fields that UpdatePhysic0x30d6c9 reads.
// The caller feeds them explicitly before UpdatePhysic, the way the original
// Vehicle::accelerate/brake/turn setters and Vehicle::Update0x313b01 write
// them before GS3DStuff's physics pass. Deriving driveForce/coasting/speed from
// accelerate/brake amounts and the gear profile is Update's job (OG-109); this
// structure does not compute or default them.
struct RetailVehicleControls {
    float driveForce = 0;     // +392: Update's throttle (positive) / brake or reverse (negative) force.
    bool coasting = false;    // +389: Update sets it when neither throttle nor brake is held.
    float speed = 0;          // +976: Update's |velocity| in m/s.
    float aiSpeed = 0;        // +776: setSpeed's AI cruise target (flags 0x800 drive limit).
    bool turnLeft = true;     // +336: turn(left, amount).
    float turnAmount = 0;     // +340: turn amount (0..1).
    // flags344 bits owned by the controller: 1 accelerating, 2 braking/handbrake,
    // 4 turning, 8 reverse brake, 0x20 stopped, 0x800 simple AI drive,
    // 0x10000000 race-chase speed limit. Other flags344 bits are preserved.
    std::uint32_t flags = 0;
    bool stopDrag = false;    // unknown511 bit0: stop-drag (collision/Update owned).
    std::int32_t direction = 0; // +132: Update's getVelDirec (1 forward, 2 lateral, 3 reverse).
    static constexpr std::uint32_t flagMask = 0x1u | 0x2u | 0x4u | 0x8u | 0x20u | 0x800u | 0x10000000u;
};

// Original Vehicle::step0x30c035 outputs read by UpdatePhysic (OG-109 owns step):
// current/previous body velocity (+116/+104) and the yaw degrees (+144).
struct RetailVehicleMotion {
    RetailVehiclePoint velocity{};         // unknown116/120/124
    RetailVehiclePoint previousVelocity{}; // init104/108/112
};

// Original PhysicAttributes (5 PhysicInfo slots) as the vehicle reads it. Its
// genuine implementation is the shared terrain/height owner. Each call is a
// live read at the original call site; implementations must not snapshot.
class RetailVehiclePhysicAttributes : public RetailLevelObjectPhysics {
  public:
    // PhysicAttributes::MATERIAL_TYPE_CLIFF / _WATER retail .data values.
    static constexpr std::uint16_t materialCliff = 5;
    static constexpr std::uint16_t materialWater = 6;
    virtual std::uint16_t materialType(std::size_t slot) = 0;  // info[slot].unknown0
    virtual bool hasHeightmap(std::size_t slot) = 0;            // info[slot].heightmap != NULL
    virtual RetailVehiclePoint normal(std::size_t slot) = 0;    // info[slot].vector48
    // GetHeight0x31ff49(point, slot, detailed) / GetHeightFrom0x320041(0, point, slot).
    virtual float height(const RetailVehiclePoint &, std::size_t slot, bool detailed) = 0;
    virtual float heightFrom(std::size_t source, const RetailVehiclePoint &, std::size_t target) = 0;
    virtual bool isPositionOnJump(const RetailVehiclePoint &) = 0; // 0x31a67d
    virtual std::int32_t jumpFlags() = 0;
    virtual void setIsOnGround(std::size_t slot, bool) = 0;        // SetIsOnGround0x319889
    virtual std::int32_t index() = 0;                              // getIndex (collision group - 1)
};

// Genuine owners the vehicle core calls but does not implement. Every method is
// required; none has a silent default. Player-statistics, sound, light and
// trail effects belong to their own systems.
class RetailVehicleHost {
  public:
    virtual ~RetailVehicleHost() = default;
    // CreateBody's `new PhysicAttributes(5, body)` (owned by the LevelObject).
    virtual std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(int count, b2Body &) = 0;
    // PlayerTest::GetPlayer0x300dc9 identity (the player's Character) and its
    // current vehicle. Both resolved at every original call site.
    virtual const RetailLevelObject *player() = 0;
    virtual RetailVehicle *playerVehicle() = 0;
    virtual void driftFinished() = 0;                  // PlayerTest::driftFinished0x301821
    virtual void jumpFinished() = 0;                   // PlayerTest::jumpFinished0x3017ed
    virtual void addDistanceDriven(float) = 0;         // 0x301855
    virtual void addCurrentDriftDistance(float) = 0;   // 0x300e2d
    virtual void addCurrentJumpDistance(float) = 0;    // 0x300e4d
    virtual void recordOnJump(std::int32_t flags) = 0; // AchievementManager::recordOnJump0x345905
    virtual void adjustEnginePitch(RetailVehicle &, unsigned speed) = 0; // _adjustEnginePitch0x307bcd (CarSounds)
    // UpdatePhysic's light/trail/siren tail. Calls carry the exact computed
    // values; the host owns the light/trail/siren nodes and timelines.
    virtual bool hasLightMounts(RetailVehicle &) = 0;   // sceneData848 && sceneData852
    virtual float rearDamage(RetailVehicle &) = 0;      // repairVisualState->block->value20
    virtual std::array<RetailVehiclePoint, 2> lightMountOffsets(RetailVehicle &) = 0; // sceneOffset856 / 868
    virtual void setLightMounts(RetailVehicle &, const RetailVehiclePoint &rear, const RetailVehiclePoint &front) = 0;
    virtual void selectLights(RetailVehicle &, std::int32_t direction) = 0; // unknown132 == 3 (reverse) / 1 (forward)
    virtual void lightsOff(RetailVehicle &) = 0;
    virtual void stopTrails(RetailVehicle &) = 0;        // every present wheel trail unknown76 = true
    virtual void siren(RetailVehicle &, bool on) = 0;    // pooledNode884 siren lights (unknown240 == 3)
    // Load0x30ff41 non-pooled scene block and tail effects.
    // Before the physics lookups: repair visual record, door animators, door/
    // interior/material/shadow nodes and textures. After CreateBody:
    // enableSkinning(false), backface culling, toggleInterior(false), shadow addChild.
    virtual void loadScene(RetailVehicle &, RetailActorScene &, const CityVehicleDefinition &) = 0;
    virtual void finishLoadScene(RetailVehicle &, RetailActorScene &) = 0;
    virtual void loadExplosion(RetailVehicle &) = 0;
    virtual void initSounds(RetailVehicle &, std::int32_t soundType, std::int32_t maximumSpeed) = 0;
};

// Original Box2D user data: Box2DUserInfo{owner, skin node, heights, flags} is
// the existing RetailPhysicsBodyData, so the shared ContactFilter reads it.
// The live owner/node reads are this vehicle's GetPosition and skin bounds.
class RetailVehicle : public RetailLevelObject {
  public:
    // Original Vehicle(int)0x30a955 defaults. World must outlive the vehicle.
    RetailVehicle(RetailLevelObjectWorld &, b2World &, RetailVehicleHost &);
    ~RetailVehicle() override;

    // Vehicle::Load0x30ff41 with Structs::Car decoded by readCityVehicleDefinition
    // (the existing metatype decoder) and CCarFactory.
    void load(const CityMetatypeRecord &, RetailLevelObjectFactory &carFactory);
    void load(const CityVehicleDefinition &, std::int32_t objectType, RetailLevelObjectFactory &carFactory);

    void createBody();                        // CreateBody0x30fac9 (calls CreateWheels)
    void updatePhysic(float elapsed);         // UpdatePhysic0x30d6c9
    void stepPhysic();                        // stepPhysic0x3116dd
    void applyControls(const RetailVehicleControls &);
    void setMotion(const RetailVehicleMotion &);
    // Scene identities the original Load binds by UID (non-pooled) or the pool
    // setupSceneNode binds; the physics core needs the skin and wheel nodes.
    void bindSceneNodes(RetailActorSceneNode *skin, const std::array<RetailActorSceneNode *, 4> &wheels);

    // Overrides with original Vehicle behavior.
    void setPosition(const std::array<float, 3> &) override; // Vehicle::SetPosition0x30bc4d
    void setRotation(const RetailSceneQuaternion &) override; // Vehicle::SetRotation0x30b649
    std::int32_t getSpawnType() override { return spawnType; }
    void setSpawnType(std::int32_t value) override { spawnType = value; }
    bool isDead() override { return health <= 0; }
    virtual void stop();                      // Vehicle::Stop0x309ead
    float getSpeedKmh() const { return speed / 1000.0f * 3600.0f; } // GetSpeed0x307ba5
    RetailVehiclePoint getFront();            // LevelObject::GetFront0x31782d

    // Original field state (named; ARM offsets in comments are evidence only).
    struct Spring { float mass, offset, velocity; }; // init748[i] X/Y/Z
    b2Body *body() const { return collisionBody; }
    b2Body *frontWheelBody() const { return leftCollisionBody; }
    b2Body *rearWheelBody() const { return rightCollisionBody; }
    b2Joint *steeringJoint() const { return wheelJoint; }
    b2Joint *rearJoint() const { return rearWheelJoint; }
    const std::array<Spring, 4> &springs() const { return spring; }
    const std::array<RetailVehiclePoint, 4> &wheelPositions() const { return wheelPosition; }
    const std::array<RetailVehiclePoint, 4> &wheelOffsets() const { return wheelOffset; }
    const RetailVehiclePoint &wheelCenter() const { return bodyOffset; }
    const std::array<float, 4> &suspension() const { return suspensionNow; }      // init700..712
    const std::array<float, 4> &previousSuspension() const { return suspensionPrev; } // init716..728
    const std::array<float, 4> &wheelVelocity() const { return wheelVerticalVelocity; } // init732..744
    const std::array<float, 4> &groundHeights() const { return wheelGroundHeights; }
    const std::array<bool, 4> &wheelContacts() const { return contact; }        // unknown506..509
    bool airborne() const { return unknown505; }
    float skid() const { return skidAmount; }
    float objectGroundHeight() const { return init652; }
    float settleTimer() const { return init1008; }
    bool onJump() const { return init388; }
    std::uint32_t vehicleFlags() const { return flags344; }
    std::uint8_t stopFlags() const { return unknown511; }
    const RetailVehiclePoint &previousPosition() const { return previousPos; }
    float yawDegrees() const { return rotationZ; }
    const RetailVehiclePoint &eulerDegrees() const { return euler; }

    // Decoded Structs::Car fields as Load stores them.
    struct Tuning {
        std::int32_t vehicleIndex = -1, value928 = 0, kind = -1, gearProfile = -1;
        float forwardForce = 0, brakeForce = 0, reverseForce = 0; // init156 / init160 / init164
        std::uint32_t mass = 0;
        float weight = 0, coastDrag = 0, steeringLimit = 0, skidThreshold = 0, maxSpeed = 0;
        std::int32_t defaultRadioStation = 0;
        std::uint32_t sensorWidth = 0, sensorLength = 0;           // init200 / init204
        float springRate = 0, damping = 0, upperTravel = 0, lowerTravel = 0; // init208..220
        std::uint32_t tireWidth = 0, tireLength = 0;               // +224 / +228
        std::int32_t repairPrice = 0;
        float steerSpeedFactor = 0, steerScale = 1;                 // init232 / init236
        float damageFactor = 0;                                     // +912
        std::int32_t maxHealth = 100, health = 100;
        std::array<std::int32_t, 5> camera{};                       // 932..948
        float entryAnimationScale = 0, doorAnimationScale = 0;
        std::int32_t driverMetatype = -1, driverBehavior = -1;
    };
    const Tuning &tuning() const { return tune; }
    // Original setDriver identity (Character); compared with the host player.
    void setDriver(const RetailLevelObject *value) { driver = value; }
    void setHealth(std::int32_t value) { health = value; }

  private:
    class CollisionReads;
    void createWheels();
    void resetBodyPosition();
    void resetPreviousPos();
    RetailVehiclePhysicAttributes &attributes();
    const RetailSceneMatrix &absolute();
    bool hasSceneNodePool();
    bool driverIsPlayer();

    b2World &physicsWorld;
    RetailVehicleHost &host;
    Tuning tune;
    std::int32_t &health = tune.health;
    std::int32_t &maxHealth = tune.maxHealth;
    // Scene identities (borrowed from the LevelObject scene).
    RetailActorSceneNode *skinnedMesh = nullptr;
    std::array<RetailActorSceneNode *, 4> wheelNodes{};
    // Physics.
    b2Body *collisionBody = nullptr, *leftCollisionBody = nullptr, *rightCollisionBody = nullptr;
    b2Joint *wheelJoint = nullptr, *rearWheelJoint = nullptr;
    RetailPhysicsOwnerState ownerState{};
    std::unique_ptr<RetailPhysicsBodyData> bodyData;
    b2FilterData collisionFilter{};
    // Vehicle fields.
    RetailVehiclePoint euler{}; // rotationX/Y/Z (+148/+152/+144)
    float &rotationZ = euler[2];
    float speed = 0, unknown776 = 0, driveForce = 0, skidAmount = 0, init652 = 0, init1008 = 1000.0f;
    float turnAmount = 0;
    bool turnLeft = true, coasting = false, init388 = false, unknown505 = false;
    std::uint8_t unknown511 = 0;
    std::uint32_t flags344 = 8388608;
    std::int32_t spawnType = -1, unknown132 = 0, unknown240 = -1;
    RetailVehicleMotion motion{};
    std::array<RetailVehiclePoint, 4> wheelPosition{}, wheelOffset{};
    RetailVehiclePoint bodyOffset{}, previousPos{};
    std::array<float, 4> wheelGroundHeights{}, suspensionNow{}, suspensionPrev{}, wheelVerticalVelocity{};
    std::array<bool, 4> contact{};
    std::array<Spring, 4> spring{};
    const RetailLevelObject *driver = nullptr;
};
