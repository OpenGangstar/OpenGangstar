#include "world_host_controls_drive.h"

#include "retail_actor_scene.h"
#include "retail_audio.h"
#include "retail_player_object.h"
#include "retail_vehicle.h"
#include "world_host_hud.h"
#include "world_host_spawn.h"

#include <stdexcept>
#include <string>

// OG-214 (K26): see world_host_controls_drive.h. Each body is the original statement sequence over the native
// owner of its words; a callee without a native owner throws naming it.

// ---------------------------------------------------------------- the Vehicle of an identity
RetailVehicle &RetailWorldControlsDrive::vehicle(RetailControlObject id, const char *callee) {
    const auto word = o.vehicleWord(id); // 0 (the original NULL) and unknown identities throw
    auto *host = o.playerHost();
    if (!host)
        throw std::logic_error(std::string(callee) +
                               ": the K04 Player host (RetailPlayerObjectHost::vehicleObject) is not bound before "
                               "world-load step 9.");
    const auto seat = host->vehicleObject(word);
    if (!seat)
        throw std::logic_error(std::string(callee) + ": object word " + std::to_string(word.id()) +
                               " holds no Vehicle object.");
    return o.seats.vehicle(*seat);
}

// ---------------------------------------------------------------- CHudManager radio toggle
// CControlManager::enterCar 0x32d3ca / 0x32d42c: hud = Application +0x4c; (hud +0x68) +0x40 = toggled;
// (hud +0x6c) +0x54 &= ~1 (toggled) or |= 1 (OG-277: RetailHud::radioToggle / radio).
void RetailWorldControlsDrive::setRadioToggle(bool toggled) {
    hud("CControlManager::enterCar 0x32d3ca").setRadioToggle(toggled);
}

// CDrivingControlHandler::onEvent 0x32dd5a: `ldrb [(Application +0x4c) +0x68, #0x40]`.
bool RetailWorldControlsDrive::radioToggleToggled() {
    return hud("CDrivingControlHandler::onEvent 0x32dd5a").radioToggleToggled();
}

RetailWorldHud &RetailWorldControlsDrive::hud(const char *callee) {
    if (!o.hud)
        throw std::logic_error(std::string(callee) + ": Application +0x4c CHudManager (K11 RetailWorldHud) is not bound.");
    return o.hud();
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

// CDrivingControlHandler::handleAttackPressed 0x32d935 / handleAttackHeld 0x32d925: Vehicle::shoot(+8) 0x310909
// (OG-276: retailVehicleShoot, the K05 RetailWorldPlayerAttack::vehicleShoot owner) on the resolved Vehicle.
void RetailWorldControlsDrive::vehicleShoot(RetailControlObject id) {
    auto &v = vehicle(id, "Vehicle::shoot 0x310909");
    if (!o.vehicleShoot)
        throw std::logic_error("Vehicle::shoot 0x310909: its owner (K05 RetailWorldPlayerAttack::vehicleShoot) is not "
                               "bound.");
    o.vehicleShoot(v);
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

// CDrivingControlHandler::onEvent 0x32dce8..0x32dcf2: `movs r3, #0xff; lsls r3, #1; ldrb r3, [vehicle, r3]; cmp r3,
// #0; beq` (RetailVehicleState unknown510): any nonzero byte returns before the door tests.
bool retailDrivingExitBlocked(const RetailVehicle &vehicle) { return vehicle.state().airborneSound != 0; }

// CDrivingControlHandler::onEvent 0x32dcf6..0x32dd0e (left: `movs r3, #0x9e; lsls #1` +316) / 0x32e15e..0x32e176
// (right: `movs r3, #0xa0; lsls #1` +320): door vt+0xb8 getAbsolutePosition (no NULL test) into the stack vector,
// then LevelObject::canGoToPoint(vehicle, point) 0x318be5 (RetailVehicle::canGoToPoint: its GetPosition,
// Box2DUserInfo owner and PhysicAttributes (+24) index over its physics world, PhysicAttributes::s_world; NULL
// PhysicAttributes throws there).
bool retailDrivingDoorCanExit(RetailVehicle &vehicle, bool left) {
    const char *callee = left ? "CDrivingControlHandler::onEvent 0x32dcf6" : "CDrivingControlHandler::onEvent 0x32e15e";
    const RetailActorSceneNode *door = left ? vehicle.pooledScene().leftDoor : vehicle.pooledScene().rightDoor;
    if (!door)
        throw std::logic_error(std::string(callee) + ": Vehicle " + (left ? "+316 leftDoor" : "+320 rightDoor") +
                               " vt+0xb8 getAbsolutePosition of a NULL door (original NULL call).");
    const auto &m = door->absolute();
    return vehicle.canGoToPoint({m[12], m[13], m[14]});
}

bool RetailWorldControlsDrive::vehicleExitBlocked(RetailControlObject id) {
    return retailDrivingExitBlocked(vehicle(id, "CDrivingControlHandler::onEvent 0x32dcee (Vehicle +510)"));
}

bool RetailWorldControlsDrive::vehicleCanExit(RetailControlObject id, bool left) {
    return retailDrivingDoorCanExit(
        vehicle(id, left ? "CDrivingControlHandler::onEvent 0x32dcf6" : "CDrivingControlHandler::onEvent 0x32e15e"),
        left);
}

// ---------------------------------------------------------------- SoundManager
void RetailWorldControlsDrive::playRadio(std::int32_t station) { o.audio.playRadio(station); }
void RetailWorldControlsDrive::stopRadio() { o.audio.stopRadio(); }
void RetailWorldControlsDrive::nextRadioStation() { o.audio.nextRadioStation(); }
