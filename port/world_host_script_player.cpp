// OG-223 (HOST_INVENTORY.md K36): the K36 part of the RetailScriptHost facade (world_host_script_player.h).

#include "world_host_script_player.h"

#include "retail_actor_scene.h"
#include "retail_camera.h"
#include "retail_controls.h"
#include "retail_factions.h"
#include "retail_level_object.h"
#include "retail_player_camera.h"
#include "retail_player_object.h"
#include "retail_session.h"
#include "retail_weapon_manager.h"
#include "world_host_mission.h"
#include "world_host_script_game.h"
#include "world_session.h"

#include <stdexcept>
#include <string>

// ---------------------------------------------------------------- production owners
RetailPlayerObject *RetailWorldSessionScriptPlayerOwners::player() { return s.player().get(); }
RetailControlManager &RetailWorldSessionScriptPlayerOwners::controls() { return s.host().controlManager(); }
RetailControlHost &RetailWorldSessionScriptPlayerOwners::controlHost() { return s.host().controlManager().host; }
RetailCameraManager &RetailWorldSessionScriptPlayerOwners::camera() { return cameraManager; }
RetailPlayerCameraHost &RetailWorldSessionScriptPlayerOwners::cameraHost() { return s.host().playerCameraHost(); }
RetailWeaponManager *RetailWorldSessionScriptPlayerOwners::weapons() { return s.weaponManager(); }
RetailFactions &RetailWorldSessionScriptPlayerOwners::factions() { return s.factions(); }
std::array<std::int32_t, 2> RetailWorldSessionScriptPlayerOwners::screenDimensions() {
    return s.missionHost().screenDimensions();
}

// ---------------------------------------------------------------- helpers
RetailPlayerObject &RetailWorldScriptPlayer::player(const char *callee) {
    auto *p = o.player();
    if (!p)
        throw std::logic_error(std::string(callee) + ": PlayerTest::GetPlayer() is NULL (original NULL dereference).");
    return *p;
}

RetailWeaponManager &RetailWorldScriptPlayer::weapons(const char *callee) {
    auto *w = o.weapons();
    if (!w)
        throw std::logic_error(std::string(callee) + ": Application +0x50 WeaponManager is NULL (original NULL "
                                                     "dereference).");
    return *w;
}

// ---------------------------------------------------------------- LevelObject
// WaitEscape 0x33a0cc: `ldr r0, [object, #0x14]; cmp r0, #0; beq`, then vt+0x48 ISceneNode::isVisible 0x272881.
bool RetailWorldScriptPlayer::sceneNodeVisible(RetailScriptObject object) {
    auto *node = RetailWorldScriptGame::levelObject(object, "Script WaitEscape (LevelObject +0x14)").highlightNode();
    return node && node->root().visible();
}

// ---------------------------------------------------------------- PlayerTest
// PlayerTest +0xf0: Character +0xec movementFlags.
std::uint32_t RetailWorldScriptPlayer::playerFlags() {
    return player("PlayerTest flags240").movementState().movementFlags;
}
void RetailWorldScriptPlayer::setPlayerFlags(std::uint32_t flags) {
    player("PlayerTest flags240").movementState().movementFlags = flags;
}

// PlayerTest::addPhotoTarget 0x300f49: photoTargets (+0x1e4) push_back(target); a NULL target is stored.
void RetailWorldScriptPlayer::playerAddPhotoTarget(RetailScriptObject target) {
    auto &p = player("PlayerTest::addPhotoTarget 0x300f49");
    p.photoTargets.push_back(target ? &RetailWorldScriptGame::levelObject(target, "PlayerTest::addPhotoTarget 0x300f49")
                                    : nullptr);
}

// PlayerTest::attack 0x305a1d through the K25 control host.
void RetailWorldScriptPlayer::playerAttack(bool flag) { o.controlHost().attack(flag); }

// PlayerTest +372 (unknown372).
std::int32_t RetailWorldScriptPlayer::playerCarState() { return player("PlayerTest +372").carState().carState; }
void RetailWorldScriptPlayer::setPlayerCarState(std::int32_t state) {
    player("PlayerTest +372").carState().carState = state;
}

// PlayerTest::initDriving 0x301911 (the Player's own CarHost; K25 RetailWorldControlsFoot::initDriving is the
// same call).
void RetailWorldScriptPlayer::playerInitDriving(bool flag) {
    player("PlayerTest::initDriving 0x301911").initDriving(flag);
}

// PlayerTest::stopDriving 0x304701.
// OG-712, a deliberate deviation (SCRIPT_VM.md "OG-712"): ActorGetOut (39) 'Player' reaches a Player who stands on foot when
// an officer pulled him out, or his car was taken away, between the checkpoint of a drive and the scene behind it. The
// original then reads a NULL Character +188 (positionInVehicle 0x2f4a8c). A Player at rest without a vehicle has nothing to
// get out of, so the command has nothing to do, as Character::getOutOfVehicle (its own test, 0x2f4ebc) has for every other
// actor. In any other car state (+372) RetailPlayer::stopDriving ends the interaction (OG-708).
void RetailWorldScriptPlayer::playerStopDriving(std::int32_t carState, bool instant) {
    auto &p = player("PlayerTest::stopDriving 0x304701");
    if (!p.carState().vehicle && p.carState().carState == RetailPlayerCarState::none)
        return;
    p.stopDriving(carState, instant);
}

// PlayerTest::finishedStopDriving 0x301df9 (RetailPlayer::finishedStopDriving over the Player's CarHost).
void RetailWorldScriptPlayer::playerFinishedStopDriving() {
    player("PlayerTest::finishedStopDriving 0x301df9").finishedStopDriving();
}

// PlayerTest::switchContext 0x301a75.
void RetailWorldScriptPlayer::playerSwitchContext(std::int32_t context, bool flag) {
    player("PlayerTest::switchContext 0x301a75").switchContext(context, flag);
}

// PlayerTest::getAmbientSound 0x300e0d.
std::int32_t RetailWorldScriptPlayer::playerAmbientSound() {
    return player("PlayerTest::getAmbientSound 0x300e0d").getAmbientSound();
}

// ---------------------------------------------------------------- Camera
// CameraManager::getInstance 0x332539 ->enterMode 0x3322bd(mode, target, seconds, flag).
void RetailWorldScriptPlayer::cameraEnterMode(std::int32_t mode, RetailScriptObject target, float seconds,
                                              std::int32_t flag) {
    auto &host = o.cameraHost();
    const RetailCameraObject id =
        target ? host.identity(RetailWorldScriptGame::levelObject(target, "CameraManager::enterMode 0x3322bd"))
               : retailCameraNull;
    o.camera().enterMode(host, mode, id, seconds, flag);
}

// ---------------------------------------------------------------- Menu / HUD / text
// Application::GetScreenDimensions 0x2d483d.
void RetailWorldScriptPlayer::screenDimensions(std::int32_t &width, std::int32_t &height) {
    const auto size = o.screenDimensions();
    width = size[0];
    height = size[1];
}

// ---------------------------------------------------------------- Weapons / factions / controls
// Both read PlayerTest::GetPlayer()->context (+0x1ac) for the AnyContext / limitedTo index: a NULL Player is the
// original NULL dereference.
std::int32_t RetailWorldScriptPlayer::unlockWeapon(std::int32_t weapon) {
    player("WeaponManager::unlockWeapon 0x331665");
    return weapons("WeaponManager::unlockWeapon 0x331665").unlockWeapon(weapon);
}
std::int32_t RetailWorldScriptPlayer::weaponLimitedTo(std::int32_t context) {
    player("WeaponManager::getWeaponLimitedTo 0x3311d1");
    return weapons("WeaponManager::getWeaponLimitedTo 0x3311d1").getWeaponLimitedTo(context);
}
void RetailWorldScriptPlayer::setFactionAsEnemy(std::int32_t faction) { o.factions().setFactionAsEnemy(faction); }
void RetailWorldScriptPlayer::controlLock() { o.controls().lock(); }
void RetailWorldScriptPlayer::controlUnlock() { o.controls().unlock(); }
