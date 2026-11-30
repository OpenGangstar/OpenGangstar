#include "world_host_vehicle_physics.h"

#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_character.h"
#include "retail_events.h"
#include "retail_height.h"
#include "retail_player_object.h"
#include "retail_random48.h"
#include "retail_scene_pool.h"
#include "retail_trail.h"

#include <stdexcept>
#include <string>
#include <typeinfo>

// GS3DStuff::SetVisibility 0x2dc039: the node first, then getChildren() in list order (recursive).
void retailGs3dSetVisibility(RetailActorSceneNode &node, bool visible) {
    if (node.materialCount() != 0) // vt+0x98 ISceneNode::getMaterialCount
        node.setVisible(visible);   // vt+0x50 ISceneNode::setVisible
    for (auto *child : node.children())
        retailGs3dSetVisibility(*child, visible);
}

RetailWorldVehiclePhysics::RetailWorldVehiclePhysics(const RetailWorldVehiclePhysicsOwners &owners) : o(owners) {
    if (!o.events || !o.trails || !o.timer || !o.player)
        throw std::invalid_argument("RetailWorldVehiclePhysics needs the EventManager, TrailMgr, device timer and "
                                    "Player owners.");
}

// ---------------------------------------------------------------- K22 spawn callees
void RetailWorldVehiclePhysics::clean(RetailVehicle &vehicle) {
    // 0x310ddc: AIManager::getInstance() (GOT+0x2730), then removeAI(this) 0x340671.
    auto &manager = o.ai.manager();
    manager.removeAI(o.ai.vehicle(vehicle));
    vehicle.clean();
}

void RetailWorldVehiclePhysics::setSpeed(RetailVehicle &vehicle) { vehicle.setSpeed(physicInfo(vehicle)); }

RetailHeightController &RetailWorldVehiclePhysics::physicInfo(RetailLevelObject &object) {
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object)) {
        auto *attributes = vehicle->physicAttributesObject();
        if (!attributes)
            throw std::logic_error("Vehicle PhysicAttributes +24 is NULL (before CreateBody or after clean); "
                                   "the original dereferences it.");
        return o.attributes.heightController(*attributes);
    }
    if (auto *character = dynamic_cast<RetailCharacter *>(&object)) {
        auto *physics = dynamic_cast<RetailCharacterPhysics *>(character->physics());
        if (!physics)
            throw std::logic_error("Character PhysicAttributes +24 is NULL; the original dereferences it.");
        return physics->actor().heightController();
    }
    throw std::logic_error(std::string("PhysicAttributes of ") + typeid(object).name() +
                           " (only a Vehicle or a Character has one here).");
}

void RetailWorldVehiclePhysics::init(RetailLevelObject &object, std::uint16_t material, std::uint16_t triangle,
                                     const RetailSpawnVector &position) {
    physicInfo(object).init(material, triangle, position);
}

float RetailWorldVehiclePhysics::height(RetailLevelObject &object, const RetailSpawnVector &position) {
    return physicInfo(object).height(position, 0, false); // GetHeight(p, 0, false) 0x31ff49
}

// ---------------------------------------------------------------- K09 RetailVehicleHost part
RetailActorSceneNode &RetailWorldVehiclePhysics::node(RetailVehicle &vehicle, RetailVehicleNode which,
                                                      const char *caller) {
    const auto &p = vehicle.pooledScene();
    const auto root = [](RetailActorScene *scene) { return scene ? &scene->root() : nullptr; };
    RetailActorSceneNode *result = nullptr;
    switch (which) {
    case RetailVehicleNode::scene: result = root(vehicle.sceneNode()); break;   // +16
    case RetailVehicleNode::shadow: result = p.shadow; break;                   // +672
    case RetailVehicleNode::interior: result = p.interior; break;               // +328
    case RetailVehicleNode::repairGlass: result = root(p.repairGlass); break;   // +816
    case RetailVehicleNode::repairLight: result = root(p.repairLight); break;   // +896
    case RetailVehicleNode::repairMaterial: result = p.repairMaterial; break;   // +416
    case RetailVehicleNode::skin: result = p.skin; break;                       // +324
    case RetailVehicleNode::siren: result = root(p.siren); break;               // +884
    }
    if (!result)
        throw std::logic_error(std::string(caller) + ": the vehicle node is NULL (the original dereferences it).");
    return *result;
}

RetailVehicle *RetailWorldVehiclePhysics::playerVehicle() {
    auto *player = o.player();
    if (!player)
        throw std::logic_error("PlayerTest::GetPlayer() is NULL: the original calls its vt+0x1c getVehicle.");
    const auto seat = player->getVehicle(); // PlayerTest::getVehicle 0x301231
    return seat ? &o.seats.vehicle(*seat) : nullptr;
}

bool RetailWorldVehiclePhysics::hasLightMounts(RetailVehicle &vehicle) {
    const auto &p = vehicle.pooledScene();
    return p.lightMountRear && p.lightMountFront;
}

std::array<RetailVehiclePoint, 2> RetailWorldVehiclePhysics::lightMountOffsets(RetailVehicle &vehicle) {
    const auto &p = vehicle.pooledScene();
    return {p.lightOffsetRear, p.lightOffsetFront};
}

void RetailWorldVehiclePhysics::toggleInterior(RetailVehicle &vehicle, bool visible) {
    node(vehicle, RetailVehicleNode::interior, "Vehicle::toggleInterior 0x307e2d").setVisible(visible); // vt+0x50
}

void RetailWorldVehiclePhysics::enableBackfaceCulling(RetailVehicle &vehicle, bool enabled) {
    auto *exterior = vehicle.pooledScene().exterior; // +692 car_body-node
    if (!exterior)
        throw std::logic_error("Vehicle::enableBackfaceCulling 0x308045: +692 is NULL (SetMaterialFlag dereferences it).");
    setRetailActorMaterialFlag(*exterior, 0x200, enabled); // GS3DStuff::SetMaterialFlag 0x2dc0ed(+692, 512, b)
}

void RetailWorldVehiclePhysics::setWheelsVisible(RetailVehicle &vehicle, bool visible) {
    // showWheels / hideWheels: SetVisibility(+676 + 4i, visible) for i = 0..3, no NULL tests.
    for (auto *wheel : vehicle.pooledScene().wheels) {
        if (!wheel)
            throw std::logic_error("Vehicle::showWheels / hideWheels: a wheel node is NULL (SetVisibility "
                                   "dereferences it).");
        retailGs3dSetVisibility(*wheel, visible);
    }
}

std::int32_t RetailWorldVehiclePhysics::lrand48() { return o.random.lrand48(); }

std::int32_t RetailWorldVehiclePhysics::carSoundMode(RetailVehicle &vehicle) { return vehicle.soundFeed().mode; }

std::uint32_t RetailWorldVehiclePhysics::realTime() { return o.timer().getRealTime(); }

void RetailWorldVehiclePhysics::vehicleDeactivated(RetailVehicle &vehicle) {
    // EvVehicleDeactivated {vtable 0x4ab2b8 + 8, id 0x15, vehicle} on the stack, then its D1.
    o.events().raise(RetailAiEvent(21, 0, &vehicle));
}

void RetailWorldVehiclePhysics::startCarSounds(RetailVehicle &vehicle) { vehicle.soundFeed().startDriving(); }

void RetailWorldVehiclePhysics::setNodeRotation(RetailVehicle &vehicle, RetailVehicleNode which,
                                                const RetailSceneQuaternion &rotation) {
    node(vehicle, which, "ISceneNode::setRotation 0x272a05").setRotation(rotation); // vt+0xac
}

RetailTrailManager &RetailWorldVehiclePhysics::trailManager() {
    auto *trails = o.trails();
    if (!trails)
        throw std::logic_error("GS3DStuff::GetTrailMgr 0x2daced before GS3DStuff::load created s_TrailMgr (NULL).");
    return *trails;
}
