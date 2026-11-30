#pragma once

// OG-201 (HOST_INVENTORY.md cluster K22): the production RetailSpawnPointHost and
// RetailSpawnPointActor over the native RetailSpawnPointSystem (retail_spawn_point.h, OG-117) and
// the world session's owners. See SPAWN_POINT.md "OG-201".
//
//   RetailWorldSpawnHost          RetailSpawnPointHost: the callees of SpawnPoint.cpp
//                                 (CreateAllSpawnInstances 0x3065e5, spawn() 0x3067d5,
//                                 canSpawn 0x307451, UpdateSpawnCenters 0x307101)
//   RetailWorldSpawnPlayerActor   RetailSpawnPointActor of PlayerTest +4 (its Character /
//                                 LevelObject part): vt+0x30 / +0x3c / +0x58
//   RetailWorldSpawnVehicleActor  RetailSpawnPointActor of the Player's Vehicle
//
// Native owners: CameraManager (RetailCameraManager), GS3DStuff::playerTest (RetailPlayerObject),
// PlayerTest +428 (the session's context word), WantedLevelManager (RetailWantedLevelManager),
// the Vehicle's +672 node (RetailVehiclePooledScene::shadow), AIManager::addAI
// (RetailAiManager), LevelObject +28 (the name). The callees of other clusters that have no
// native owner yet are the constructor dependencies below (RetailWorldSpawnDependencies); each
// is the named original call, nothing here substitutes for it.

#include "retail_spawn_point.h"

#include <cstdint>
#include <functional>
#include <memory>

class RetailAiManager;
class RetailAiNpc;
class RetailAiVehicle;
class RetailCameraManager;
class RetailCharacterVehicle;
class RetailPlayerObject;
class RetailVehicle;
class RetailWantedLevelManager;

// ---------------------------------------------------------------- other-cluster callees
// K09 (Vehicle physics, HOST_INVENTORY.md): the Vehicle-owned callees SpawnPoint reaches. Both
// read and write Vehicle state the native RetailVehicle keeps private (body +632, the wheels,
// PhysicAttributes +24, the road speed words), so their owner is the vehicle-physics cluster.
class RetailSpawnVehicleCallees {
  public:
    virtual ~RetailSpawnVehicleCallees() = default;
    // Vehicle::clean 0x310dcd (Vehicle vt+0x80): AIManager::getInstance()->removeAI(this)
    // 0x340671, then when body (+632) is set: DestroyWheels 0x309e69, delete body->userData,
    // b2World::DestroyBody, body = NULL, node +672 vt+0x50 setVisible(false), delete
    // PhysicAttributes +24 (~PhysicAttributes 0x321325), EventManager::raise(EvVehicle(0x15)).
    virtual void clean(RetailVehicle &) = 0;
    virtual void setSpeed(RetailVehicle &) = 0; // Vehicle::setSpeed 0x30bccd
};

// K09 (PhysicAttributes): the spawned object's PhysicAttributes (LevelObject +24).
class RetailSpawnPhysicCallees {
  public:
    virtual ~RetailSpawnPhysicCallees() = default;
    // PhysicAttributes::Init(material, triangle, position) 0x3200f9.
    virtual void init(RetailLevelObject &, std::uint16_t material, std::uint16_t triangle,
                      const RetailSpawnVector &position) = 0;
    // PhysicAttributes::GetHeight(position, 0, false) 0x31ff49.
    virtual float height(RetailLevelObject &, const RetailSpawnVector &position) = 0;
};

// K21 (AI hosts): AIManager::getInstance 0x2dbae9 and the AI views of a spawned NPC / Vehicle
// (the RetailAiNpc / RetailAiVehicle the AI binding hosts implement over the genuine object).
class RetailSpawnAiBindings {
  public:
    virtual ~RetailSpawnAiBindings() = default;
    virtual RetailAiManager &manager() = 0;
    virtual RetailAiNpc &npc(RetailLevelObject &) = 0;
    virtual RetailAiVehicle &vehicle(RetailLevelObject &) = 0;
};

// K20 (NPC / combat vehicle seats): the Vehicle behind the Player's Character vehicle seat
// (PlayerTest::getVehicle 0x301231 returns the Vehicle* itself in the original; the native
// RetailPlayerObject returns its RetailCharacterVehicle seat view).
class RetailSpawnSeatVehicles {
  public:
    virtual ~RetailSpawnSeatVehicles() = default;
    virtual RetailVehicle &vehicle(RetailCharacterVehicle &) = 0;
};

struct RetailWorldSpawnDependencies {
    RetailSpawnVehicleCallees &vehicles; // K09
    RetailSpawnPhysicCallees &physics;   // K09
    RetailSpawnAiBindings &ai;           // K21
    RetailSpawnSeatVehicles &seats;      // K20
};

// ---------------------------------------------------------------- actors
// PlayerTest +4 (Character): its secondary vtable resolves vt+0x30 to LevelObject::GetPosition
// 0x31684d, vt+0x3c to LevelObject::GetFront 0x31782d and vt+0x58 to LevelObject::GetSpeed
// 0x2f1431 (`ldr r0, =0; bx lr`: 0.0f). The object is borrowed.
class RetailWorldSpawnPlayerActor final : public RetailSpawnPointActor {
  public:
    explicit RetailWorldSpawnPlayerActor(RetailLevelObject &player) : object(player) {}
    RetailSpawnVector getPosition() override;
    RetailSpawnVector getFront() override;
    float getSpeed() override;

  private:
    RetailLevelObject &object;
};

// Vehicle: vt+0x30 LevelObject::GetPosition 0x31684d, vt+0x3c LevelObject::GetFront 0x31782d,
// vt+0x58 Vehicle::GetSpeed 0x307ba5 (RetailVehicle::getSpeedKmh). The object is borrowed.
class RetailWorldSpawnVehicleActor final : public RetailSpawnPointActor {
  public:
    explicit RetailWorldSpawnVehicleActor(RetailVehicle &vehicle) : object(&vehicle) {}
    RetailSpawnVector getPosition() override;
    RetailSpawnVector getFront() override;
    float getSpeed() override;
    RetailVehicle &vehicle() const { return *object; }

  private:
    RetailVehicle *object;
};

// ---------------------------------------------------------------- the host
struct RetailWorldSpawnOwners {
    RetailCameraManager &camera;                         // CameraManager::getInstance 0x332539
    const std::shared_ptr<RetailPlayerObject> &player;   // GS3DStuff::playerTest (PlayerTest::GetPlayer 0x300dc9)
    std::int32_t &playerContext;                         // PlayerTest +428 (the Player's context word)
    // WantedLevelManager::getInstance 0x2dba05 (its first call runs the ctor 0x342b09).
    std::function<RetailWantedLevelManager &()> wanted;
    RetailWorldSpawnDependencies dependencies;
};

class RetailWorldSpawnHost final : public RetailSpawnPointHost {
  public:
    explicit RetailWorldSpawnHost(const RetailWorldSpawnOwners &);
    RetailWorldSpawnHost(const RetailWorldSpawnHost &) = delete;
    RetailWorldSpawnHost &operator=(const RetailWorldSpawnHost &) = delete;
    ~RetailWorldSpawnHost() override;

    // CameraManager::getInstance()->getCamera() 0x331dd5 (the camera node, CameraManager +0x8):
    // ISceneNode vt+0xb0 getPosition 0x272a2d and CCameraSceneNode vt+0x11c getTarget.
    RetailSpawnVector cameraPosition() override;
    RetailSpawnVector cameraTarget() override;
    // PlayerTest::GetPlayer()->getVehicle() 0x301231 (vt+0x1c): NULL on foot or while a
    // cinematic hides it; otherwise the Vehicle actor (the K20 seat's Vehicle).
    RetailSpawnPointActor *playerVehicle() override;
    // PlayerTest::GetPlayer() +4 (the original dereferences it: NULL throws).
    RetailSpawnPointActor &player() override;
    std::int32_t playerWord428() override;  // PlayerTest::GetPlayer() +428
    std::int32_t wantedCopLimit() override; // WantedLevelManager::getInstance() +8
    void physicInit(RetailLevelObject &, std::uint16_t material, std::uint16_t triangle,
                    const RetailSpawnVector &position) override; // K09 PhysicAttributes::Init 0x3200f9
    float physicHeight(RetailLevelObject &, const RetailSpawnVector &position) override; // K09 GetHeight 0x31ff49
    // Vehicle +672 (RetailVehiclePooledScene::shadow, Vehicle::grabSceneNode word 10):
    // ISceneNode vt+0xac setRotation(quaternion) 0x272a05 / vt+0xb4 setPosition 0x2736b9.
    void vehicleNodeRotation(RetailLevelObject &vehicle, const RetailSceneQuaternion &) override;
    void vehicleNodePosition(RetailLevelObject &vehicle, const RetailSpawnVector &) override;
    void vehicleSetSpeed(RetailLevelObject &vehicle) override; // K09 Vehicle::setSpeed 0x30bccd
    // AIManager::getInstance()->addAI(Vehicle*, 0) 0x340305 / addAI(NPC*, 0) 0x340455.
    void addVehicleAI(RetailLevelObject &vehicle) override;
    void addNpcAI(RetailLevelObject &npc) override;
    // LevelObject vt+0x80 of a non-Character pool object: Vehicle::clean 0x310dcd (K09) for a
    // Vehicle; LevelObject::clean 0x3168b1 (`bx lr`) for a plain LevelObject.
    void clean(RetailLevelObject &) override;
    // `if (object->name) delete[] object->name; object->name = NULL` (LevelObject +28), inline in
    // CreateAllSpawnInstances (0x3066a8..0x3066b4) and spawn() (0x30690a..0x306916).
    void releaseName(RetailLevelObject &) override;

  private:
    RetailPlayerObject &requirePlayer();
    RetailVehicle &requireVehicle(RetailLevelObject &, const char *caller);

    RetailWorldSpawnOwners o;
    std::unique_ptr<RetailWorldSpawnPlayerActor> playerActor;
    const RetailPlayerObject *playerActorObject = nullptr;
    std::unique_ptr<RetailWorldSpawnVehicleActor> vehicleActor;
};
