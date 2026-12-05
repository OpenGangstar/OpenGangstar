#pragma once

// OG-221 (HOST_INVENTORY.md cluster K34): RetailWorldScriptVehicles, the Script VM host part S2 (the
// Vehicle methods of RetailScriptHost, retail_script_vm.h). It is a plain part: the K33 facade (the
// production RetailScriptHost, world_host_script_objects.h) forwards each of the 22 overrides below to
// the method of the same name and signature. See SCRIPT_VM.md for the opcodes that reach them.
//
// Every method is the original Script.cpp access over its native owner, the RetailVehicle the
// RetailScriptObject names (retail_vehicle.h):
//
//   initPhysics               object->getPhysicAttributes()->Init(mat, tri, pos): PhysicAttributes::Init
//                             0x3200f9 on LevelObject +24 (Script Enable 0x33b518..0x33b51e), K09
//                             RetailSpawnPhysicCallees::init (RetailWorldVehiclePhysics: a Vehicle's K45
//                             controller, a Character's RetailCharacterPhysics controller)
//   vehicleFlags / setVehicleFlags          Vehicle +344 word (RetailVehicle::aiFlags)
//   setVehicleAiTarget                      Vehicle +140 store (RetailVehicle::setAiTarget)
//   vehicleCruiseSpeed                      Vehicle +188 float (RetailVehicle::unknown188, Tuning::maxSpeed)
//   setVehicleTargetSpeed                   Vehicle +776 float store (RetailVehicle::setAiSpeed)
//   vehicleAiState                          Vehicle +240 word (RetailVehicle::kind240)
//   vehicleExploding                        Vehicle +421 byte (RetailVehicleState::explosionFlag)
//   vehicleExplosionFinished                Vehicle +901 bool (RetailVehicleState::explosionFinished)
//   vehicleEventFlags / setVehicleEventFlags Vehicle +511 byte (RetailVehicle::stopFlags / setStopFlags)
//   vehicleWheelContacts                    Vehicle +506..+509 (RetailVehicle::wheelContacts)
//   vehicleSkid                             Vehicle +648 float (RetailVehicle::skid; the Script's
//                                           0x33c41a..0x33c41e ldr, then __aeabi_fcmpgt)
//   vehiclePath / vehicleWaypoint           Vehicle::getPathToFollow 0x307f29 / getCurrentWaypoint 0x307f39
//   vehicleSetPath / vehicleLoopPath        Vehicle::setPathToFollow 0x307f69 / loopPathToFollow 0x307f41
//   vehicleSetSpeed                         Vehicle::setSpeed 0x30bccd: K09 RetailSpawnVehicleCallees::setSpeed
//                                           (RetailVehicle::setSpeed over the K45 controller of its +24)
//   vehicleDriveTo                          Vehicle::driveToLocation 0x3093f1 (RetailVehicle::driveToLocation)
//   vehicleExplode                          Vehicle::explode 0x3130a1 (RetailVehicle::explode; its callees
//                                           are the vehicle's RetailVehicleHost, the K08 facade)
//   vehicleStartDriving                     Vehicle::startDriving 0x311149 (RetailVehicle::startDriving)
//   vehicleHealth                           Vehicle vt+0x50 getHealth 0x307b69 (+920 int), then the
//                                           Script's __aeabi_i2f (0x33c27c..0x33c28a)
//
// RetailScriptObject is the original LevelObject*: the address of the RetailLevelObject (zero is
// NULL), as RetailWorldScriptGame::handle (world_host_script_game.h) produces it. A NULL handle where
// the original dereferences, or a handle of another class where the original reads Vehicle / Path
// fields, throws (the original reads unrelated memory).
//
// Native identity adaptation (vehiclePath): Vehicle +300 is the Path* the script passed, but the
// native RetailVehicle keeps the Path's RetailNpcPath (RetailPath::waypoints, the converted +0x74
// array), so a Path handle is recovered from the GameObjectManager lists (GS3DStuff::s_gom): the
// RetailPath whose waypoints() is the vehicle's path. A path owned by no listed RetailPath throws.

#include "retail_script_vm.h"

#include <array>
#include <cstdint>
#include <functional>

class RetailGameObjectManagerLists;
class RetailLevelObject;
class RetailPath;
class RetailSpawnPhysicCallees;
class RetailSpawnVehicleCallees;
class RetailVehicle;
class RetailWorldSession;

// Borrowed owners; all outlive the part.
struct RetailScriptVehicleOwners {
    // GS3DStuff::s_gom (GameObjectManager::Setup): its three lists; NULL before world-load step 2.
    std::function<RetailGameObjectManagerLists *()> gameObjects;
    RetailSpawnVehicleCallees &vehicles; // K09: Vehicle::setSpeed 0x30bccd
    RetailSpawnPhysicCallees &physics;   // K09: PhysicAttributes::Init 0x3200f9 (LevelObject +24)
};

// The production owners over the world session: s_gom is the loader's GameObjectManager and both
// callee sets are the session's K09 RetailWorldVehiclePhysics. The session must outlive the result.
RetailScriptVehicleOwners retailWorldSessionScriptVehicleOwners(RetailWorldSession &);

class RetailWorldScriptVehicles {
  public:
    explicit RetailWorldScriptVehicles(const RetailScriptVehicleOwners &);
    RetailWorldScriptVehicles(const RetailWorldScriptVehicles &) = delete;
    RetailWorldScriptVehicles &operator=(const RetailWorldScriptVehicles &) = delete;

    // ---- LevelObject
    void initPhysics(RetailScriptObject object, std::uint16_t material, std::uint16_t triangle,
                     const RetailScriptVec3 &position);
    // ---- Vehicle
    std::uint32_t vehicleFlags(RetailScriptObject vehicle);
    void setVehicleFlags(RetailScriptObject vehicle, std::uint32_t flags);
    void setVehicleAiTarget(RetailScriptObject vehicle, RetailScriptObject target);
    float vehicleCruiseSpeed(RetailScriptObject vehicle);
    void setVehicleTargetSpeed(RetailScriptObject vehicle, float speed);
    std::int32_t vehicleAiState(RetailScriptObject vehicle);
    bool vehicleExploding(RetailScriptObject vehicle);
    bool vehicleExplosionFinished(RetailScriptObject vehicle);
    std::uint8_t vehicleEventFlags(RetailScriptObject vehicle);
    void setVehicleEventFlags(RetailScriptObject vehicle, std::uint8_t flags);
    std::array<bool, 4> vehicleWheelContacts(RetailScriptObject vehicle);
    float vehicleSkid(RetailScriptObject vehicle);
    RetailScriptObject vehiclePath(RetailScriptObject vehicle);
    std::int32_t vehicleWaypoint(RetailScriptObject vehicle);
    void vehicleSetPath(RetailScriptObject vehicle, RetailScriptObject path);
    void vehicleLoopPath(RetailScriptObject vehicle, bool loop);
    void vehicleSetSpeed(RetailScriptObject vehicle);
    void vehicleDriveTo(RetailScriptObject vehicle, const RetailScriptVec3 &position, bool flag);
    void vehicleExplode(RetailScriptObject vehicle);
    void vehicleStartDriving(RetailScriptObject vehicle);
    float vehicleHealth(RetailScriptObject vehicle);

    // The RetailVehicle a handle names (NULL or another class throws; `caller` names the original).
    static RetailVehicle &vehicleOf(RetailScriptObject handle, const char *caller);

  private:
    static RetailLevelObject &levelObject(RetailScriptObject handle, const char *caller);
    RetailScriptObject pathHandle(const RetailVehicle &);

    RetailScriptVehicleOwners o;
};
