// OG-215 (HOST_INVENTORY.md K44): the K44 part of the RetailControlHost facade (world_host_controls_ui.h).

#include "world_host_controls_ui.h"

#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_gs3d_orientation.h"
#include "retail_menu.h"
#include "retail_player_camera.h"
#include "retail_player_object.h"
#include "retail_session.h"
#include "retail_state_machine.h"
#include "retail_vehicle.h"
#include "world_host_hud.h"
#include "world_host_script_manager.h"
#include "world_host_sound.h"
#include "world_host_spawn.h"
#include "world_host_wanted.h"
#include "world_session.h"

#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
[[noreturn]] void unported(const std::string &what) { throw std::logic_error(what); }

const char *handlerName(RetailControlHandlerKind handler) {
    switch (handler) {
    case RetailControlHandlerKind::onFoot:
        return "COnFootControlHandler::onKeyboardEvent 0x32e835";
    case RetailControlHandlerKind::driving:
        return "CDrivingControlHandler::onEvent 0x32da91";
    case RetailControlHandlerKind::sniper:
        return "SniperControlHandler::onKeyboardEvent 0x32f201";
    }
    return "?";
}

// The development-key branches the handlers' jump tables select and the callees each one reaches. None of
// them has a native owner: the function-local statics (COnFootControlHandler::onKeyboardEvent's `car`
// 0x4b9988, `path` 0x4b9a20, `next` 0x4b9a24, `v` 0x4b9a28; the driving handler's tuning floats) are not
// ported, nor are SpawnPoint::spawn's debug spawns, the Lock target static, Item::place or the vehicle
// tuning writes. Returns NULL for a key the handler does not route to a development branch.
const char *debugBranch(RetailControlHandlerKind handler, std::int32_t key, bool pressed) {
    if (handler == RetailControlHandlerKind::onFoot && pressed) {
        switch (key) {
        case 'L': return "0x32e86e: the static Path `path` walk (Path::getWaypoint 0x300b15, static `v` / `next`, "
                         "the Player vt+0x40 SetPosition)";
        case '2': return "0x32e990: Character::setAnimationSpeedMultiplier(1) 0x2f14f1 (vt+0x88) on GetPlayer()+4";
        case 'P': return "0x32e99e: Lock::getInstance 0x2fd1cd target, PlayerTest::addPhotoTarget 0x300f49";
        case 'T': return "0x32e9b6: SpawnPoint::spawn 0x3069f9";
        case 'U': return "0x32e9c4: AchievementManager::setNextAchievementAsCompleted 0x345285";
        case 'V': return "0x32e9d0: Vehicle::immobilize 0x30a231 of the static `car`";
        case 'X': return "0x32e9f4: Character::setAnimation(0xa2, ...) (vt+0xa0) on the Player target PlayerTest +0x108";
        case 'z': return "0x32ea10: CameraManager::getCamera 0x331dd5 position / target writes";
        case 125: return "0x32ea42: Item::place 0x2fc5d1";
        case 'Z': return "0x32ea68: Character::setAnimation(0xa2, ...) 0x2f1d91 (vt+0xa0) on GetPlayer()+4";
        case 126: return "0x32ea6e: Item::removeAllPlacedItems 0x2fc425";
        case 128: return "0x32ea74: CameraManager::getCamera 0x331dd5 position / target writes";
        case '0': return "0x32eada: PlayerTest::clearPhotoTargets 0x301061 (its +0x1f1 byte store has no native field)";
        case '1': return "0x32eaf2: Character::setAnimationSpeedMultiplier(10) 0x2f14f1 (vt+0x88) on GetPlayer()+4";
        case 'B': return "0x32eb00: SpawnPoint::spawn 0x3069f9";
        case 'C': return "0x32eb0e: PlayerTest::addCash 0x301389";
        case 'G': return "0x32eb28: the static `car` +0x3dc store";
        case '6': return "0x32eb38: Vehicle::resetDriver 0x30a1fd of the static `car`";
        case '7': return "0x32eb4a: Character::positionInVehicle 0x2f4a79, Character::show 0x2f4659";
        case '8': return "0x32ebc8: Vehicle::immobilize 0x30a231, Vehicle::resetDriver 0x30a1fd, Vehicle::openDoor "
                         "0x313a7d of the static `car`";
        case '9': return "0x32ebf4: the static target's vt+0xc";
        case '4': return "0x32ec0c: SpawnPoint::spawn 0x3069f9";
        case '5': return "0x32ec1a: the static target (0x32ebec)";
        case '3': return "0x32ec26: Lock::getInstance 0x2fd1cd +4 into the static target";
        case 'H': return "0x32ec34: Vehicle::mobilize 0x30a3e5 / the static `car` +0x3d8 store";
        case 'J': return "0x32ec4e: the static `car` +0x3dc store";
        case 'M': return "0x32ec5e: SpawnPoint::spawn 0x3069f9";
        case 'Y': return "0x32ec6c: Character::positionInVehicle 0x2f4a79, Character::show 0x2f4659, Vehicle::mobilize "
                         "0x30a3e5";
        default: return nullptr;
        }
    }
    if (handler == RetailControlHandlerKind::onFoot) {
        switch (key) {
        case 'G': case 'J': return "0x32e904: the static `car` +0x3dc = 0";
        case 'H': case 'Y': return "0x32e914: the static `car` +0x3d8 = 0";
        default: return nullptr;
        }
    }
    if (handler == RetailControlHandlerKind::driving && !pressed) {
        switch (key) {
        case '1': return "0x32df02: Vehicle::repair 0x30b9a5";
        case '2': return "0x32deae: the static tuning float + 0.1, Vehicle +0x38c +0x3c +0xc / +0x58 stores";
        case '3': return "0x32de56: the static tuning float - 0.1, Vehicle +0x38c +0x3c +0x14 / +0x58 stores";
        case '4': return "0x32dff6: the static tuning float, Vehicle +0x38c stores";
        case 'E': return "0x32dfe2: GetPlayer() vt call";
        case 'I': return "0x32df42: Vehicle::getMesh 0x307bc9 material writes";
        case 131: return "0x32df16: CameraManager +0x20 VehicleCamera +0x20 = (float)Vehicle +0x3a8 (settings 0 / 1)";
        case 132: return "0x32dfbe: CameraManager +0x20 VehicleCamera +0x20 = (float)Vehicle +0x3a8 (settings 0 / 1)";
        case 133: return "0x32dfaa: the camera-setting decrement table 0x32de3c (Vehicle +0x3a8.. words)";
        case 134: return "0x32ddde: the camera-setting increment table 0x32e1d4 (Vehicle +0x3a8.. words)";
        default: return nullptr;
        }
    }
    return nullptr;
}
} // namespace

// ---------------------------------------------------------------- production owners
RetailPlayerObject *RetailWorldSessionControlsUiOwners::player() { return s.player().get(); }
bool RetailWorldSessionControlsUiOwners::inCinematic() { return s.host().inCinematic(); }
bool RetailWorldSessionControlsUiOwners::scriptTutorialsArmed() { return s.wantedHost().scriptTutorialsArmed(); }
const RetailRace *RetailWorldSessionControlsUiOwners::race() {
    const auto &race = s.host().race();
    return race ? &*race : nullptr;
}
RetailScenePoolTimer &RetailWorldSessionControlsUiOwners::timer() { return s.timer(); }
RetailWorldSound &RetailWorldSessionControlsUiOwners::sound() { return s.sound(); }
RetailWorldHud &RetailWorldSessionControlsUiOwners::hud() { return s.hud(); }
RetailWorldScriptManagerHost &RetailWorldSessionControlsUiOwners::scriptManager() { return s.scriptManagerHost(); }
void RetailWorldSessionControlsUiOwners::setMinimapFollowed(const RetailLevelObject *object) {
    s.setMinimapFollowed(object);
}
RetailLevelObject &RetailWorldSessionControlsUiOwners::seatVehicle(RetailCharacterVehicle &seat) {
    return seatVehicles.vehicle(seat); // K20
}
RetailCameraManager &RetailWorldSessionControlsUiOwners::camera() { return cameraManager; }
RetailPlayerCameraHost &RetailWorldSessionControlsUiOwners::cameraHost() { return s.host().playerCameraHost(); }
RetailApplicationStates &RetailWorldSessionControlsUiOwners::states() { return s.applicationStates(); }
RetailMenuManager &RetailWorldSessionControlsUiOwners::menu() { return menuManager; }
RetailWorldWantedTutorial &RetailWorldSessionControlsUiOwners::tutorial() { return tutorialOwner; }

// ---------------------------------------------------------------- helpers
RetailPlayerObject &RetailWorldControlsUi::player(const char *callee) {
    auto *p = o.player();
    if (!p)
        throw std::logic_error(std::string(callee) + ": PlayerTest::GetPlayer() is NULL (original NULL dereference).");
    return *p;
}

RetailLevelObject *RetailWorldControlsUi::target(RetailControlCameraTarget which, const char *callee) {
    switch (which) {
    case RetailControlCameraTarget::none:
        return nullptr;
    case RetailControlCameraTarget::player:
        // `GetPlayer(); cmp r0, #0; beq (NULL); adds r1, r0, #4`: the Player's LevelObject or NULL.
        return o.player();
    case RetailControlCameraTarget::vehicle: {
        // GetPlayer() vt+0x1c (PlayerTest::getVehicle 0x301231) without a NULL test of the Player; a NULL
        // vehicle is passed on.
        const auto seat = player(callee).getVehicle();
        return seat ? &o.seatVehicle(*seat) : nullptr;
    }
    }
    throw std::logic_error(std::string(callee) + ": not a control-code target.");
}

// ---------------------------------------------------------------- ScriptManager
bool RetailWorldControlsUi::inCinematic() { return o.inCinematic(); }

// CDrivingControlHandler::onEvent 0x32daa2..0x32dad2: getRace() (+0x44) and, when it is not NULL,
// Race::getState 0x33864d (`ldr r0, [r0, #0x18]`) == 1.
bool RetailWorldControlsUi::raceStarting() {
    const auto *race = o.race();
    return race && race->unknown24 == 1;
}

// CControlManager::enterSniping 0x32d2d8..0x32d2e2: `ldrb [ScriptManager::getInstance(), #0x4e]`.
bool RetailWorldControlsUi::tutorialsEnabled() { return o.scriptTutorialsArmed(); }

// COnFootControlHandler::onEvent 0x32ed9a..0x32edce: SoundManager::getInstance(); +0x8c = 1; playEx(0xd6, NULL,
// false, 1.0f, 0, true, 1.0f, NULL); +0x8c = 0; ScriptManager::getInstance()->skipCutscene(); ScriptManager
// +0x18 = 0.
void RetailWorldControlsUi::skipCutscene() {
    o.sound().playBracketed(214, false);
    // OG-355. The +0x18 store has no native write because nothing can read it: the button's Released comes from
    // ScriptManager::update's own VirtualButton::update (0x33f8ca) with no touch left that began on the button, so the
    // region test after it (0x33f8d6) answers -1 again and checkScreenPress (0x33f8fa) stores +0x18 anew before the
    // scripts, its only readers, run (HUD.md OG-355).
    o.scriptManager().skipCutscene();
}

// Application::GetInstance()->device (+0x24) vt+0x38 getTimer, vt+0x8 getRealTime.
std::uint32_t RetailWorldControlsUi::realTime() { return o.timer().getRealTime(); }

// CControlManager::exitCombat 0x32d1f0..0x32d1fc / enterCombat 0x32d4ee..0x32d4f8: `strb v, [GetPlayer(), #0x164]`.
void RetailWorldControlsUi::setPlayerCombatMode(bool value) {
    player("PlayerTest +0x164").carState().combatMode = value;
}

// ---------------------------------------------------------------- CHudManager
void RetailWorldControlsUi::hudWalking() { o.hud().walking(); } // 0x323b01
void RetailWorldControlsUi::hudDriving() { o.hud().driving(); } // 0x323b35

void RetailWorldControlsUi::hudSniping() { o.hud().sniping(); } // 0x323abd (enterSniping 0x32d2ae; OG-355)

// `ldr r3, [hud, #0x88]; cmp r3, #0; beq; str object, [r3, #0x44]`.
void RetailWorldControlsUi::minimapFollow(RetailControlCameraTarget which) {
    o.setMinimapFollowed(target(which, "MiniMap::setFollowedObject (CControlManager::enterCar 0x32d3e8)"));
}

// ---------------------------------------------------------------- CameraManager
void RetailWorldControlsUi::cameraEnterMode(std::int32_t mode, RetailControlCameraTarget which, float transition,
                                            std::int32_t flags) {
    auto &host = o.cameraHost();
    auto *object = target(which, "CameraManager::enterMode 0x3322bd (CControlManager::enterCar 0x32d408)");
    const RetailCameraObject id = object ? host.identity(*object) : retailCameraNull;
    o.camera().enterMode(host, mode, id, transition, flags);
}

void RetailWorldControlsUi::cameraUpdateUpVector(float angle) { o.camera().updateUpVector(angle); } // 0x332081

// CameraManager::getInstance() +0x28 ->FPSCamera::zoom(int) 0x333f59: CameraManager::setFOV 0x331d8d for
// 6 <= fov <= 50.
void RetailWorldControlsUi::fpsZoom(std::int32_t fov) { RetailFpsCamera::zoom(o.camera().node, fov); }

void RetailWorldControlsUi::fpsIncVerticalAngle(float delta) { o.camera().fps.incVerticalAngle(delta); } // 0x333db9

// CDrivingControlHandler::onEvent 0x32dbb8..0x32dbc0: `ldr r3, [GOT GS3DStuff::s_orientation]; ldr r3, [r3]`.
std::int32_t RetailWorldControlsUi::orientation() { return o.orientation().orientation(); }

// ---------------------------------------------------------------- SoundManager / StateMachine / MenuManager
// COnFootControlHandler::onEvent 0x32ee20..0x32ee34 (CDrivingControlHandler::onEvent 0x32ddb4 the same):
// SoundManager::getInstance()->pauseAllSounds(), then StateMachine::getInstance()->pushState<GSInGameMenu>().
void RetailWorldControlsUi::pauseAllSounds() { o.sound().audio().pauseAllSounds(); } // 0x353349
void RetailWorldControlsUi::pushInGameMenu() { o.states().pushInGameMenu(); }        // 0x2d40ad

// CControlManager::enterSniping 0x32d314..0x32d340: MenuManager::setTutorialIds(id, 0x3087) 0x2e3e8d, getDepth
// 0x2e465d, popAll(false) 0x2e6461, push("Tutorial", true) 0x2e64bd.
void RetailWorldControlsUi::setTutorialIds(std::int32_t text, std::int32_t title) { o.tutorial().setTutorialIds(text, title); }
std::int32_t RetailWorldControlsUi::menuDepth() { return o.menu().getDepth(); }
void RetailWorldControlsUi::popAllMenus(bool silent) { o.menu().popAll(silent); }
void RetailWorldControlsUi::pushMenu(const char *name, bool silent) { o.menu().push(name, silent); }

// ---------------------------------------------------------------- development keys
void RetailWorldControlsUi::debugKey(RetailControlHandlerKind handler, std::int32_t key, bool pressed) {
    if (handler == RetailControlHandlerKind::onFoot && pressed && (key == 133 || key == 134)) {
        // 0x32eaa6 (133): v = (GetPlayer()+4) vt+0x50 getHealth() - 5, 0 when negative; 0x32eaba (134):
        // v = getHealth() + 5, getMaxHealth() (vt+0x4c, read again) when greater. `str v, [GetPlayer(), #0xe0]`.
        // PlayerTest does not override Character::getHealth 0x2f1475 / getMaxHealth 0x2f146d.
        auto &p = player(handlerName(handler));
        std::int32_t value;
        if (key == 133) {
            value = p.getHealth() - 5;
            if (value < 0)
                value = 0;
        } else {
            value = p.getHealth() + 5;
            if (value > p.getMaxHealth())
                value = p.getMaxHealth();
        }
        p.setHealth(value);
        return;
    }
    if (handler == RetailControlHandlerKind::sniper && pressed && key == '3') {
        // 0x32f29c: PlayerTest::hideMesh 0x300d85 (GetPlayer(), no NULL test), Character::hide 0x2f31bd (+4).
        auto &p = player(handlerName(handler));
        p.hideMesh();
        p.hide();
        return;
    }
    if (handler == RetailControlHandlerKind::sniper && pressed && key == '4') {
        // 0x32f290: PlayerTest::showMesh 0x301595, then Character::show 0x2f4659 (+4).
        auto &p = player(handlerName(handler));
        p.showMesh();
        p.show(); // OG-349: RetailCharacter::show (the Player returns after +4 |= 2 and the scene / shadow)
        return;
    }
    char keyName[16];
    if (key > 32 && key < 127)
        std::snprintf(keyName, sizeof keyName, "'%c'", static_cast<char>(key));
    else
        std::snprintf(keyName, sizeof keyName, "%d", static_cast<int>(key));
    const char *branch = debugBranch(handler, key, pressed);
    if (!branch)
        throw std::logic_error(std::string(handlerName(handler)) + ": key " + keyName + (pressed ? " pressed" : " released") +
                               " is not a development key of this handler.");
    unported(std::string(handlerName(handler)) + " development key " + keyName + (pressed ? " pressed" : " released") +
             " (branch " + branch + ") is unported.");
}
