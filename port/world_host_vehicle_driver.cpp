#include "world_host_vehicle_driver.h"

#include "retail_character.h"
#include "retail_game_object_manager.h"
#include "retail_npc.h"
#include "retail_vehicle.h"
#include "world_host_ai.h"

#include <stdexcept>

namespace {
RetailCharacter *driverCharacter(const RetailVehicle &vehicle) {
    auto *driver = const_cast<RetailLevelObject *>(vehicle.driverObject());
    if (!driver)
        return nullptr;
    auto *character = dynamic_cast<RetailCharacter *>(driver);
    if (!character)
        throw std::logic_error("Vehicle +696 holds an object that is not a Character.");
    return character;
}

// Character +188 as the Vehicle it names (the original holds the Vehicle*).
RetailVehicle *seatOf(RetailCharacter &character) {
    const auto held = character.getVehicle();
    if (!held)
        return nullptr;
    auto *seat = dynamic_cast<RetailNpcVehicle *>(held.get());
    auto *vehicle = seat ? dynamic_cast<RetailVehicle *>(&seat->levelObject()) : nullptr;
    if (!vehicle)
        throw std::logic_error("Character +188 holds a seat that names no Vehicle.");
    return vehicle;
}
} // namespace

RetailLevelObject *retailVehicleSeatedDriver(const RetailVehicle &vehicle) {
    auto *driver = driverCharacter(vehicle);
    if (!driver || driver->isPlayer() || seatOf(*driver) == &vehicle)
        return driver;
    return nullptr;
}

bool retailVehicleReleaseAbsentDriver(RetailVehicle &vehicle) {
    if (!vehicle.driverObject() || retailVehicleSeatedDriver(vehicle))
        return false;
    retailVehicleSetDriver(vehicle, nullptr); // Vehicle::setDriver 0x308e49
    return true;
}

RetailVehicle *retailCharacterSeatVehicle(RetailLevelObject &object) {
    auto *character = dynamic_cast<RetailCharacter *>(&object);
    return character && !character->isPlayer() ? seatOf(*character) : nullptr;
}

void retailDespawnReleaseDrivers(RetailLevelObject &object, RetailVehicle *seat, RetailGameObjectManagerLists &lists) {
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object)) {
        retailVehicleReleaseAbsentDriver(*vehicle);
        return;
    }
    if (!dynamic_cast<RetailCharacter *>(&object))
        return;
    const auto release = [&](RetailVehicle &vehicle) {
        if (vehicle.driverObject() == &object)
            retailVehicleSetDriver(vehicle, nullptr);
    };
    if (seat)
        release(*seat);
    for (std::int32_t list = 0; list < 3; ++list)
        for (auto *entity = lists.first(list); entity; entity = entity->next())
            if (auto *vehicle = dynamic_cast<RetailVehicle *>(entity))
                release(*vehicle);
}
