#include "world_host_script_vehicles.h"

#include "retail_game_object_manager.h"
#include "retail_level_object_kinds.h"
#include "retail_vehicle.h"
#include "world_host_spawn.h"
#include "world_host_vehicle_physics.h"
#include "world_session.h"

#include <stdexcept>
#include <string>

// ---------------------------------------------------------------- the world session's owners
RetailScriptVehicleOwners retailWorldSessionScriptVehicleOwners(RetailWorldSession &session) {
    auto &k09 = session.vehiclePhysics();
    return RetailScriptVehicleOwners{
        [&session]() -> RetailGameObjectManagerLists * {
            auto *gom = session.loader().manager();
            return gom ? &gom->lists() : nullptr;
        },
        k09, k09};
}

// ---------------------------------------------------------------- RetailWorldScriptVehicles
RetailWorldScriptVehicles::RetailWorldScriptVehicles(const RetailScriptVehicleOwners &owners) : o(owners) {
    if (!o.gameObjects)
        throw std::invalid_argument("RetailWorldScriptVehicles needs the GS3DStuff::s_gom owner.");
}

RetailLevelObject &RetailWorldScriptVehicles::levelObject(RetailScriptObject handle, const char *caller) {
    if (!handle)
        throw std::logic_error(std::string(caller) + " on a NULL LevelObject (the original dereferences it).");
    return *reinterpret_cast<RetailLevelObject *>(handle);
}

RetailVehicle &RetailWorldScriptVehicles::vehicleOf(RetailScriptObject handle, const char *caller) {
    auto *vehicle = dynamic_cast<RetailVehicle *>(&levelObject(handle, caller));
    if (!vehicle)
        throw std::invalid_argument(std::string(caller) +
                                    " on a LevelObject that is not a Vehicle (the original reads Vehicle fields "
                                    "of another object).");
    return *vehicle;
}

// ---- LevelObject
// Script Enable (0x33b4ee..0x33b51e): r8 = LevelObject +24, then PhysicAttributes::Init(r8, matID,
// triID, GetPosition()) with no NULL test.
void RetailWorldScriptVehicles::initPhysics(RetailScriptObject object, std::uint16_t material,
                                            std::uint16_t triangle, const RetailScriptVec3 &position) {
    o.physics.init(levelObject(object, "PhysicAttributes::Init 0x3200f9"), material, triangle,
                   RetailSpawnVector{position.x, position.y, position.z});
}

// ---- Vehicle fields (inline loads / stores in Script.cpp)
std::uint32_t RetailWorldScriptVehicles::vehicleFlags(RetailScriptObject vehicle) {
    return vehicleOf(vehicle, "Vehicle +344").aiFlags();
}
void RetailWorldScriptVehicles::setVehicleFlags(RetailScriptObject vehicle, std::uint32_t flags) {
    vehicleOf(vehicle, "Vehicle +344 store").aiFlags() = flags;
}
void RetailWorldScriptVehicles::setVehicleAiTarget(RetailScriptObject vehicle, RetailScriptObject target) {
    auto &car = vehicleOf(vehicle, "Vehicle +140 store");
    // The stored word is the LevelObject* itself (NULL allowed: VehicleChasePlayer stores a NULL
    // Player when there is none).
    car.setAiTarget(target ? reinterpret_cast<RetailLevelObject *>(target) : nullptr);
}
float RetailWorldScriptVehicles::vehicleCruiseSpeed(RetailScriptObject vehicle) {
    return vehicleOf(vehicle, "Vehicle +188").unknown188();
}
void RetailWorldScriptVehicles::setVehicleTargetSpeed(RetailScriptObject vehicle, float speed) {
    vehicleOf(vehicle, "Vehicle +776 store").setAiSpeed(speed);
}
std::int32_t RetailWorldScriptVehicles::vehicleAiState(RetailScriptObject vehicle) {
    return vehicleOf(vehicle, "Vehicle +240").kind240();
}
bool RetailWorldScriptVehicles::vehicleExploding(RetailScriptObject vehicle) {
    return vehicleOf(vehicle, "Vehicle +421").state().explosionFlag != 0;
}
bool RetailWorldScriptVehicles::vehicleExplosionFinished(RetailScriptObject vehicle) {
    return vehicleOf(vehicle, "Vehicle +901").state().explosionFinished;
}
std::uint8_t RetailWorldScriptVehicles::vehicleEventFlags(RetailScriptObject vehicle) {
    return vehicleOf(vehicle, "Vehicle +511").stopFlags();
}
void RetailWorldScriptVehicles::setVehicleEventFlags(RetailScriptObject vehicle, std::uint8_t flags) {
    vehicleOf(vehicle, "Vehicle +511 store").setStopFlags(flags);
}
std::array<bool, 4> RetailWorldScriptVehicles::vehicleWheelContacts(RetailScriptObject vehicle) {
    return vehicleOf(vehicle, "Vehicle +506..+509").wheelContacts();
}
float RetailWorldScriptVehicles::vehicleSkid(RetailScriptObject vehicle) {
    return vehicleOf(vehicle, "Vehicle +648").skid();
}

// ---- Vehicle methods
// Vehicle::getPathToFollow 0x307f29: +300 (the Path* of the last setPathToFollow).
RetailScriptObject RetailWorldScriptVehicles::vehiclePath(RetailScriptObject vehicle) {
    return pathHandle(vehicleOf(vehicle, "Vehicle::getPathToFollow 0x307f29"));
}

RetailScriptObject RetailWorldScriptVehicles::pathHandle(const RetailVehicle &vehicle) {
    const RetailNpcPath *path = vehicle.pathToFollow();
    if (!path)
        return 0;
    auto *gom = o.gameObjects();
    if (!gom)
        throw std::logic_error("Vehicle +300 Path lookup before GameObjectManager::Setup (NULL GS3DStuff::s_gom).");
    for (std::int32_t selector = 0; selector < 3; ++selector)
        for (auto *entry = gom->first(selector); entry; entry = entry->next())
            if (auto *owner = dynamic_cast<RetailPath *>(entry); owner && owner->waypoints() == path)
                return reinterpret_cast<RetailScriptObject>(static_cast<RetailLevelObject *>(owner));
    throw std::logic_error("Vehicle +300: the vehicle's path belongs to no GameObjectManager Path.");
}

// Vehicle::getCurrentWaypoint 0x307f39: +304.
std::int32_t RetailWorldScriptVehicles::vehicleWaypoint(RetailScriptObject vehicle) {
    return vehicleOf(vehicle, "Vehicle::getCurrentWaypoint 0x307f39").getCurrentWaypoint();
}

// Vehicle::setPathToFollow 0x307f69: +304 = 0, +300 = path, loopPathToFollow(false). NULL clears
// (ActorPathFinished's vehicleSetPath(source, 0)).
void RetailWorldScriptVehicles::vehicleSetPath(RetailScriptObject vehicle, RetailScriptObject path) {
    auto &car = vehicleOf(vehicle, "Vehicle::setPathToFollow 0x307f69");
    const RetailNpcPath *points = nullptr;
    if (path) {
        auto *owner = dynamic_cast<RetailPath *>(&levelObject(path, "Vehicle::setPathToFollow 0x307f69"));
        if (!owner)
            throw std::invalid_argument("Vehicle::setPathToFollow 0x307f69 of a LevelObject that is not a Path.");
        points = owner->waypoints();
        if (!points)
            throw std::logic_error("Vehicle::setPathToFollow 0x307f69 of a Path before Path::Load (no waypoints: "
                                   "the native Vehicle keeps the converted RetailNpcPath).");
    }
    car.setPathToFollow(points);
}

// Vehicle::loopPathToFollow 0x307f41: +344 bit 0x04000000.
void RetailWorldScriptVehicles::vehicleLoopPath(RetailScriptObject vehicle, bool loop) {
    vehicleOf(vehicle, "Vehicle::loopPathToFollow 0x307f41").loopPathToFollow(loop);
}

// Vehicle::setSpeed 0x30bccd (K09).
void RetailWorldScriptVehicles::vehicleSetSpeed(RetailScriptObject vehicle) {
    o.vehicles.setSpeed(vehicleOf(vehicle, "Vehicle::setSpeed 0x30bccd"));
}

// Vehicle::driveToLocation(const vector3d&, bool) 0x3093f1.
void RetailWorldScriptVehicles::vehicleDriveTo(RetailScriptObject vehicle, const RetailScriptVec3 &position,
                                               bool flag) {
    vehicleOf(vehicle, "Vehicle::driveToLocation 0x3093f1")
        .driveToLocation(RetailVehiclePoint{position.x, position.y, position.z}, flag);
}

// Vehicle::explode 0x3130a1.
void RetailWorldScriptVehicles::vehicleExplode(RetailScriptObject vehicle) {
    vehicleOf(vehicle, "Vehicle::explode 0x3130a1").explode();
}

// Vehicle::startDriving 0x311149.
void RetailWorldScriptVehicles::vehicleStartDriving(RetailScriptObject vehicle) {
    vehicleOf(vehicle, "Vehicle::startDriving 0x311149").startDriving();
}

// Vehicle vt+0x50 getHealth 0x307b69 (ldr +920), then __aeabi_i2f in the Script.
float RetailWorldScriptVehicles::vehicleHealth(RetailScriptObject vehicle) {
    return static_cast<float>(vehicleOf(vehicle, "Vehicle::getHealth 0x307b69").tuning().health);
}
