#include "retail_player.h"

#include "retail_animation.h"

#include <algorithm>
#include <cmath>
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

// OG-594: the callees a host has not bound yet (retail_player.h).
namespace {
[[noreturn]] void unboundPlayerCallee(const char* callee)
{
    throw std::logic_error(std::string("unbound host: ") + callee + " (RetailPlayerHost)");
}
}
void RetailPlayerHost::raiseNpcVehicleEvent(int32_t, RetailPlayerObjectWord)
{
    unboundPlayerCallee("EventManager::raise(EvNPCVehicle) 0x35494d");
}
bool RetailPlayerHost::vehicleIsDead(RetailPlayerObjectWord) { unboundPlayerCallee("Vehicle::isDead 0x307b71 (vt+0x54)"); }
void RetailPlayerHost::stop() { unboundPlayerCallee("PlayerTest::Stop 0x301a3d (vt+0xc)"); }
std::array<float, 3> RetailPlayerHost::doorPosition(RetailPlayerObjectWord, RetailPlayerDoor)
{
    unboundPlayerCallee("ISceneNode::getAbsolutePosition of Vehicle +316 / +320 (vt+0xb8)");
}
bool RetailPlayerHost::isDoorClear(RetailPlayerObjectWord, bool) { unboundPlayerCallee("Vehicle::isDoorClear 0x30a731"); }
std::array<float, 3> RetailPlayerHost::doorFront(RetailPlayerObjectWord, RetailPlayerDoor)
{
    unboundPlayerCallee("ISceneNode::getAbsoluteTransformation of Vehicle +316 / +320 (vt+0x38)");
}
void RetailPlayerHost::setDestination(const std::array<float, 3>&) { unboundPlayerCallee("Character destination store (PlayerTest +0x60)"); }
std::array<float, 3> RetailPlayerHost::adjustedDestination()
{
    unboundPlayerCallee("Character adjustedDestination read (PlayerTest +0x6c)");
}
bool RetailPlayerHost::orientTowards(const std::array<float, 3>&) { unboundPlayerCallee("PlayerTest::orientTowards 0x302241"); }
// OG-603: the Update block's PlayerTest::moveTo call; the default is the one body over this host.
bool RetailPlayerHost::runMoveTo(RetailPlayer& player, RetailPlayerObjectWord vehicle)
{
    return player.moveTo(*this, vehicle);
}

RetailPlayerOrientTurn retailPlayerOrientTurn(const std::array<float, 3>& right, const std::array<float, 3>& direction,
                                              float unknown336)
{
    // PlayerTest::orientTowards 0x302241: GetRight . direction.normalize(), one float operation per statement (the
    // softfloat sequence: fmul, fmul, fadd, fmul, fadd).
    RetailPlayerOrientTurn turn;
    const float xx = right[0] * direction[0];
    const float yy = right[1] * direction[1];
    float dot = xx + yy;
    const float zz = right[2] * direction[2];
    dot = dot + zz;
    const float rate = 700.0f * unknown336; // 0x3022a6
    const float degrees = dot * rate;       // 0x3022b0
    turn.dot = dot;
    turn.angle = degrees * -0.0174532924f;      // -DEGTORAD (0xbc8efa35)
    turn.aligned = dot < 0.01f && dot > -0.01f; // 0x302312..0x302338: 0x3c23d70a / 0xbc23d70a
    return turn;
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
    // OG-700, a deliberate deviation: the end of a dying Player's death clip beats a clip that waits behind it. The
    // original (0x303bce) plays the waiting clip and never reaches the death clip's end (switchCombatAnimation 0x2f517d,
    // 0x2000 to 0x4000), so the Player who died at a car's door gets in and stays there dead, with no failure.
    if ((flags240 & dyingFlag) && isDeathClip(currentAnimation)) nextAnimation = -1;
    if (nextAnimation != -1) {
        host.setAnimation(RetailPlayerObjectWord{}, nextAnimation, 1.f, true, true, false);
        nextAnimation = -1;
        return;
    }
    if (host.switchCombatAnimation()) return;
    switch (currentAnimation) {
    case 1: case 2: case 3: case 4:
        // OG-710, a deliberate deviation (VEHICLE.md "OG-710"): a driver who was despawned while the Player climbed in from
        // the right (case 12) is no longer in Vehicle +696, and nobody is left to push out. The Player sits down.
        if ((flags240 & driverEjectFlag) && nearVehicle() && !host.vehicleFields(nearVehicle()).driver)
            flags240 &= ~driverEjectFlag;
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
    // OG-708, a deliberate deviation: a car interaction (+372) without a vehicle has nothing to leave, and is over. Vehicle::
    // disable 0x311082 takes the car away while the Player gets out (+372 7, 8, 10, 11, 15, 16), and the script's next
    // command can end a checkpoint (stopDriving(7)); ActorGetOut can meet a Player who has not sat down yet. The original
    // dereferences NULL in positionInVehicle 0x2f4a79. The clip of the interaction goes too: its end (switchAnim) reads the
    // car. A dying Player keeps his death clip.
    if (!vehicle && carState != RetailPlayerCarState::none) {
        const bool gettingIn = (carState >= RetailPlayerCarState::atDoor && carState <= RetailPlayerCarState::entered) ||
                               carState == RetailPlayerCarState::pullDriver || carState == RetailPlayerCarState::throwingDriver;
        flags240 &= ~driverEjectFlag;
        finishedStopDriving(host);
        const auto car = nearVehicle();
        if (gettingIn && car && host.vehicleFields(car).immobilized) host.mobilize(car); // case 1 immobilized it
        if (!(flags240 & (dyingFlag | deadFlag))) {
            host.setAnimation(RetailPlayerObjectWord{}, -1, 1.f, false, false, false); // -1 is always accepted
            host.setAnimation(RetailPlayerObjectWord{}, host.specificAnimation(165), 1.f, true, false, false);
        }
        host.resetCollisions();
        return;
    }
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
    // ScriptManager::moveObject 0x33f0f9, vehicle target (ScriptManager.cpp:1888-1895); 0x33f1ca is vt+0xbc getVehicle.
    if ((flags240 & inVehicleFlag) && getVehicle(host)) {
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
    if (!(flags240 & meshHiddenFlag)) nextAnimation = id;
}

bool RetailPlayer::vehicleDisabled(RetailPlayerHost& host, RetailPlayerObjectWord car)
{
    // Vehicle::disable 0x310fa9, after LevelObject::isEnabled (0x310fb6) and the +344 bit-25 tagForKill (0x31107c):
    // the PlayerTest statements, in order.
    bool cameraToPlayer = false;
    if (car && getVehicle(host) == car) { // PlayerTest::GetPlayer()->vt+0x1c getVehicle (0x310fd2 / 0x310fd6)
        // Application +0x4c (CHudManager) +0x88 (the MiniMap) +0x44 = the player (0x3110a8): the caller's (CityRender
        // derives the MiniMap's followed object from the occupancy each frame).
        if ((flags240 & inVehicleFlag) && vehicle) { // 0x3110ae, Character vt+0xbc getVehicle (0x3110f0)
            stopDriving(host, RetailPlayerCarState::movingOut, true);              // 0x3110fc
            host.setAnimation(RetailPlayerObjectWord{}, 165, 1.f, false, false, false); // Character vt+0xa0 (0x311114)
            host.hudWalking();                                                     // CHudManager::walking 0x31111c
            host.exitCar(true);                                                    // CControlManager::exitCar 0x311128
        } else {
            cameraToPlayer = true; // CameraManager::enterMode(0, player + 4, 0.3f, 0) (0x3110c0): the caller's
        }
        host.setVehicle(RetailPlayerObjectWord{}); // vt+0x10 PlayerTest::setVehicle(NULL) (0x3110cc): returns at 0x301f16
        vehicle.reset();                           // Character::setVehicle(NULL) 0x2f14ad (0x301f10)
    }
    // 0x310fd8..0x310ffe, whether or not the player held it: +0xc8 == car -> 0 (no port field); +0x108 (the lock
    // target) == car -> Character vt+0xdc(0) and _SetTarget(NULL, true) (the port's lock targets are never cars);
    // +0x170 (+368) and +0x138 (+312) == car -> 0. +372 (carState) is not touched.
    if (script && car) {
        if (moveToTarget() == car) moveToTarget().reset(); // 0x31108e
        if (nearVehicle() == car) nearVehicle().reset();   // 0x311082
    }
    return cameraToPlayer;
}

void RetailPlayer::initMoveTo(RetailPlayerObjectWord target)
{
    // PlayerTest::initMoveTo 0x300dc1 (PlayerTest.cpp:182): +368 = vehicle, nothing else.
    moveToTarget() = target;
}

void RetailPlayer::stopMoving(RetailPlayerHost& host, bool fast)
{
    retailPlayerStopMoving(flags240, fast, [&](int32_t request) { return host.specificAnimation(request); },
                           [&](int32_t id, bool loop, bool rootMotion, bool mirror, float speed) {
                               host.setAnim(id, loop, rootMotion, mirror, speed);
                           });
}

uint32_t retailPlayerMovementMode(uint32_t flags240, uint32_t mode)
{
    return static_cast<uint32_t>(static_cast<int32_t>(flags240) >> 8) << 8 | mode;
}

void retailPlayerStopMoving(uint32_t& flags240, bool fast, const std::function<int32_t(int32_t)>& specific,
                            const std::function<void(int32_t, bool, bool, bool, float)>& setAnim)
{
    // PlayerTest::stopMoving 0x3019c9 (PlayerTest.cpp:539).
    const float speed = fast ? 2.f : 1.f; // 0x40000000 / 0x3f800000
    if (flags240 & 4u)                    // lsls #29; bmi
        setAnim(specific(198), false, true, false, speed);
    else if (flags240 & 2u)               // lsls #30; bmi
        setAnim(specific(212), false, true, false, speed);
    // 0x3019e0: +0xf0 re-read after setAnim, asrs #8, lsls #8, orrs 1 (Character::Stop's mode update).
    flags240 = retailPlayerMovementMode(flags240, 1u);
}

void retailPlayerSetAnim(int32_t id, bool loop, bool rootMotion, bool directional, float speed,
                         const RetailPlayerSetAnimation& setAnimation,
                         const std::function<std::optional<std::array<float, 3>>()>& rootPosition,
                         std::array<float, 3>& cachedRoot)
{
    if (!setAnimation(id, speed, loop, rootMotion, directional)) return; // 0x3018ec..0x3018f0
    const auto root = rootPosition(); // +0xac, 0x3018f4..0x301900
    if (!root) return;
    cachedRoot[0] = (*root)[0]; // 0x301906
    cachedRoot[1] = (*root)[1]; // 0x301908
}

void retailCharacterStop(uint32_t& flags240, const RetailPlayerSpecificAnimation& specific,
                         const RetailPlayerSetAnimation& setAnimation)
{
    // LevelObject::Stop 0x316839 is an empty body.
    flags240 = retailPlayerMovementMode(flags240, 1u); // 0x2f1d42..0x2f1d56
    setAnimation(specific(212), 1.f, false, false, false);
}

void retailPlayerSwitchAnimToIdle(int32_t endedAnimation, bool combatMode, bool targetLocked,
                                  const RetailPlayerSpecificAnimation& specific,
                                  const RetailPlayerSetAnimation& setAnimation, const std::function<void(float)>& ready)
{
    // PlayerTest.cpp:791-810; the jump table's words at 0x303f34.
    switch (endedAnimation) {
    case 54: case 58: case 63: case 96: // 0x303dcc: ready alone in combat, else the idle alone
        if (combatMode) ready(1.f);
        else setAnimation(specific(165), 1.f, true, false, false);
        return;
    case 190: case 193: case 198: case 204: case 207: case 212: // 0x303eee: the idle, then ready
        setAnimation(specific(165), 1.f, true, false, false);
        if (combatMode || targetLocked) ready(1.f); // 0x303f0c..0x303f26
        return;
    default:
        throw std::logic_error("PlayerTest::switchAnim 0x303bb9 has no idle case for animation " +
                               std::to_string(endedAnimation) + ".");
    }
}

void retailPlayerRespawnAnimation(const RetailPlayerSetAnimation& setAnimation, int32_t& nextAnimation)
{
    setAnimation(-1, 1.f, false, false, false);  // 0x304bbc
    setAnimation(165, 1.f, false, false, false); // 0x304bd0, the id as given (no getSpecificAnimation)
    nextAnimation = -1;                          // 0x304bd6
}

namespace {
using MoveVector = RetailPlayerMoveHost::Vector;
MoveVector moveScale(const MoveVector& v, float s) { return {v[0] * s, v[1] * s, v[2] * s}; }
// +308's step (0x3028b0 / 0x302cf0 / 0x302d80 / 0x302e46): + 100 below the limit, the limit above it.
void moveWeight(float& weight, float limit)
{
    if (weight < limit)
        weight += 100.f;
    else if (weight > limit)
        weight = limit;
}
} // namespace

bool retailPlayerMove(RetailPlayerMoveHost& host, float direction, float magnitude)
{
    // PlayerTest::move 0x3026b9 (PlayerTest.cpp:1740; ARM: port/build/reviews/OG-622/arm/PlayerTest_move_0x3026b9.txt).
    if (!retailAnimationCanBeInterrupted(host.currentAnimation())) return false; // 1..23, 86, 164, 175
    if (host.carState() == 14 || host.carState() == 15) return false;
    host.unknown357() = false; // 0x3026fe
    const float multiplier = static_cast<float>(host.speedMultiplier());
    const float walkLimit = multiplier * 0.5f;
    if (host.groundIsWater()) {
        // irr::core::clamp(magnitude, 0, walkLimit) = min_(max_(magnitude, 0), walkLimit), 0x302c52..0x302c7a: whatever is
        // not below the limit becomes the limit (an unordered value too, and 0 over a negative limit).
        const float raised = magnitude < 0.f ? 0.f : magnitude;
        magnitude = raised < walkLimit ? raised : walkLimit;
    }
    const bool walk = magnitude <= walkLimit;
    // +0x94: the rate of the clip on the clock from here on. A setAnim that changes the clip stores speed * multiplier
    // over it (0x2f1e20), so a start clip's and a loop's first frame play at 1 and the loop then follows the stick.
    const float low = multiplier * (walk ? 0.3f : 0.75000006f), high = multiplier * (walk ? 2.5f : 1.25f);
    host.setAnimationRate(magnitude * (high - low) + low);
    auto& flags = host.flags240();
    // One clip choice for both halves: `mirror` (+150, the root motion along the stored direction) and the back clips are
    // the locked half's. The mode byte is stored after setAnim (0x302c4a / 0x302ce8 / 0x302d50) with bit 0x200, the start
    // clip's, which switchAnim's tail 0x303cac clears at that clip's end: the loop follows on the next move.
    const auto select = [&](bool forward, bool mirror) {
        const uint32_t held = flags;
        const auto start = [&](int32_t id, uint32_t mode) {
            host.setAnim(id, false, true, mirror, 1.f);
            flags = retailPlayerMovementMode(flags, mode);
            host.playCurAnimFromStart();
        };
        if (walk) {
            if (!(held & 2u))
                start(!forward ? 150 : host.specificAnimation(held & 4u ? 200 : 180), 0x202u);
            else if (!(held & 0x200u))
                host.setAnim(forward ? host.specificAnimation(202) : host.weaponIsRocket() ? 155 : 154, true, true,
                             mirror, 1.f);
            moveWeight(host.unknown308(), 200.f);
        } else {
            if (!(held & 4u))
                start(!forward ? (held & 2u ? 156 : 173) : host.specificAnimation(held & 2u ? 0 : 179), 0x204u);
            else if (!(held & 0x200u))
                host.setAnim(forward ? host.specificAnimation(188) : host.weaponIsRocket() ? 149 : 148, true, true,
                             mirror, 1.f);
            moveWeight(host.unknown308(), 625.f);
        }
    };
    const auto aimed = host.targetLocked() ? host.targetPosition() : std::nullopt; // 0x302766..0x302780
    if (aimed) {
        const auto from = host.position();
        const auto aim = host.normalize({(*aimed)[0] - from[0], (*aimed)[1] - from[1], (*aimed)[2] - from[2]});
        const auto before = host.front();
        const float frontAngle = std::atan2(before[1], before[0]);
        const float aimAngle = std::atan2(aim[1], aim[0]);
        host.turnNode(frontAngle - aimAngle);
        const auto front = host.front();
        const auto right = host.right();
        select(std::fabs(direction) < 1.5707964f, true);
        const float angle = -direction;
        // 0x3028f8..0x302906: GetPosition and +0x108 with its GetPosition, read again after setAnim.
        const auto position = host.position();
        const auto target = host.targetPosition();
        if (!target) throw std::logic_error("PlayerTest::move 0x302902: the locked target +0x108 is NULL after setAnim.");
        const MoveVector offset{position[0] - (*target)[0], position[1] - (*target)[1], position[2] - (*target)[2]};
        const float distance = static_cast<float>(
            std::sqrt(static_cast<double>((offset[0] * offset[0] + offset[1] * offset[1]) + offset[2] * offset[2])));
        const auto strafe = moveScale(right, std::sin(angle));
        if (!(distance >= 100.f) && !(std::cos(angle) < 0.f)) {
            host.facing() = strafe; // 0x302eee: within 100 cm of the target only sideways or back
            return true;
        }
        const auto ahead = moveScale(front, std::cos(angle));
        host.facing() = {ahead[0] + strafe[0], ahead[1] + strafe[1], ahead[2] + strafe[2]};
        return true;
    }
    const auto toCamera = host.normalize(host.moveBasis());
    // up (0, 0, 1) x toCamera.
    const auto side = host.normalize({0.f * toCamera[2] - 1.f * toCamera[1], 1.f * toCamera[0] - 0.f * toCamera[2],
                                      0.f * toCamera[1] - 0.f * toCamera[0]});
    const auto heading = host.turnedFront(direction);
    const float dot = side[0] * heading[0] + side[1] * heading[1] + side[2] * heading[2];
    float turn; // degrees, 0x302b9e..0x302bb4 / 0x302c8e..0x302ca4 / 0x302d5a..0x302d76
    if (dot > 0.1f)
        turn = (dot - 0.1f) * -90.f * magnitude;
    else if (dot < -0.1f)
        turn = (dot + 0.1f) * -90.f * magnitude;
    else
        turn = dot * (-700.f * magnitude * host.unknown336());
    host.turnNode(turn * -0.017453292519943295f);
    select(true, false);
    // 0x302d9e..0x302e3c.
    const auto front = host.front();
    const auto delta = moveScale(moveScale({-front[0], -front[1], -front[2]}, host.unknown308() / 600.f),
                                 host.unknown336());
    auto& offset = host.cameraOffset();
    offset = host.normalize({offset[0] + delta[0], offset[1] + delta[1], offset[2] + delta[2]});
    host.facing() = front;
    return true;
}

void RetailPlayer::stopMovingTo(RetailPlayerHost& host)
{
    // ~Vehicle 0x311674..0x31168e, reached when GetPlayer()->+368 == this (0x3114ee).
    initMoveTo(RetailPlayerObjectWord{}); // 0x311678
    stopMoving(host, false);              // 0x311680
    flags240 &= ~moveToTargetFlag;        // 0x311684..0x31168c: & 0xffffefff
}

namespace {
// irr::core::vector3d<float>(x - door.X, y - door.Y, 0.0f).getLength() as PlayerTest::moveTo computes it
// (0x3023c0..0x3023f8): (dx * dx + dy * dy) + 0.0f (the literal 0 at 0x3025b8, the Z term), then sqrt in double. The
// caller narrows the double (__aeabi_d2f) where the original does. Each float operation is its own statement: no
// contraction into a fused multiply-add.
double moveToDoorLength(const std::array<float, 3>& position, const std::array<float, 3>& door)
{
    const float dx = position[0] - door[0]; // __aeabi_fsub (X)
    const float dy = position[1] - door[1]; // __aeabi_fsub (Y)
    const float xx = dx * dx;
    const float yy = dy * dy;
    const float planar = xx + yy;
    const float squared = planar + 0.f;
    return std::sqrt(static_cast<double>(squared)); // __aeabi_f2d, sqrt
}
}

bool RetailPlayer::moveTo(RetailPlayerHost& host, RetailPlayerObjectWord car)
{
    // PlayerTest::moveTo 0x302361 (PlayerTest.cpp:1073).
    const auto position = host.position(); // 0x302384 vt+0x30 GetPosition (this + 4)
    require(car, "PlayerTest::moveTo 0x302390 (Vehicle +316 of the NULL Vehicle&)");
    const auto left = host.doorPosition(car, RetailPlayerDoor::left);   // 0x3023ae +316 vt+0xb8
    const auto right = host.doorPosition(car, RetailPlayerDoor::right); // 0x3023be +320 vt+0xb8
    const float leftDistance = static_cast<float>(moveToDoorLength(position, left)); // 0x3023fc d2f
    const double rightLength = moveToDoorLength(position, right);                    // 0x30243a: kept in double
    const bool rightClear = host.isDoorClear(car, false); // 0x302448 isDoorClear(false, +184)
    const bool leftClear = host.isDoorClear(car, true);   // 0x302454 isDoorClear(true, +184)
    float distance;
    if (rightClear && (leftDistance > static_cast<float>(rightLength) || !leftClear)) { // 0x302462 d2f, fcmpgt
        door = RetailPlayerDoor::right; // +324 = +320 (0x30247c / 0x3025a4)
        distance = static_cast<float>(rightLength);
    } else if (leftClear) {
        door = RetailPlayerDoor::left; // +324 = +316 (0x30251e)
        distance = leftDistance;
    } else {
        initDriving(host, true); // 0x3025ac
        return false;
    }
    if (distance <= 30.f) { // __aeabi_fcmple(distance, 30.0f) (0x302482 / 0x302524)
        // 0x30252e..0x30254e: +324 vt+0x38 getAbsoluteTransformation, CMatrix4(m, EM4CONST_COPY); elements 4, 5, 6.
        const auto front = host.doorFront(car, door);
        host.setAnim(host.specificAnimation(165), true, true, false, 1.f); // 0x30255c, 0x30256e
        // 0x302578..0x302584: each element + 0x80000000 (the sign flipped), orientTowards' result returned.
        return host.orientTowards({-front[0], -front[1], -front[2]});
    }
    host.setAnim(host.specificAnimation(188), true, true, false, 1.f); // 0x302490, 0x3024a2 (mirror: fcmple's 0)
    host.setDestination(host.doorPosition(car, door)); // 0x3024b4 +324 vt+0xb8, stored at +0x60..+0x68
    const auto current = host.position();              // 0x3024ca
    const auto target = host.adjustedDestination();    // +0x6c..+0x74 (0x3024cc..0x3024e0)
    host.orientTowards({current[0] - target[0], current[1] - target[1], current[2] - target[2]}); // 0x3024f6
    host.storeFacingFromFront(); // 0x302502 vt+0x3c GetFront, stored at +0x3c..+0x44
    return false;
}

void RetailPlayer::onTargetCancelled(RetailPlayerHost& host)
{
    // PlayerTest::onTargetCancelled 0x301569 (PlayerTest.cpp:307).
    host.stop();                     // 0x301570 vt+0xc PlayerTest::Stop
    host.setTouchScreenInputs(true); // 0x301578
    moveToTarget().reset();          // 0x301584 +368 = 0
    flags240 &= ~moveToTargetFlag;   // 0x301586..0x30158c & 0xffffefff
}

void RetailPlayer::updateMoveTo(RetailPlayerHost& host)
{
    // PlayerTest::Update 0x3052c8..0x305354 (PlayerTest.cpp:1897-1912).
    if (!moveToTarget()) return; // 0x3052cc
    if (host.isInCinematic() && unknown377) { // 0x3052d6, +0x179 (0x3052e0)
        moveToTarget().reset();               // 0x305652
        return;
    }
    if (!(flags240 & moveToTargetFlag)) {            // 0x3052f0 lsls #19
        host.raiseNpcVehicleEvent(10, nearVehicle()); // 0x30531e EvNPCVehicle(10, +312)
        flags240 |= moveToTargetFlag;                 // 0x30532c re-read, orrs 0x1000
    }
    if (nearVehicle() && !host.vehicleIsDead(moveToTarget())) { // 0x305336, 0x305346 +368 vt+0x54
        if (host.runMoveTo(*this, moveToTarget())) onTargetReached(host); // 0x3056ea, 0x3056f6
    } else {
        onTargetCancelled(host); // 0x305350
    }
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
    // OG-627: a caller that runs checkVehicleProximity itself decides +312 there; a proximity observation would ask
    // this frame for the same store a second time.
    if (observed.callerChecksVehicleProximity && observed.vehicleInProximity)
        throw std::logic_error("OG-627: RetailPlayerDoorFeed::frame with callerChecksVehicleProximity and a "
                               "vehicleInProximity observation (checkVehicleProximity's +312 store is the caller's).");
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
    // original's +372 dispatch does next with the NULL word, and that camera call, were not ported (MISSIONS.md
    // "OG-462"; OG-466 below ports both). The retry press itself no longer removes the car.
    // OG-466: Vehicle::disable's player branch is ported (RetailPlayer::vehicleDisabled: the camera, setVehicle(NULL),
    // +312 / +368 cleared), so the dispatch runs as the original's next PlayerTest::Update does whenever it reads no word
    // naming the removed car: 7 / 11 / 16 finishedStopDriving 0x301df9 (NULL-safe: Vehicle::mobilize only behind
    // +0xc0, 0x301e58), 8 / 10 / 15 the animation tests, 2 / 4 / 13 nothing. The reset stays only for a dispatch that
    // would read the removed car: the vehicle word still set (the opening's rebuild runs no Vehicle::disable), +312
    // (cases 1, 3, 12) or the vehicle word (cases 5, 6, 9).
    // OG-468: the port now rewinds after the frame's object pass, as GS3DStuff::update 0x2e078d does (PlayerTest::Update
    // 0x2e08a4 before ScriptManager::update 0x2e0a46), so a state left by an earlier frame is dispatched on the live car
    // before the rewind (tests/retail_player.cpp testRewindAfterObjectPass: +372 = 6 becomes 8). The reset still has
    // reachable cases, set after that dispatch in the rewind frame itself:
    // - PlayerTest::Update dispatches (updateCarInteraction 0x3054b2) before updateAnim (0x30539a, reached from 0x3054b6),
    //   whose switchAnim leaves 3 (enter) or 5 (entered) for the next frame's dispatch. The original's next dispatch then
    //   reads the cleared word: case 3 reads +312, which Vehicle::disable cleared (0x311084); case 5 calls
    //   CControlManager::enterCar (0x304282) -> PlayerTest::startDriving with that +312, then Vehicle::setDriver on the
    //   NULL word (0x3042c8). The original dereferences NULL there; the port resets instead (a checked adaptation).
    // - The feed's exit step (stopDriving(6), or 9 above 18 speed, 0x304701) runs after the dispatch. In the original the
    //   press is handled outside the frame (its own JNI entry, nativeOnTouch 0x2d13a1 -> appOnTouch 0x2d2511, not
    //   nativeRender's Application::Update), so the next frame's dispatch consumes 6 / 9 before its ScriptManager::update.
    // Case 14 (thrownOut: a driver pulled out by an NPC, OG-595) reads the vehicle word, which stopDriving(14) keeps: the
    // first test below covers it.
    const auto dispatchReadsRemovedCar = [&] {
        using namespace RetailPlayerCarState;
        if (player.vehicle) return true;
        switch (player.carState) {
        case atDoor: case enter: case pullDriver: case entered: case exitDoor: case jumpOut: return true;
        default: return false;
        }
    };
    if (!observed.vehicle && fed != Phase::onFoot && player.carState != RetailPlayerCarState::none &&
        dispatchReadsRemovedCar())
        carRemoved();
    // PlayerTest::Update: the +372 dispatch precedes updateAnim. OG-636: on the on-foot path only (0x304f92 clear).
    const auto dispatch = [&] {
        if (!observed.meshHidden || !observed.meshHidden()) player.update(host);
    };
    dispatch();
    if (!observed.vehicle && fed != Phase::onFoot) carRemoved();
    for (bool first = true; fed != observed.phase; first = false) {
        if (!first) dispatch(); // the next original frame
        step(player, host, observed);
    }
    const bool inVehicle = (player.flags240 & RetailPlayer::inVehicleFlag) && player.vehicle;
    // OG-602: PlayerTest::Update 0x304fc2 CControlManager::update, after updateAnim: the on-foot handler's car button
    // Released -> handleEnterCarPressed 0x32e5d9 -> initDriving(true) 0x301911 (no test of its own). The button is shown
    // while the last checkVehicleProximity left CHudManager::nearCar: a car in +312 (0x2dc914), or +368 alive outside a
    // cinematic (0x2dc8f8; the press of a walk under way cancels it, initDriving's +368 branch). Seated, the button is
    // the CDrivingControlHandler's (the caller's car button), not this press.
    if (observed.walkToDoor && observed.enterPressed && !inVehicle && (player.nearVehicle() || player.moveToTarget()))
        player.initDriving(host, true);
    // GS3DStuff::update (GS3DStuff.cpp:2641): checkVehicleProximity only while +372 == 0 and the
    // player is not in a vehicle; it stores the nearest car into +312, or 0.
    // OG-627: with callerChecksVehicleProximity the caller makes that store after its world step (0x2e0c00).
    // OG-632: that guard is GS3DStuff::update's (cityCheckVehicleProximityRuns): flags240 & 0x400 (0x2e0a1a), then the
    // Character vt+0xbc at 0x2e0b98, the thunk 0x30121c to PlayerTest::getVehicle 0x301231 (NULL in a cinematic while
    // +376 is clear and no blocking commands are skipped), not the plain vehicle word `inVehicle` reads. The press guard
    // above is not a getVehicle call: it stands for which CControlManager handler holds the car button.
    const bool seatedForProximity = (player.flags240 & RetailPlayer::inVehicleFlag) && player.getVehicle(host);
    if (!observed.callerChecksVehicleProximity && !seatedForProximity && player.carState == RetailPlayerCarState::none)
        player.nearVehicle() = observed.vehicleInProximity ? observed.vehicle : RetailPlayerObjectWord{};
}

void RetailPlayerDoorFeed::step(RetailPlayer& player, RetailPlayerHost& host, const RetailPlayerDoorObservation& observed)
{
    using Phase = RetailPlayerDoorPhase;
    using namespace RetailPlayerCarState;
    switch (fed) {
    case Phase::onFoot:
        // OG-602: with the walk on PlayerTest the door animation starts from case 1 after the walk's onTargetReached
        // (updateMoveTo), so +372 is already set here (2 or 3 by now): the press and the walk ran in their own frames.
        if (observed.walkToDoor && player.carState != none) {
            fed = Phase::opening;
            break;
        }
        // The enter press: COnFootControlHandler::handleEnterCarPressed -> initDriving(true) with
        // the car GS3DStuff stored into +312; the walk is not run, so onTargetReached and the
        // +372 = 1 dispatch (case 1: the open-door animation) follow.
        // OG-602 review: with walkToDoor this is reached only by a seat CityPlayback made without the walk (+372 still
        // 0 when the phase left onFoot, e.g. a script's seat); it stays the pre-OG-602 stand-in for that seat.
        player.nearVehicle() = observed.vehicle;
        player.door = observed.door;
        player.initDriving(host, true);
        player.onTargetReached(host);
        player.updateCarInteraction(host);
        fed = Phase::opening;
        break;
    case Phase::opening:  // car_open_door ended
        // OG-713: not when it never played: the door was open, case 1 (0x3041a4) went to 3 and case 3 has the enter clip on.
        // Its end is switchAnim's, one phase later.
        if (player.carState != entering) player.switchAnim(host);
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
        // OG-608: the jump-out (stopDriving's +372 9 above 18 km/h, then cases 9 / 10 / 11) leaves the seat at case 9's
        // door placement with no exit animation: the player is on foot; the jump-out clip's end is switchAnim on the
        // host's Character clock, not an exiting phase.
        // OG-595: so does an NPC's Character::throwOutDriver (stopDriving(14), cases 14 / 15 / 16).
        if (player.carState == jumpOut || player.carState == jumpingOut || player.carState == jumpedOut ||
            player.carState == thrownOut || player.carState == beingThrown || player.carState == thrownDone) {
            fed = Phase::onFoot;
            break;
        }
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
