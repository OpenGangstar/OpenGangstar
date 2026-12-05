#include "world_host_controls.h"

#include "retail_character.h"
#include "retail_character_target.h"
#include "retail_player_object.h"
#include "retail_random_position.h"
#include "retail_weapon_manager.h"
#include "world_host_spawn.h"
#include "world_host_camera.h"
#include "world_host_targets.h"
#include "world_host_weapon.h"

#include <algorithm>
#include <stdexcept>
#include <string>

// OG-213 (K25): see world_host_controls.h. Every body is the original statement sequence of the callee
// over the native owner of its words (PlayerTest offsets: the Character base is PlayerTest +4, so
// Character +236 is PlayerTest +0xf0). A callee without a native owner throws naming it.

namespace {
[[noreturn]] void unported(const std::string &what) { throw std::logic_error(what); }
} // namespace

// ---------------------------------------------------------------- owners
RetailPlayerObject &RetailWorldControlsFoot::player(const char *callee) {
    auto *p = o.player();
    if (!p)
        throw std::logic_error(std::string(callee) +
                               ": PlayerTest::GetPlayer() is NULL before world-load step 9 (original NULL dereference).");
    return *p;
}

RetailWeaponManager &RetailWorldControlsFoot::weapons(const char *callee) {
    auto *w = o.weapons();
    if (!w)
        throw std::logic_error(std::string(callee) + ": Application +0x50 WeaponManager is not bound.");
    return *w;
}

RetailPlayerTargetHost &RetailWorldControlsFoot::targets(const char *callee) {
    auto *t = o.playerTargets();
    if (!t)
        throw std::logic_error(std::string(callee) + ": the step-9 Player targets (K03) are not bound.");
    return *t;
}

// ---------------------------------------------------------------- PlayerTest / Character reads
// COnFootControlHandler::onKeyboardEvent 0x32e834: `PlayerTest::GetPlayer() == NULL` returns.
bool RetailWorldControlsFoot::playerExists() { return o.player() != nullptr; }

// `ldr [GetPlayer(), #0xf0]` (CControlManager::update 0x32d808 / 0x32d7c6).
std::uint32_t RetailWorldControlsFoot::playerFlags240() {
    return player("PlayerTest +0xf0").movementState().movementFlags;
}

// (PlayerTest +4) vt+0x50: Character::getHealth 0x2f1475 (PlayerTest does not override it).
std::int32_t RetailWorldControlsFoot::playerHealth() { return player("Character vt+0x50 getHealth").getHealth(); }

bool RetailWorldControlsFoot::playerIsDown() { return player("Character::isDown 0x2f1581").isDown(); }

// `ldrb [GetPlayer(), #0x162]` (CControlManager::update 0x32d77c): PlayerTest targetLocked.
bool RetailWorldControlsFoot::playerTargetLocked() { return player("PlayerTest +0x162").targetLocked; }

// `ldrb [GetPlayer(), #0x164]` (CControlManager::update 0x32d786): the RetailPlayer combat-mode byte.
bool RetailWorldControlsFoot::playerCombatMode() { return player("PlayerTest +0x164").carState().combatMode; }

// GetPlayer() vt+0x20 getWeapon (PlayerTest::getWeapon 0x301745), then Weapon::getWeaponType 0x330355
// (CControlManager::update 0x32d7a2): a NULL weapon is the original NULL dereference.
std::int32_t RetailWorldControlsFoot::playerWeaponType() {
    auto *weapon = player("PlayerTest::getWeapon 0x301745").getWeapon();
    if (!weapon)
        throw std::logic_error("Weapon::getWeaponType 0x330355 of a NULL PlayerTest::getWeapon (original NULL dereference).");
    return weapon->weaponType();
}

// Application +0x50 ->WeaponManager::getCurrentWeapon 0x3314b9 ->getWeaponType 0x330355.
std::int32_t RetailWorldControlsFoot::currentWeaponType() {
    auto *weapon = weapons("WeaponManager::getCurrentWeapon 0x3314b9").getCurrentWeapon();
    if (!weapon)
        throw std::logic_error(
            "Weapon::getWeaponType 0x330355 of a NULL WeaponManager::getCurrentWeapon (original NULL dereference).");
    return weapon->weaponType();
}

// PlayerTest::getVehicle 0x301231 (through its SavePrimaryInterface thunk 0x30121d): NULL is 0; a
// Vehicle is the identity of the Player's vehicle word (OG-255).
RetailControlObject RetailWorldControlsFoot::playerVehicle() {
    auto &p = player("PlayerTest::getVehicle 0x301231");
    if (!p.getVehicle())
        return 0;
    const auto word = p.carState().vehicle;
    if (!word)
        throw std::logic_error("PlayerTest::getVehicle 0x301231 answered a Vehicle without the Player's vehicle word.");
    const auto found = std::find(words.begin(), words.end(), word);
    if (found != words.end())
        return static_cast<RetailControlObject>(found - words.begin()) + 1;
    words.push_back(word);
    return static_cast<RetailControlObject>(words.size());
}

RetailPlayerObjectWord RetailWorldControlsFoot::vehicleWord(RetailControlObject id) const {
    if (id == 0)
        throw std::logic_error("RetailWorldControlsFoot: the NULL Vehicle (original NULL dereference).");
    if (id > words.size())
        throw std::logic_error("RetailWorldControlsFoot: control object " + std::to_string(id) +
                               " is not a PlayerTest::getVehicle identity of this world.");
    return words[static_cast<std::size_t>(id - 1)];
}

// ---------------------------------------------------------------- PlayerTest / Character calls
// Character::goFromCombatToIdle 0x2f27c9 on GetPlayer() +4 (CControlManager::update 0x32d79c,
// exitSniping 0x32d45d): retailCharacterGoFromCombatToIdle over the native Player (the K14
// RetailPlayerWeaponSwitch view, world_host_weapon.h).
void RetailWorldControlsFoot::goFromCombatToIdle() {
    RetailPlayerWeaponSwitch self(player("Character::goFromCombatToIdle 0x2f27c9"), o.playerCombat);
    retailCharacterGoFromCombatToIdle(self);
}

// Character::goToCombatIdle 0x2f2581 on GetPlayer() +4 (CControlManager::enterSniping 0x32d299): the
// K03 targets' combatIdle (retailCharacterGoToCombatIdle over the K05 combat view).
void RetailWorldControlsFoot::goToCombatIdle() {
    auto &p = player("Character::goToCombatIdle 0x2f2581");
    targets("Character::goToCombatIdle 0x2f2581").combatIdle(p);
}

void RetailWorldControlsFoot::startDriving() { player("PlayerTest::startDriving 0x303ab9").startDriving(); }

// COnFootControlHandler::onKeyboardEvent / releaseKeyboardKeys 0x32e55d: `strb value, [GetPlayer(),
// #378 + index]` (0 W, 1 A, 2 S, 3 D).
void RetailWorldControlsFoot::setMovementKey(std::int32_t index, bool value) {
    auto &keys = player("PlayerTest +378 (movement keys)").movementKeys;
    if (index < 0 || static_cast<std::size_t>(index) >= keys.size())
        throw std::out_of_range("PlayerTest +378 + " + std::to_string(index) +
                                ": outside the four movement keys (original out-of-bounds store).");
    keys[static_cast<std::size_t>(index)] = value;
}

void RetailWorldControlsFoot::stopMoving(bool fast) { player("PlayerTest::stopMoving 0x3019c9").stopMoving(fast); }

// PlayerTest::resumeAttacking 0x3015b9: +0x148 (attackState) = 1; +0xf0 &= 0xfffffdff.
void RetailWorldControlsFoot::resumeAttacking() {
    auto &p = player("PlayerTest::resumeAttacking 0x3015b9");
    p.attackState = 1;
    p.movementState().movementFlags &= 0xfffffdffu;
}

void RetailWorldControlsFoot::move(float direction, float magnitude) {
    player("PlayerTest::move 0x3026b9").move(direction, magnitude);
}

// PlayerTest::attack(bool first) 0x305a1d. The speed argument of its shoot (vt+0x14, PlayerTest::shoot
// 0x303b6d) and Character::ready 0x2f26ad calls is first ? 2.0f : 1.0f; both lie past acquireTarget.
//   weapon = Application +0x50 ->getCurrentWeapon(); type = weapon->getWeaponType()
//   type 8 (sniper) / 9 (camera): !weapon->isReady(false) or CameraManager +0x10 != 4 return;
//     type 8: snipe(weapon) 0x30577d; type 9: photo(weapon) 0x303079
//   otherwise: acquireTarget() 0x3035d1, then the gun / projectile / melee branches (shoot, ready,
//     isFacingTarget, Character::kick 0x2f6fb9 / punch 0x2f710d, goToIdle).
void RetailWorldControlsFoot::attack(bool /*first*/) {
    player("PlayerTest::attack 0x305a1d");
    auto *weapon = weapons("PlayerTest::attack 0x305a1d").getCurrentWeapon();
    if (!weapon)
        throw std::logic_error(
            "PlayerTest::attack 0x305a1d: Weapon::getWeaponType 0x330355 of a NULL WeaponManager::getCurrentWeapon "
            "(original NULL dereference).");
    const auto type = weapon->weaponType();
    if (type == 8 || type == 9) {
        if (!weapon->isReady(false))
            return;
        if (targets("CameraManager::getInstance 0x332539").camera().mode() != 4)
            return;
        if (weapon->weaponType() == 8)
            unported("PlayerTest::attack 0x305a1d: PlayerTest::snipe 0x30577d is unported.");
        if (weapon->weaponType() == 9)
            unported("PlayerTest::attack 0x305a1d: PlayerTest::photo 0x303079 is unported.");
        return;
    }
    unported("PlayerTest::attack 0x305a1d: PlayerTest::acquireTarget 0x3035d1 (PlayerTest::getAttackableTarget "
             "0x303315) is unported.");
}

// PlayerTest::toggleLock 0x301359: targetLocked (+0x162) set: _SetTarget(NULL, true) 0x301261;
// otherwise lockRequested (+0x161) ^= 1 and lockUpdatePending (+0x163) = 0.
void RetailWorldControlsFoot::toggleLock() {
    auto &p = player("PlayerTest::toggleLock 0x301359");
    if (p.targetLocked) {
        p.setPlayerTarget(nullptr, true);
        return;
    }
    p.lockRequested = !p.lockRequested;
    p.lockUpdatePending = false;
}

// PlayerTest::initDriving 0x301911 (COnFootControlHandler::handleEnterCarPressed): RetailPlayer::initDriving
// over the native Player's car host.
void RetailWorldControlsFoot::initDriving(bool value) { player("PlayerTest::initDriving 0x301911").initDriving(value); }

// PlayerTest::switchWeapon(bool) 0x3016b5 over the Player's +0x1f8 lock word, the K14 part and
// Application +0x50.
void RetailWorldControlsFoot::switchWeapon(bool unarmed) {
    auto &p = player("PlayerTest::switchWeapon 0x3016b5");
    retailPlayerSwitchWeapon(p.weaponState(), o.playerWeapons(), weapons("PlayerTest::switchWeapon 0x3016b5"), unarmed);
}

// COnFootControlHandler::handleEnterShopPressed 0x32e5bd: `ldr [GetPlayer(), #320]`.
bool RetailWorldControlsFoot::hasClosestShop() { return player("PlayerTest +320").closestShop != nullptr; }

// ... ->trigger(true) (Shop::trigger).
void RetailWorldControlsFoot::triggerClosestShop() {
    auto *shop = player("PlayerTest +320").closestShop;
    if (!shop)
        throw std::logic_error("Shop::trigger of a NULL PlayerTest +320 (original NULL dereference).");
    shop->trigger(true);
}

void RetailWorldControlsFoot::stopDriving(std::int32_t state, bool left) {
    player("PlayerTest::stopDriving 0x304701").stopDriving(state, left);
}

// CDrivingControlHandler::onEvent's no-door exit 0x32e20c..0x32e2ee (OG-253), in order:
//   p = GetPlayer(); p->stopDriving(MovingOut (7), true)                         0x32e216
//   material = MATERIAL_TYPE_SIDEWALK (GOT 0x970); (handler +8) vt+0x30 GetPosition
//   dest = PhysicAttributes::GetRandomDestination(material, triangle, vehiclePosition, 0, 0) 0x32e248
//   (p +4) vt+0x40 SetPosition(dest)
//   q = quaternion(0, 0, 0, 1).rotationFromTo((0, 0, 1), (p +0x14) vt+0x38 getAbsoluteTransformation
//       words +0x20..+0x28, its Z axis) 0x2f03a1; (p +4) vt+0x48 SetRotation(q * vt+0x34 GetRotation())
//       (quaternion::operator* 0x24eb35)
//   (p +0x1c)->Init(material, triangle, (p +4) vt+0x30 GetPosition())         0x32e2c6
//   dest.Z = (p +0x1c)->GetHeight(dest, 0, false)                             0x32e2d2
//   (p +4) vt+0x40 SetPosition(dest); p->_SetTarget(0, true); (p +4)->goToIdle()
// The handler's +8 is the Vehicle `vehicle` names; GetPosition reads it after stopDriving, which leaves
// the Character vehicle (+188) in place.
void RetailWorldControlsFoot::exitVehicleToSidewalk(RetailControlObject vehicle) {
    auto &p = player("CDrivingControlHandler::onEvent 0x32e20c");
    const auto car = o.vehicleObject(vehicleWord(vehicle));
    if (!car)
        throw std::logic_error("CDrivingControlHandler +8 Vehicle (object word " +
                               std::to_string(vehicleWord(vehicle).id()) + ") has no Vehicle object (original NULL dereference of vt+0x30 GetPosition).");
    p.stopDriving(RetailPlayerCarState::movingOut, true);
    const auto material = static_cast<std::uint16_t>(o.materialTypes->sidewalk());
    std::uint16_t triangle = 0; // output only (GetRandomDestination never reads it)
    auto destination = o.randomDestinations().randomDestination(material, triangle, car->getPosition(), 0.f, 0.f);
    p.setPosition(destination);
    if (!p.sceneNode())
        throw std::logic_error("CDrivingControlHandler::onEvent 0x32e270: getAbsoluteTransformation of a NULL "
                               "Player scene node (original NULL dereference).");
    p.alignRotationToSceneUp();
    o.physics.init(p, material, triangle, p.getPosition());
    destination[2] = o.physics.height(p, destination);
    p.setPosition(destination);
    p.setPlayerTarget(nullptr, true);
    p.goToIdle();
}

// SniperControlHandler::onKeyboardEvent 0x32f2f4..0x32f328 ('A' / 'D'): (GetPlayer() +4) vt+0x48
// SetRotation (LevelObject::SetRotation 0x316881) of vt+0x34 GetRotation (0x316899: sceneNode vt+0xa8,
// no NULL test) * quaternion().set(0, 0, angle): the FPSCamera::scroll statements, one implementation
// (retailWorldRotatePlayer, world_host_camera.h).
void RetailWorldControlsFoot::rotatePlayer(float angleRadians) {
    retailWorldRotatePlayer(player("SniperControlHandler::onKeyboardEvent 0x32f2f4"), angleRadians,
                            "SniperControlHandler::onKeyboardEvent");
}

// ---------------------------------------------------------------- the facade
// K44
bool RetailWorldControlHost::inCinematic() { return ui.inCinematic(); }
bool RetailWorldControlHost::raceStarting() { return ui.raceStarting(); }
bool RetailWorldControlHost::tutorialsEnabled() { return ui.tutorialsEnabled(); }
void RetailWorldControlHost::skipCutscene() { ui.skipCutscene(); }
std::uint32_t RetailWorldControlHost::realTime() { return ui.realTime(); }
void RetailWorldControlHost::setPlayerCombatMode(bool value) { ui.setPlayerCombatMode(value); }
void RetailWorldControlHost::hudWalking() { ui.hudWalking(); }
void RetailWorldControlHost::hudDriving() { ui.hudDriving(); }
void RetailWorldControlHost::hudSniping() { ui.hudSniping(); }
void RetailWorldControlHost::minimapFollow(RetailControlCameraTarget target) { ui.minimapFollow(target); }
void RetailWorldControlHost::cameraEnterMode(std::int32_t mode, RetailControlCameraTarget target, float transition,
                                             std::int32_t flags) {
    ui.cameraEnterMode(mode, target, transition, flags);
}
void RetailWorldControlHost::cameraUpdateUpVector(float angle) { ui.cameraUpdateUpVector(angle); }
void RetailWorldControlHost::fpsZoom(std::int32_t fov) { ui.fpsZoom(fov); }
void RetailWorldControlHost::fpsIncVerticalAngle(float value) { ui.fpsIncVerticalAngle(value); }
std::int32_t RetailWorldControlHost::orientation() { return ui.orientation(); }
void RetailWorldControlHost::pauseAllSounds() { ui.pauseAllSounds(); }
void RetailWorldControlHost::pushInGameMenu() { ui.pushInGameMenu(); }
void RetailWorldControlHost::setTutorialIds(std::int32_t text, std::int32_t title) { ui.setTutorialIds(text, title); }
std::int32_t RetailWorldControlHost::menuDepth() { return ui.menuDepth(); }
void RetailWorldControlHost::popAllMenus(bool value) { ui.popAllMenus(value); }
void RetailWorldControlHost::pushMenu(const char *name, bool value) { ui.pushMenu(name, value); }
void RetailWorldControlHost::debugKey(RetailControlHandlerKind handler, std::int32_t key, bool pressed) {
    ui.debugKey(handler, key, pressed);
}
// K25
bool RetailWorldControlHost::playerExists() { return foot.playerExists(); }
std::uint32_t RetailWorldControlHost::playerFlags240() { return foot.playerFlags240(); }
std::int32_t RetailWorldControlHost::playerHealth() { return foot.playerHealth(); }
bool RetailWorldControlHost::playerIsDown() { return foot.playerIsDown(); }
bool RetailWorldControlHost::playerTargetLocked() { return foot.playerTargetLocked(); }
bool RetailWorldControlHost::playerCombatMode() { return foot.playerCombatMode(); }
std::int32_t RetailWorldControlHost::playerWeaponType() { return foot.playerWeaponType(); }
std::int32_t RetailWorldControlHost::currentWeaponType() { return foot.currentWeaponType(); }
RetailControlObject RetailWorldControlHost::playerVehicle() { return foot.playerVehicle(); }
void RetailWorldControlHost::goFromCombatToIdle() { foot.goFromCombatToIdle(); }
void RetailWorldControlHost::goToCombatIdle() { foot.goToCombatIdle(); }
void RetailWorldControlHost::startDriving() { foot.startDriving(); }
void RetailWorldControlHost::setMovementKey(std::int32_t index, bool value) { foot.setMovementKey(index, value); }
void RetailWorldControlHost::stopMoving(bool fast) { foot.stopMoving(fast); }
void RetailWorldControlHost::resumeAttacking() { foot.resumeAttacking(); }
void RetailWorldControlHost::move(float direction, float magnitude) { foot.move(direction, magnitude); }
void RetailWorldControlHost::attack(bool first) { foot.attack(first); }
void RetailWorldControlHost::toggleLock() { foot.toggleLock(); }
void RetailWorldControlHost::initDriving(bool value) { foot.initDriving(value); }
void RetailWorldControlHost::switchWeapon(bool value) { foot.switchWeapon(value); }
bool RetailWorldControlHost::hasClosestShop() { return foot.hasClosestShop(); }
void RetailWorldControlHost::triggerClosestShop() { foot.triggerClosestShop(); }
void RetailWorldControlHost::stopDriving(std::int32_t state, bool left) { foot.stopDriving(state, left); }
void RetailWorldControlHost::exitVehicleToSidewalk(RetailControlObject vehicle) { foot.exitVehicleToSidewalk(vehicle); }
void RetailWorldControlHost::rotatePlayer(float angleRadians) { foot.rotatePlayer(angleRadians); }
// K26
void RetailWorldControlHost::setRadioToggle(bool toggled) { drive.setRadioToggle(toggled); }
bool RetailWorldControlHost::radioToggleToggled() { return drive.radioToggleToggled(); }
bool RetailWorldControlHost::vehicleRadioOn(RetailControlObject vehicle) { return drive.vehicleRadioOn(vehicle); }
void RetailWorldControlHost::setVehicleRadioOn(RetailControlObject vehicle, bool on) {
    drive.setVehicleRadioOn(vehicle, on);
}
void RetailWorldControlHost::vehicleAccelerate(RetailControlObject vehicle, float value) {
    drive.vehicleAccelerate(vehicle, value);
}
void RetailWorldControlHost::vehicleBrake(RetailControlObject vehicle, float value) { drive.vehicleBrake(vehicle, value); }
void RetailWorldControlHost::vehicleTurn(RetailControlObject vehicle, bool positive, float amount) {
    drive.vehicleTurn(vehicle, positive, amount);
}
void RetailWorldControlHost::vehicleShoot(RetailControlObject vehicle) { drive.vehicleShoot(vehicle); }
void RetailWorldControlHost::setVehicleControl(RetailControlObject vehicle, std::int32_t index, float value) {
    drive.setVehicleControl(vehicle, index, value);
}
bool RetailWorldControlHost::vehicleExitBlocked(RetailControlObject vehicle) { return drive.vehicleExitBlocked(vehicle); }
bool RetailWorldControlHost::vehicleCanExit(RetailControlObject vehicle, bool left) {
    return drive.vehicleCanExit(vehicle, left);
}
void RetailWorldControlHost::playRadio(std::int32_t station) { drive.playRadio(station); }
void RetailWorldControlHost::stopRadio() { drive.stopRadio(); }
void RetailWorldControlHost::nextRadioStation() { drive.nextRadioStation(); }
