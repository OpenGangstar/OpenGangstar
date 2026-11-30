#include "world_host_spawn.h"

#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_player_object.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"

#include <stdexcept>
#include <string>
#include <typeinfo>

// ---------------------------------------------------------------- actors
RetailSpawnVector RetailWorldSpawnPlayerActor::getPosition() { return object.RetailLevelObject::getPosition(); }
RetailSpawnVector RetailWorldSpawnPlayerActor::getFront() { return object.RetailLevelObject::getFront(); }
float RetailWorldSpawnPlayerActor::getSpeed() { return 0.0f; } // LevelObject::GetSpeed 0x2f1431

RetailSpawnVector RetailWorldSpawnVehicleActor::getPosition() { return object->RetailLevelObject::getPosition(); }
RetailSpawnVector RetailWorldSpawnVehicleActor::getFront() { return object->RetailLevelObject::getFront(); }
float RetailWorldSpawnVehicleActor::getSpeed() { return object->getSpeedKmh(); } // Vehicle::GetSpeed 0x307ba5

// ---------------------------------------------------------------- the host
RetailWorldSpawnHost::RetailWorldSpawnHost(const RetailWorldSpawnOwners &owners) : o(owners) {
    if (!o.wanted)
        throw std::invalid_argument("RetailWorldSpawnHost needs WantedLevelManager::getInstance.");
}

RetailWorldSpawnHost::~RetailWorldSpawnHost() = default;

RetailPlayerObject &RetailWorldSpawnHost::requirePlayer() {
    if (!o.player)
        throw std::logic_error("SpawnPoint reads PlayerTest::GetPlayer() 0x300dc9 before GS3DStuff::load step 9 "
                               "created the Player (the original dereferences NULL).");
    return *o.player;
}

RetailVehicle &RetailWorldSpawnHost::requireVehicle(RetailLevelObject &object, const char *caller) {
    auto *vehicle = dynamic_cast<RetailVehicle *>(&object);
    if (!vehicle)
        throw std::logic_error(std::string(caller) + ": the category-3 spawn object is not a Vehicle.");
    return *vehicle;
}

RetailSpawnVector RetailWorldSpawnHost::cameraPosition() { return o.camera.node.position; }
RetailSpawnVector RetailWorldSpawnHost::cameraTarget() { return o.camera.node.target; }

RetailSpawnPointActor *RetailWorldSpawnHost::playerVehicle() {
    const auto seat = requirePlayer().getVehicle(); // vt+0x1c PlayerTest::getVehicle 0x301231
    if (!seat)
        return nullptr;
    auto &vehicle = o.dependencies.seats.vehicle(*seat);
    if (!vehicleActor)
        vehicleActor = std::make_unique<RetailWorldSpawnVehicleActor>(vehicle);
    else
        *vehicleActor = RetailWorldSpawnVehicleActor(vehicle);
    return vehicleActor.get();
}

RetailSpawnPointActor &RetailWorldSpawnHost::player() {
    auto &current = requirePlayer();
    if (!playerActor || playerActorObject != &current) {
        playerActor = std::make_unique<RetailWorldSpawnPlayerActor>(current);
        playerActorObject = &current;
    }
    return *playerActor;
}

std::int32_t RetailWorldSpawnHost::playerWord428() {
    requirePlayer();
    return o.playerContext;
}

std::int32_t RetailWorldSpawnHost::wantedCopLimit() { return o.wanted().copLimit(); }

void RetailWorldSpawnHost::physicInit(RetailLevelObject &object, std::uint16_t material, std::uint16_t triangle,
                                      const RetailSpawnVector &position) {
    o.dependencies.physics.init(object, material, triangle, position);
}

float RetailWorldSpawnHost::physicHeight(RetailLevelObject &object, const RetailSpawnVector &position) {
    return o.dependencies.physics.height(object, position);
}

void RetailWorldSpawnHost::vehicleNodeRotation(RetailLevelObject &object, const RetailSceneQuaternion &rotation) {
    auto *node = requireVehicle(object, "SpawnPoint::spawn node rotation").pooledScene().shadow;
    if (!node)
        throw std::logic_error("SpawnPoint::spawn: Vehicle +672 is NULL (the original calls its vt+0xac).");
    node->setRotation(rotation);
}

void RetailWorldSpawnHost::vehicleNodePosition(RetailLevelObject &object, const RetailSpawnVector &position) {
    auto *node = requireVehicle(object, "SpawnPoint::spawn node position").pooledScene().shadow;
    if (!node)
        throw std::logic_error("SpawnPoint::spawn: Vehicle +672 is NULL (the original calls its vt+0xb4).");
    node->setPosition(position);
}

void RetailWorldSpawnHost::vehicleSetSpeed(RetailLevelObject &object) {
    o.dependencies.vehicles.setSpeed(requireVehicle(object, "Vehicle::setSpeed"));
}

void RetailWorldSpawnHost::addVehicleAI(RetailLevelObject &object) {
    auto &manager = o.dependencies.ai.manager();
    manager.addAI(o.dependencies.ai.vehicle(object), 0);
}

void RetailWorldSpawnHost::addNpcAI(RetailLevelObject &object) {
    auto &manager = o.dependencies.ai.manager();
    manager.addAI(o.dependencies.ai.npc(object), 0);
}

void RetailWorldSpawnHost::clean(RetailLevelObject &object) {
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object)) {
        o.dependencies.vehicles.clean(*vehicle); // Vehicle vt+0x80 = Vehicle::clean 0x310dcd
        return;
    }
    if (dynamic_cast<RetailCharacter *>(&object))
        throw std::logic_error("RetailSpawnPointHost::clean on a Character (RetailSpawnPointSystem calls "
                               "RetailCharacter::clean directly).");
    if (typeid(object) == typeid(RetailLevelObject))
        return; // LevelObject vt+0x80 = LevelObject::clean 0x3168b1, whose body is `bx lr`.
    throw std::logic_error(std::string("RetailSpawnPointHost::clean: the vt+0x80 clean of ") + typeid(object).name() +
                           " is not resolved (only Vehicle and LevelObject are).");
}

void RetailWorldSpawnHost::releaseName(RetailLevelObject &object) { object.releaseName(); } // LevelObject +28
