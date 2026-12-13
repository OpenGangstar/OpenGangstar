#include "retail_player.h"

#include <string_view>

// Ported from src/game/ai/PlayerTest.cpp (matched) and the pure Vehicle accessors of
// src/game/vehicles/Vehicle.cpp (matched). Verified against original ARM execution:
// port/tests/retail_player.cpp (cases from port/build/reviews/OG-140/tools/og140_cases.py).

bool retailVehicleEnterAnimIsLow(std::string_view enterAnim)
{
    // Vehicle::isLowVehicle 0x308ef1: strcmp("car_enter_car_low", getEnterAnim()) == 0.
    return enterAnim == "car_enter_car_low";
}
bool retailVehicleIsLow(const RetailPlayerVehicleFields& vehicle) { return retailVehicleEnterAnimIsLow(vehicle.enterAnim); }
int32_t retailVehicleSeatedAnimation(const RetailPlayerVehicleFields& v) { return retailVehicleIsLow(v) ? 25 : 24; }   // 0x308f1d
int32_t retailVehicleLeftThrowAnimation(const RetailPlayerVehicleFields& v) { return retailVehicleIsLow(v) ? 28 : 26; } // 0x308f7d
int32_t retailVehicleLeftThrownAnimation(const RetailPlayerVehicleFields& v) { return retailVehicleIsLow(v) ? 32 : 30; } // 0x308f4d
int32_t retailVehicleLeftEjectAnimation(const RetailPlayerVehicleFields& v)
{
    // Vehicle::getLeftEjectAnimation 0x308fa5 calls isLowVehicle and returns 7 either way.
    (void)retailVehicleIsLow(v);
    return 7;
}

int32_t retailPlayerCarAnimation(std::string_view name, bool left)
{
    // PlayerTest::getCarAnimName 0x301101 (PlayerTest.cpp:49).
    if (name == "car_open_door") return left ? 22 : 23;
    if (name == "car_enter_car_low") return left ? 11 : 12;
    if (name == "car_enter_car_hi") return left ? 9 : 10;
    if (name == "car_close_door_from_inside_low") return left ? 3 : 4;
    if (name == "car_close_door_from_inside_hi") return left ? 1 : 2;
    if (name == "car_exit_low") return left ? 15 : 16;
    if (name == "car_exit_hi") return left ? 13 : 14;
    return -1;
}

RetailPlayerScriptState& RetailPlayer::scriptState()
{
    if (!script) throw std::logic_error("RetailPlayer needs the PlayerTest +312/+368 script state.");
    return *script;
}

RetailPlayerObjectWord RetailPlayer::require(RetailPlayerObjectWord object, const char* callee) const
{
    if (!object) throw RetailPlayerNullDereference(std::string("original null dereference: ") + callee);
    return object;
}

namespace {
bool isLeftDoor(RetailPlayerDoor door) { return door == RetailPlayerDoor::left; } // Vehicle::isLeftDoor 0x307e41
bool doorOpened(const RetailPlayerVehicleFields& v, bool left) // Vehicle::isDoorOpened 0x307e59
{
    return !(left ? v.leftDoorClosed : v.rightDoorClosed);
}
bool doorClosed(const RetailPlayerVehicleFields& v, bool left) { return left ? v.leftDoorClosed : v.rightDoorClosed; } // 0x307e79

void playDriverSound(RetailPlayerHost& host)
{
    // lrand48() % 3 picks sound 89, 81 or 70 (PlayerTest.cpp:710, :886).
    switch (static_cast<int32_t>(host.lrand48()) % 3) {
    case 0: host.playSound(89, false); break;
    case 1: host.playSound(81, false); break;
    case 2: host.playSound(70, false); break;
    default: break;
    }
}
}

void RetailPlayer::update(RetailPlayerHost& host)
{
    // PlayerTest::Update 0x304ec9 (PlayerTest.cpp:1913-1916).
    if (carState) updateCarInteraction(host);
    else if (!vehicleVisibleInCinematic) finishedStopDriving(host);
}

void RetailPlayer::updateCarInteraction(RetailPlayerHost& host)
{
    using namespace RetailPlayerCarState;
    switch (carState) {
    case atDoor: {
        host.lockControls();
        host.removeCollisions();
        const auto car = require(nearVehicle(), "PlayerTest::updateCarInteraction case 1 (+312)");
        host.immobilize(car);
        const auto fields = host.vehicleFields(car);
        const bool left = isLeftDoor(door);
        if (doorOpened(fields, left)) {
            carState = enter;
        } else {
            host.moveToDoor(car, door);
            host.setAnim(retailPlayerCarAnimation("car_open_door", left), false, false, false, 1.f);
            animationSpeed = fields.entryAnimationScale;
            host.setDoorVehicle(car);
            host.openDoor(car, left);
            carState = openingDoor;
        }
        break;
    }
    case openingDoor:
        break;
    case enter: {
        const auto car = require(nearVehicle(), "PlayerTest::updateCarInteraction case 3 (+312)");
        const auto fields = host.vehicleFields(car);
        host.setAnim(retailPlayerCarAnimation(fields.enterAnim, isLeftDoor(door)), false, true, false, 1.f);
        animationSpeed = fields.entryAnimationScale;
        carState = entering;
        break;
    }
    case movingOut:
        finishedStopDriving(host);
        break;
    case pullDriver: {
        const auto car = require(nearVehicle(), "PlayerTest::updateCarInteraction case 12 (+312)");
        const auto fields = host.vehicleFields(car);
        const auto driver = require(fields.driver, "PlayerTest::updateCarInteraction case 12 (Vehicle driver)");
        if (host.metatype(driver) == 48) host.raisePlayerEvent(8);
        if (isLeftDoor(door)) {
            host.setAnimation(RetailPlayerObjectWord{}, retailVehicleLeftThrowAnimation(fields), 1.f, false, true, false);
            host.setAnimation(driver, retailVehicleLeftThrownAnimation(fields), 1.f, false, true, false);
            playDriverSound(host);
            carState = throwingDriver;
        } else {
            host.setAnimation(RetailPlayerObjectWord{}, host.specificAnimation(165), 1.f, true, false, false);
            flags240 |= driverEjectFlag;
            carState = enter;
        }
        break;
    }
    case entered: {
        const bool cinematic = host.isInCinematic();
        host.enterCar(!cinematic);
        host.unlockControls();
        host.setAnimation(RetailPlayerObjectWord{}, -1, 1.f, false, false, false);
        carState = none;
        flags240 |= inVehicleFlag;
        const auto car = require(vehicle, "PlayerTest::updateCarInteraction case 5 (Character vehicle)");
        const RetailPlayerObjectWord seated = car;
        host.setVehicle(seated);
        vehicle = seated;
        host.setDriverToPlayer(seated);
        host.removeCollisions();
        if (host.vehicleFields(seated).immobilized) host.mobilize(seated);
        if (!host.weaponUsableFromVehicle()) host.switchHudWeapon();
        break;
    }
    case exitDoor: {
        const auto car = require(vehicle, "PlayerTest::updateCarInteraction case 6 (Character vehicle)");
        host.immobilize(car);
        const bool left = isLeftDoor(host.nearestDoor(car));
        if (!host.isInCinematic()) {
            host.cameraGoToSide(left);
            host.setTouchScreenInputs(false);
        }
        host.openDoorFromInside(car, left);
        const auto fields = host.vehicleFields(car);
        host.setAnimation(RetailPlayerObjectWord{}, retailPlayerCarAnimation(fields.exitAnim, left), fields.doorAnimationScale,
                          false, true, false);
        host.setTarget(!host.isInCinematic());
        carState = exiting;
        break;
    }
    case exiting:
        if (!host.isCurrentAnimation(15) && !host.isCurrentAnimation(13) && !host.isCurrentAnimation(16) &&
            !host.isCurrentAnimation(14))
            carState = movingOut;
        break;
    case jumpOut: {
        const auto car = require(vehicle, "PlayerTest::updateCarInteraction case 9 (Character vehicle)");
        host.moveToDoor(car, RetailPlayerDoor::left);
        host.syncBodyToPosition();
        if (!host.isInCinematic()) {
            host.cameraFollowPlayer();
            host.setTouchScreenInputs(false);
        }
        host.openDoorFromInside(car, true);
        host.faceAwayFromVehicleRight(car);
        host.setAnimation(RetailPlayerObjectWord{}, 7, host.vehicleFields(car).doorAnimationScale, false, true, false);
        host.setTarget(!host.isInCinematic());
        host.exitCar(true);
        carState = jumpingOut;
        break;
    }
    case jumpingOut:
        if (!host.isCurrentAnimation(7) && !host.isCurrentAnimation(8)) carState = jumpedOut;
        break;
    case thrownDone:
    case jumpedOut:
        finishedStopDriving(host);
        break;
    case throwingDriver:
        break;
    case thrownOut: {
        host.setTouchScreenInputs(false);
        const auto car = require(vehicle, "PlayerTest::updateCarInteraction case 14 (Character vehicle)");
        host.syncBodyToPosition();
        host.faceAwayFromVehicleRight(car);
        host.setAnimation(RetailPlayerObjectWord{}, 32, host.vehicleFields(car).doorAnimationScale, false, true, false);
        host.setTarget(!host.isInCinematic());
        carState = beingThrown;
        break;
    }
    case beingThrown:
        if (!host.isCurrentAnimation(30) && !host.isCurrentAnimation(31) && !host.isCurrentAnimation(32) &&
            !host.isCurrentAnimation(33))
            carState = thrownDone;
        break;
    default:
        break;
    }
}

void RetailPlayer::switchAnim(RetailPlayerHost& host)
{
    using namespace RetailPlayerCarState;
    // PlayerTest::switchAnim 0x303bb9 (PlayerTest.cpp:697). The combat/idle cases (54..212) run
    // through `combatCases` when it is bound (the canonical Player, OG-158); otherwise they stay
    // with the native Character.
    if (nextAnimation != -1) {
        host.setAnimation(RetailPlayerObjectWord{}, nextAnimation, 1.f, true, true, false);
        nextAnimation = -1;
        return;
    }
    if (host.switchCombatAnimation()) return;
    switch (currentAnimation) {
    case 1: case 2: case 3: case 4:
        if (flags240 & driverEjectFlag) {
            playDriverSound(host);
            const auto car = require(nearVehicle(), "PlayerTest::switchAnim case 1..4 (+312)");
            host.openDoorFromInside(car, true);
            const auto fields = host.vehicleFields(car);
            const auto driver = require(fields.driver, "PlayerTest::switchAnim case 1..4 (Vehicle driver)");
            host.setAnimation(driver, retailVehicleLeftEjectAnimation(fields), 1.f, false, true, false);
            flags240 &= ~driverEjectFlag;
            carState = throwingDriver;
        } else {
            carState = entered;
            // Vehicle::getSeatedAnimation -> isLowVehicle reads +312's enter anim (null: SIGSEGV).
            const auto car = require(nearVehicle(), "Vehicle::isLowVehicle (PlayerTest::switchAnim case 1..4, +312)");
            host.setAnimation(RetailPlayerObjectWord{}, retailVehicleSeatedAnimation(host.vehicleFields(car)), 1.f, false,
                              false, false);
        }
        break;
    case 9: case 10: case 11: case 12:
        if (nearVehicle()) {
            const RetailPlayerObjectWord car = nearVehicle();
            const auto fields = host.vehicleFields(car);
            bool left = isLeftDoor(door);
            if (!doorClosed(fields, left)) host.closeDoor(car, left);
            host.setAnim(retailPlayerCarAnimation(fields.closeDoorAnim, left), false, false, false, 1.f);
            animationSpeed = fields.doorAnimationScale;
            if (!host.isInCinematic()) {
                left = !left;
                if (doorOpened(host.vehicleFields(car), left)) host.closeDoor(car, left);
            }
        }
        break;
    case 13: case 15:
    case 14: case 16:
        carState = movingOut;
        host.alignRotationToSceneUp();
        host.setAnimation(RetailPlayerObjectWord{}, host.specificAnimation(165), 1.f, true, false, false);
        break;
    case 7: case 8:
        host.alignRotationToSceneUp();
        carState = jumpedOut;
        host.setAnimation(RetailPlayerObjectWord{}, -1, 1.f, false, false, false);
        break;
    case 30: case 31: case 32: case 33:
        carState = thrownDone;
        [[fallthrough]];
    case 17: case 18: case 19: case 20: case 21:
        host.setAnimation(RetailPlayerObjectWord{}, -1, 1.f, false, false, false);
        break;
    case 22: case 23: {
        // Vehicle::getDriver is the inline +0x2b8 read of +312 (null: SIGSEGV).
        const auto car = require(nearVehicle(), "PlayerTest::switchAnim case 22/23 (+312 getDriver)");
        if (host.vehicleFields(car).driver) {
            carState = pullDriver;
            break;
        }
        carState = enter;
        break;
    }
    case 26: case 28:
        carState = enter;
        break;
    case 54: case 58: case 63: case 96:
    case 190: case 193: case 198: case 204: case 207: case 212:
        if (combatCases) combatCases->switchAnimCombatCase(currentAnimation);
        break;
    default:
        break;
    }
    flags240 &= ~flag200;
}

void RetailPlayer::stopDriving(RetailPlayerHost& host, int32_t state, bool left)
{
    // PlayerTest::stopDriving 0x304701 (PlayerTest.cpp:1010).
    vehicleVisibleInCinematic = false;
    host.playSound(host.ambientSound(), true);
    if (host.areBlockingCommandsSkipped()) host.resetCollisions();
    else unknown260 = true;
    host.positionInVehicle(left);
    const auto car = require(vehicle, "PlayerTest::stopDriving (Character vehicle)");
    host.rotateSceneToVehicle(car);
    host.vehicleStopDriving(car);
    host.lockControls();
    host.showMesh();
    host.copyVehiclePhysicInfo(car);
    flags240 &= ~inVehicleFlag;
    if (host.vehicleSpeed(car) > 18.0f && state == RetailPlayerCarState::exitDoor) {
        host.openDoorFromInside(car, true);
        carState = RetailPlayerCarState::jumpOut;
    } else {
        carState = state;
    }
    host.raisePlayerEvent(10);
    host.playerDrives(RetailPlayerObjectWord{});
}

void RetailPlayer::finishedStopDriving(RetailPlayerHost& host)
{
    // PlayerTest::finishedStopDriving 0x301df9 (PlayerTest.cpp:413). +324 = 0.
    door = RetailPlayerDoor::none;
    if (!host.isInCinematic()) {
        if (carState == RetailPlayerCarState::thrownDone) host.cameraFollowPlayer();
        host.setTouchScreenInputs(true);
    }
    host.exitCar(!(flags240 & inVehicleFlag) && !host.isInCinematic());
    if (!host.isInCinematic()) host.unlockControls();
    host.showWeapon(true);
    if (vehicle && host.vehicleFields(vehicle).immobilized) host.mobilize(vehicle);
    host.setVehicle(RetailPlayerObjectWord{});
    vehicle.reset();
    vehicleVisibleInCinematic = true;
    carState = RetailPlayerCarState::none;
}

void RetailPlayer::initDriving(RetailPlayerHost& host, bool value)
{
    // PlayerTest::initDriving 0x301911 (PlayerTest.cpp:1976).
    unknown377 = value;
    if (host.isInCinematic() && value) return;
    host.setTarget(true);
    if (!moveToTarget()) {
        moveToTarget() = nearVehicle();
        if (host.isInCinematic()) return;
        host.cameraGoBehind(moveToTarget()); // +368 unchecked: NULL when +312 is NULL (0x3019aa)
        host.setTouchScreenInputs(false);
        return;
    }
    if (!host.isInCinematic()) host.setTouchScreenInputs(true);
    host.setAnim(host.specificAnimation(165), true, false, false, 1.f);
    host.justStoleCar(nearVehicle()); // justStoleCar 0x301759 returns on a null car
    moveToTarget().reset();
    nearVehicle().reset();
    flags240 &= ~moveToTargetFlag;
}

void RetailPlayer::startDriving(RetailPlayerHost& host)
{
    // PlayerTest::startDriving 0x303ab9 (PlayerTest.cpp:665).
    host.stopSound(host.ambientSound());
    host.setVehicle(nearVehicle());
    vehicle = nearVehicle();
    host.raisePlayerEvent(9);
    host.vehicleStartDriving(require(vehicle, "Vehicle::startDriving (Character vehicle)"));
    host.hideMesh();
    host.setTouchScreenInputs(true);
    host.playerDrives(nearVehicle());
}

void RetailPlayer::onTargetReached(RetailPlayerHost& host)
{
    // PlayerTest::onTargetReached 0x3017b1 (PlayerTest.cpp:480).
    combatMode = false;
    host.showWeapon(false);
    host.justStoleCar(moveToTarget());
    moveToTarget().reset();
    carState = RetailPlayerCarState::atDoor;
    flags240 &= ~moveToTargetFlag;
}

void RetailPlayer::moveIntoVehicle(RetailPlayerHost& host, RetailPlayerObjectWord target)
{
    // ScriptManager::moveObject 0x33f0f9, vehicle target (ScriptManager.cpp:1888-1895).
    if ((flags240 & inVehicleFlag) && vehicle) {
        stopDriving(host, RetailPlayerCarState::movingOut, true);
        finishedStopDriving(host);
    }
    host.setVehicle(target);
    vehicle = target;
    nearVehicle() = target;
    carState = RetailPlayerCarState::entered;
}

RetailPlayerObjectWord RetailPlayer::getVehicle(RetailPlayerHost& host) const
{
    // PlayerTest::getVehicle 0x301231 (PlayerTest.cpp:249): no vehicle in a cinematic while it is
    // hidden (+376 clear by stopDriving) unless blocking commands are skipped.
    if (host.isInCinematic() && !vehicleVisibleInCinematic && !host.areBlockingCommandsSkipped())
        return RetailPlayerObjectWord{};
    return vehicle;
}

void RetailPlayer::setNextAnimation(int32_t id)
{
    // Character::setNextAnimation(int, int, bool, bool, bool) 0x2f1f35 (Character.cpp:593).
    if (!(flags240 & 0x800u)) nextAnimation = id;
}

void RetailPlayer::resetPlayerTest(RetailPlayerHost& host)
{
    // PlayerTest::ResetPlayerTest 0x3013bd (PlayerTest.cpp:401); its bool argument is unused.
    host.storeFacingFromFront();
    host.setCameraOffset({0.f, 1.f, 0.f});
    host.setAnimation(RetailPlayerObjectWord{}, 165, 1.f, false, false, false);
    host.resetCollisions();
}

void RetailPlayer::teleportTo(RetailPlayerHost& host, const RetailPlayerTeleportTarget& destination)
{
    // PlayerTest::teleportTo 0x304895 (PlayerTest.cpp:1147). Verified against original ARM execution
    // (port/build/reviews/OG-179/tools/og179_oracle.py, the teleportCases table).
    if ((flags240 & inVehicleFlag) && getVehicle(host)) {
        stopDriving(host, RetailPlayerCarState::movingOut, true);
        // SavePrimaryInterface::getVehicle twice: the test, then the Vehicle vt+0x70 Stop call.
        if (getVehicle(host)) host.vehicleStop(require(getVehicle(host), "Vehicle::Stop (PlayerTest::getVehicle)"));
        host.setAnimation(RetailPlayerObjectWord{}, 165, 1.f, false, false, false);
        door = RetailPlayerDoor::none; // +324 = 0
        host.exitCar(!host.isInCinematic());
        host.showWeapon(true);
        host.setVehicle(RetailPlayerObjectWord{});
        vehicle.reset();
    }
    carState = RetailPlayerCarState::none;
    setNextAnimation(165);
    host.clearDoorVehicle();
    resetPlayerTest(host);
    host.hudWalking();
    host.setSceneRotation(destination.rotation);
    host.setPosition(destination.position);
    host.initPhysicAttributes(destination.material, destination.triangle, host.position());
}

void RetailPlayerDoorFeed::teleport(RetailPlayer& player, RetailPlayerHost& host,
                                    const RetailPlayerTeleportTarget& destination)
{
    // teleportTo leaves +372 = 0 and, from a seat, flag 0x400 and the vehicle clear: the player is on
    // foot. A vehicle it hid (+376 clear) is released by the next PlayerTest::Update
    // (finishedStopDriving), which the next frame runs.
    player.teleportTo(host, destination);
    fed = RetailPlayerDoorPhase::onFoot;
}

void RetailPlayerDoorFeed::frame(RetailPlayer& player, RetailPlayerHost& host, const RetailPlayerDoorObservation& observed)
{
    using Phase = RetailPlayerDoorPhase;
    const auto carRemoved = [&] {
        // The native car was removed (the playback was replaced): no original transition leaves a
        // car this way. The fields return to what PlayerTest::teleportTo 0x304895 leaves: +372 = 0,
        // +324 = 0, no vehicle, flag 0x400 clear, vehicleVisibleInCinematic set.
        player.carState = RetailPlayerCarState::none;
        player.door = RetailPlayerDoor::none;
        player.vehicle.reset();
        player.flags240 &= ~RetailPlayer::inVehicleFlag;
        player.vehicleVisibleInCinematic = true;
        fed = Phase::onFoot;
    };
    // OG-460: a car removed in the middle of a door interaction (+372 != 0) is gone before this frame's +372 dispatch,
    // which would otherwise act on it (updateCarInteraction case 6: Vehicle::immobilize on the removed car).
    // OG-462: this stands in for the original's disable of a car the player is leaving. A retry's rewind
    // (Script::rewind 0x3399f1) disables the car its script enabled unless the player is seated in it (flags240 &
    // 0x400, which PlayerTest::stopDriving 0x304701 clears at the exit press): Vehicle::disable (vt+0x78 at 0x339afa),
    // with PlayerTest::getVehicle still the car (0x310fd6), stores the MiniMap's player, then without the seat bit calls
    // CameraManager::enterMode(0, player, 0.3f, 0) (0x3110c0) and PlayerTest::setVehicle(NULL) (vt+0x10, 0x3110cc:
    // the vehicle word goes), and LevelObject::disable (0x311064) takes the car off the enabled lists. The port
    // removes the car (CityPlayback::rewindFailedAttempt) and this reset returns the player to foot; what the
    // original's +372 dispatch does next with the NULL word, and that camera call, are not ported (MISSIONS.md
    // "OG-462"). The retry press itself no longer removes the car.
    if (!observed.vehicle && fed != Phase::onFoot && player.carState != RetailPlayerCarState::none) carRemoved();
    // PlayerTest::Update: the +372 dispatch precedes updateAnim.
    player.update(host);
    if (!observed.vehicle && fed != Phase::onFoot) carRemoved();
    for (bool first = true; fed != observed.phase; first = false) {
        if (!first) player.update(host); // the next original frame
        step(player, host, observed);
    }
    // GS3DStuff::update (GS3DStuff.cpp:2641): checkVehicleProximity only while +372 == 0 and the
    // player is not in a vehicle; it stores the nearest car into +312, or 0.
    const bool inVehicle = (player.flags240 & RetailPlayer::inVehicleFlag) && player.vehicle;
    if (!inVehicle && player.carState == RetailPlayerCarState::none)
        player.nearVehicle() = observed.vehicleInProximity ? observed.vehicle : RetailPlayerObjectWord{};
}

void RetailPlayerDoorFeed::step(RetailPlayer& player, RetailPlayerHost& host, const RetailPlayerDoorObservation& observed)
{
    using Phase = RetailPlayerDoorPhase;
    using namespace RetailPlayerCarState;
    switch (fed) {
    case Phase::onFoot:
        // The enter press: COnFootControlHandler::handleEnterCarPressed -> initDriving(true) with
        // the car GS3DStuff stored into +312; the walk is not run, so onTargetReached and the
        // +372 = 1 dispatch (case 1: the open-door animation) follow.
        player.nearVehicle() = observed.vehicle;
        player.door = observed.door;
        player.initDriving(host, true);
        player.onTargetReached(host);
        player.updateCarInteraction(host);
        fed = Phase::opening;
        break;
    case Phase::opening:  // car_open_door ended
        player.switchAnim(host);
        fed = Phase::entering;
        break;
    case Phase::entering: // car_enter_car ended
        player.switchAnim(host);
        fed = Phase::closing;
        break;
    case Phase::closing:  // car_close_door_from_inside ended
        player.switchAnim(host);
        fed = Phase::seated;
        break;
    case Phase::seated:
        // The exit press (CDrivingControlHandler: stopDriving(6, left door clear)) unless the
        // exit already started through PlayerTest::stopDriving (a script's ActorGetOut).
        if (player.carState != exitDoor && player.carState != exiting)
            player.stopDriving(host, exitDoor, observed.door != RetailPlayerDoor::right);
        fed = Phase::exiting;
        break;
    case Phase::exiting:  // car_exit ended
        player.switchAnim(host);
        fed = Phase::onFoot;
        break;
    }
}
