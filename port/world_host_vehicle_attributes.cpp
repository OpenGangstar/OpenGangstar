#include "world_host_vehicle_attributes.h"

#include <stdexcept>
#include <string>

// ---------------------------------------------------------------- PhysicAttributes(count, body)
RetailWorldVehiclePhysicAttributes::RetailWorldVehiclePhysicAttributes(
    RetailHeightTerrain &terrain, b2World &world, std::size_t count, b2Body &body, RetailPhysicsOwnerState &owner,
    std::shared_ptr<RetailWorldVehicleAttributeOwners> owners)
    : supplied(body), ownerState(owner), registry(std::move(owners)), jump_(owner),
      height_(terrain, world, count, &body, &jump_) {
    if (registry)
        registry->live[&ownerState] = this; // a later CreateBody of the same Vehicle replaces it
}

RetailWorldVehiclePhysicAttributes::~RetailWorldVehiclePhysicAttributes() {
    if (!registry)
        return;
    const auto found = registry->live.find(&ownerState);
    if (found != registry->live.end() && found->second == this)
        registry->live.erase(found);
}

std::uint16_t RetailWorldVehiclePhysicAttributes::materialType(std::size_t slot) {
    return height_.state(slot).triangle.buffer;
}

bool RetailWorldVehiclePhysicAttributes::hasHeightmap(std::size_t slot) { return height_.state(slot).hasHeightmap; }

RetailVehiclePoint RetailWorldVehiclePhysicAttributes::normal(std::size_t slot) { return height_.state(slot).normal; }

float RetailWorldVehiclePhysicAttributes::height(const RetailVehiclePoint &point, std::size_t slot, bool detailed) {
    return height_.height(point, slot, detailed);
}

float RetailWorldVehiclePhysicAttributes::heightFrom(std::size_t source, const RetailVehiclePoint &point,
                                                     std::size_t target) {
    return height_.heightFrom(source, point, target);
}

bool RetailWorldVehiclePhysicAttributes::isPositionOnJump(const RetailVehiclePoint &point) {
    return jump_.isPositionOnJump(point);
}

std::int32_t RetailWorldVehiclePhysicAttributes::jumpFlags() { return jump_.state().opaqueJumpFlag; }

void RetailWorldVehiclePhysicAttributes::setIsOnGround(std::size_t slot, bool value) {
    height_.setGroundState(slot, value); // +0x89 = +0x88, then +0x88 = value
}

std::int32_t RetailWorldVehiclePhysicAttributes::index() { return height_.groupIndex() - 1; }

bool RetailWorldVehiclePhysicAttributes::infoFlag84(std::size_t slot) {
    return height_.state(slot).randomEdge.intersectionSeen;
}

void RetailWorldVehiclePhysicAttributes::setInfoFlag84(std::size_t slot, bool value) {
    height_.setIntersectionSeen(slot, value);
}

// ---------------------------------------------------------------- the K45 host
RetailWorldVehicleAttributes::RetailWorldVehicleAttributes(const RetailWorldVehicleAttributesOwners &owners)
    : o(owners), registry(std::make_shared<RetailWorldVehicleAttributeOwners>()) {
    if (!o.terrain)
        throw std::invalid_argument("RetailWorldVehicleAttributes needs the PhysicAttributes terrain owner.");
}

std::unique_ptr<RetailVehiclePhysicAttributes>
RetailWorldVehicleAttributes::createPhysicAttributes(RetailVehicle &vehicle, int count, b2Body &body) {
    if (count <= 0)
        throw std::invalid_argument("PhysicAttributes(count, body) 0x31b29d with no PhysicInfo slot.");
    auto *terrain = o.terrain();
    if (!terrain)
        throw std::logic_error("PhysicAttributes(count, body) 0x31b29d before GS3DStuff::load step 6 built the "
                               "terrain context that holds s_PoolID / s_heightmap (native adaptation: the pool is "
                               "the shared RetailHeightTerrain's).");
    return std::make_unique<RetailWorldVehiclePhysicAttributes>(*terrain, o.world, static_cast<std::size_t>(count),
                                                                body, vehicle.ownerIdentity(), registry);
}

RetailHeightController &RetailWorldVehicleAttributes::heightController(RetailVehiclePhysicAttributes &attributes) {
    auto *own = dynamic_cast<RetailWorldVehiclePhysicAttributes *>(&attributes);
    if (!own)
        throw std::logic_error("Vehicle PhysicAttributes +24 that the K45 host did not build "
                               "(RetailVehicleHost::createPhysicAttributes).");
    return own->heightController();
}

bool RetailWorldVehicleAttributes::setCurrentJumpShape(RetailPhysicsOwnerState &owner, b2Shape &surface) {
    const auto found = registry->live.find(&owner);
    if (found == registry->live.end())
        return false;
    found->second->jumpController().setCurrentShape(surface); // PhysicAttributes::SetCurrentJumpShape 0x31ccf1
    return true;
}

// ---------------------------------------------------------------- GS3DStuff::update's vehicle vector
void RetailWorldEligibleVehicles::clear() { entries.clear(); }

void RetailWorldEligibleVehicles::append(RetailVehicle &vehicle) {
    auto identity = vehicle.weak_from_this();
    if (identity.expired())
        throw std::logic_error("GS3DStuff::update's vehicle vector takes GameObjectManager Vehicles (a Vehicle no "
                               "shared owner holds).");
    entries.push_back({&vehicle, std::move(identity)});
}

std::size_t RetailWorldEligibleVehicles::size() const { return entries.size(); }

RetailVehicle &RetailWorldEligibleVehicles::at(std::size_t index) const {
    const auto &entry = entries.at(index);
    if (entry.identity.expired())
        throw std::logic_error("GS3DStuff::update's vehicle vector holds a Vehicle that was destroyed (the original's "
                               "Vehicle* dangles).");
    return *entry.vehicle;
}

void RetailWorldEligibleVehicles::updateFrame(std::size_t index, std::int32_t elapsedMs) {
    RetailLevelObject &object = at(index);
    object.update(elapsedMs); // vt+0x6c
}

void RetailWorldEligibleVehicles::updatePhysics(std::size_t index, float seconds) { at(index).updatePhysic(seconds); }

void RetailWorldEligibleVehicles::synchronizePhysics(std::size_t index) { at(index).stepPhysic(); }
