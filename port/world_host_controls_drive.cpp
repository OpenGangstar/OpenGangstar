#include "world_host_controls_drive.h"

#include "retail_actor_scene.h"
#include "retail_audio.h"
#include "retail_player_object.h"
#include "retail_vehicle.h"
#include "world_host_spawn.h"

#include <stdexcept>
#include <string>

// OG-214 (K26): see world_host_controls_drive.h. Each body is the original statement sequence over the native
// owner of its words; a callee without a native owner throws naming it.

namespace {
[[noreturn]] void unported(const std::string &what) { throw std::logic_error(what); }
} // namespace

// ---------------------------------------------------------------- the Vehicle of an identity
RetailVehicle &RetailWorldControlsDrive::vehicle(RetailControlObject id, const char *callee) {
    const std::string &name = o.vehicleName(id); // 0 (the original NULL) and unknown identities throw
    auto *host = o.playerHost();
    if (!host)
        throw std::logic_error(std::string(callee) +
                               ": the K04 Player host (RetailPlayerObjectHost::vehicleObject) is not bound before "
                               "world-load step 9.");
    const auto seat = host->vehicleObject(name);
    if (!seat)
        throw std::logic_error(std::string(callee) + ": no Vehicle object is named \"" + name + "\".");
    return o.seats.vehicle(*seat);
}

// ---------------------------------------------------------------- CHudManager radio toggle
// CControlManager::enterCar 0x32d3ca / 0x32d42c: hud = Application +0x4c; (hud +0x68) +0x40 = toggled;
// (hud +0x6c) +0x54 &= ~1 (toggled) or |= 1. Neither object exists natively: throw before the first store.
void RetailWorldControlsDrive::setRadioToggle(bool) {
    unported("CControlManager::enterCar 0x32d3ca: CHudManager +0x68 ToggleButton (ToggleButton::ToggleButton "
             "0x32c385, toggled +0x40) and CHudManager +0x6c Radio (Radio::Radio 0x32a815, flags +0x54) have no "
             "native owner: the native RetailHud keeps +104 as a RetailHudElement and +108 as an external slot.");
}

// CDrivingControlHandler::onEvent 0x32dd5a: `ldrb [(Application +0x4c) +0x68, #0x40]`.
bool RetailWorldControlsDrive::radioToggleToggled() {
    unported("CDrivingControlHandler::onEvent 0x32dd5a: CHudManager +0x68 ToggleButton (ToggleButton::ToggleButton "
             "0x32c385, toggled +0x40) has no native owner: the native RetailHud keeps +104 as a RetailHudElement.");
}

// ---------------------------------------------------------------- Vehicle words
// CControlManager::enterCar 0x32d3b4..0x32d3c8: getVehicle() +344 & 0x800000.
bool RetailWorldControlsDrive::vehicleRadioOn(RetailControlObject id) {
    return (vehicle(id, "CControlManager::enterCar 0x32d3be").driveFlags() & 0x800000u) != 0;
}

// CDrivingControlHandler::onEvent 0x32dd7e (orr 0x800000) / 0x32e146 (and 0xff7fffff) on getVehicle() +344.
void RetailWorldControlsDrive::setVehicleRadioOn(RetailControlObject id, bool on) {
    auto &flags = vehicle(id, on ? "CDrivingControlHandler::onEvent 0x32dd7e" : "CDrivingControlHandler::onEvent 0x32e146")
                      .aiFlags();
    if (on)
        flags |= 0x800000u;
    else
        flags &= 0xff7fffffu;
}

void RetailWorldControlsDrive::vehicleAccelerate(RetailControlObject id, float amount) {
    vehicle(id, "Vehicle::accelerate 0x307d31").accelerate(amount);
}

void RetailWorldControlsDrive::vehicleBrake(RetailControlObject id, float amount) {
    vehicle(id, "Vehicle::brake 0x307d49").brake(amount);
}

// Vehicle::turn(bool, float) 0x307d61: +336 byte = the event's +8 bool, +340 = amount, +344 |= 4.
void RetailWorldControlsDrive::vehicleTurn(RetailControlObject id, bool positive, float amount) {
    vehicle(id, "Vehicle::turn 0x307d61").turn(positive, amount);
}

// CDrivingControlHandler::handleAttackPressed 0x32d935 / handleAttackHeld 0x32d925: Vehicle::shoot(+8).
void RetailWorldControlsDrive::vehicleShoot(RetailControlObject id) {
    vehicle(id, "Vehicle::shoot 0x310909");
    unported("Vehicle::shoot 0x310909 is unported (its driver Weapon, Lock::getInstance 0x2fd1cd and the bullet / "
             "rocket paths have no native Vehicle owner).");
}

// `str value, [vehicle, #984 + 4 * index]` (releaseKeyboardKeys 0x32d8c6 / 0x32d8ce, the keyboard cases of
// onEvent): RetailVehicleState::scriptedControls[index], the words Vehicle::Update applies.
void RetailWorldControlsDrive::setVehicleControl(RetailControlObject id, std::int32_t index, float value) {
    if (index < 0 || index > 2)
        throw std::out_of_range("CDrivingControlHandler: Vehicle +984 + 4 * " + std::to_string(index) +
                                " is outside +984 / +988 / +992 (no original store).");
    auto &v = vehicle(id, "CDrivingControlHandler (Vehicle +984 / +988 / +992)");
    auto controls = v.state().scriptedControls;
    controls[static_cast<std::size_t>(index)] = value;
    v.setScriptedControls(controls[0], controls[1], controls[2]);
}

// CDrivingControlHandler::onEvent 0x32dce8: `ldrb [vehicle, #510]` (RetailVehicleState unknown510).
bool RetailWorldControlsDrive::vehicleExitBlocked(RetailControlObject id) {
    return vehicle(id, "CDrivingControlHandler::onEvent 0x32dcee (Vehicle +510)").state().airborneSound != 0;
}

// CDrivingControlHandler::onEvent 0x32dcf6 (left) / 0x32e15e (right): (vehicle +316 / +320) vt+0xb8
// getAbsolutePosition (no NULL test), then LevelObject::canGoToPoint(point) 0x318be5 on the Vehicle
// (RetailVehicle::canGoToPoint: its GetPosition, Box2DUserInfo owner and PhysicAttributes (+24) index over its
// physics world, PhysicAttributes::s_world; NULL PhysicAttributes throws there).
bool RetailWorldControlsDrive::vehicleCanExit(RetailControlObject id, bool left) {
    const char *callee = left ? "CDrivingControlHandler::onEvent 0x32dcf6" : "CDrivingControlHandler::onEvent 0x32e15e";
    auto &v = vehicle(id, callee);
    const RetailActorSceneNode *door = left ? v.pooledScene().leftDoor : v.pooledScene().rightDoor;
    if (!door)
        throw std::logic_error(std::string(callee) + ": Vehicle " + (left ? "+316 leftDoor" : "+320 rightDoor") +
                               " vt+0xb8 getAbsolutePosition of a NULL door (original NULL call).");
    const auto &m = door->absolute();
    return v.canGoToPoint({m[12], m[13], m[14]});
}

// ---------------------------------------------------------------- SoundManager
void RetailWorldControlsDrive::playRadio(std::int32_t station) { o.audio.playRadio(station); }
void RetailWorldControlsDrive::stopRadio() { o.audio.stopRadio(); }
void RetailWorldControlsDrive::nextRadioStation() { o.audio.nextRadioStation(); }
