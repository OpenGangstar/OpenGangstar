// OG-270: the production K33 RetailScriptHost facade (world_host_script_facade.h): the explicit instantiation over
// the real K33..K38 parts. OG-292: the 33 rows no part owns, 31 over their native owners and 2 strict.
#include "world_host_script_facade.h"

#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_character.h"
#include "retail_game_object_list.h"
#include "retail_game_object_manager.h"
#include "retail_level_object.h"
#include "retail_level_object_kinds.h"
#include "retail_mission_lifecycle.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_session.h"
#include "retail_wanted.h"
#include "world_host_mission.h"
#include "world_host_script_game.h"
#include "world_host_sound.h"
#include "world_host_wanted.h"
#include "world_session.h"

#include <stdexcept>
#include <string>

template class RetailScriptHostFacade<RetailWorldScriptObjects, RetailWorldScriptVehicles, RetailWorldScriptNpcs,
                                      RetailWorldScriptPlayer, RetailWorldScriptFlow, RetailWorldScriptUi>;

// ---------------------------------------------------------------- the world session's owners
RetailPlayerObject *RetailWorldSessionScriptHostOwners::scriptPlayer() { return s.host().scriptPlayer(); }
RetailPlayerObject *RetailWorldSessionScriptHostOwners::player() { return s.player().get(); }
RetailGameObjectManagerLists *RetailWorldSessionScriptHostOwners::gameObjectLists() {
    auto *gom = s.loader().manager();
    return gom ? &gom->lists() : nullptr;
}
RetailLevelObjectTables &RetailWorldSessionScriptHostOwners::levelTables() { return s.tables(); }
RetailAudio &RetailWorldSessionScriptHostOwners::soundManager() { return s.sound().audio(); }
RetailWantedLevelManager &RetailWorldSessionScriptHostOwners::wantedManager() { return s.host().wantedInstance(); }
RetailWantedHost &RetailWorldSessionScriptHostOwners::wantedHost() { return s.host().wantedHost(); }
RetailMission *RetailWorldSessionScriptHostOwners::mission() { return s.host().mission(); }
RetailMissionHost &RetailWorldSessionScriptHostOwners::missionHost() { return s.missionHost(); }

// ---------------------------------------------------------------- RetailScriptHostWorldRows
const std::vector<RetailScriptHostWorldRows::Row> &RetailScriptHostWorldRows::worldRows() {
    static const std::vector<Row> table = {
        {"player", "ScriptManager::findObject 0x33ed19 \"Player\" (ScriptManager::s_playerTest +4)"},
        {"gameObjectByName", "GameObjectManager::GetGameObjectByName 0x315069"},
        {"objectCategory", "LevelObject::s_type[LevelObject +0x24]"},
        {"objectName", "LevelObject +0x1c name"},
        {"movementFlags", "Character +0xec movementFlags"},
        {"walkToLocation", "Character vt+0xd0 walkToLocation"},
        {"runToLocation", "Character vt+0xd4 runToLocation"},
        {"npcFlags", "NPC +0x164 flags"},
        {"npcTagForKill", "NPC::tagForKill 0x2fd661"},
        {"checkpointRadius", "Checkpoint +0x54 radius"},
        {"checkpointMinimumWanted", "Checkpoint +0x58 minimum wanted level"},
        {"checkpointMaximumWanted", "Checkpoint +0x5c maximum wanted level"},
        {"checkpointStopsPlayer", "Checkpoint +0x60 stops-player flag"},
        {"playerContext", "PlayerTest +0x1ac context word"},
        {"setPlayerPendingVehicle", "PlayerTest +0x138 store"},
        {"setPlayerCheckpointObject", "PlayerTest +0x170 store"},
        {"setSceneCamera", "CameraManager::setSceneCamera 0x331ddd"},
        {"setTouchScreenInputs", "CameraManager::setTouchScreenInputs 0x331de5"},
        {"setTutorialIds", "MenuManager::setTutorialIds 0x2e3e8d"},
        {"setSoundUnknown140", "SoundManager +0x8c store"},
        {"setWantedLevel", "WantedLevelManager +8 store"},
        {"processWantedLevel", "WantedLevelManager::_processWantedLevel 0x342e05"},
        {"storeWantedLevel", "WantedLevelManager::storeWantedLevel 0x342a5d"},
        {"resetWantedLevel", "WantedLevelManager::resetWantedLevel 0x342f7d"},
        {"lockWantedLevel", "WantedLevelManager::lock 0x342a71"},
        {"unlockWantedLevel", "WantedLevelManager::unlock 0x342a81"},
        {"restoreWantedLevel", "WantedLevelManager::restoreWantedLevel 0x342f4d"},
        {"missionLastObjectiveText", "Mission::getLastObjectiveText 0x335c35"},
        {"missionMessage", "ScriptManager::message 0x33e8c1"},
        {"missionResumeFadeOut", "ScriptManager::missionResumeFadeOut 0x33e819"},
        {"missionSkipFadeOut", "ScriptManager::missionSkipFadeOut 0x33e82d"},
    };
    return table;
}

const std::vector<RetailScriptHostWorldRows::Row> &RetailScriptHostWorldRows::strictRows() {
    static const std::vector<Row> table = {
        {"speed", "LevelObject vt+0x58 GetSpeed (LevelObject::GetSpeed 0x2f1431)"},
        {"vehicleTagForKill", "Vehicle::tagForKill 0x30a8f5"},
    };
    return table;
}

void RetailScriptHostWorldRows::strict(const char *method, const char *original) {
    throw std::logic_error(std::string("RetailScriptHost::") + method + ": " + original +
                           " has no native owner (strict row).");
}

namespace {
// The handle's object as the class the original reads it as. NULL throws (RetailWorldScriptGame::levelObject: the
// original NULL dereference); another class throws (the original would read that class's word at the offset).
template <class T> T &as(RetailScriptObject value, const char *callee, const char *className) {
    auto *object = dynamic_cast<T *>(&RetailWorldScriptGame::levelObject(value, callee));
    if (!object)
        throw std::logic_error(std::string(callee) + " on a LevelObject that is not a " + className + ".");
    return *object;
}
RetailCharacter &character(RetailScriptObject value, const char *callee) {
    return as<RetailCharacter>(value, callee, "Character");
}
RetailNpc &npc(RetailScriptObject value, const char *callee) { return as<RetailNpc>(value, callee, "NPC"); }
const RetailCheckpointObject &checkpoint(RetailScriptObject value, const char *callee) {
    return as<RetailCheckpointObject>(value, callee, "Checkpoint");
}
RetailActorHeadingPoint point(const RetailScriptVec3 &p) { return {p.x, p.y, p.z}; }
} // namespace

RetailPlayerObject &RetailScriptHostWorldRows::requirePlayer(const char *callee) {
    auto *value = w.player();
    if (!value)
        throw std::logic_error(std::string(callee) +
                               " on a NULL PlayerTest::GetPlayer 0x300dc9 (original NULL dereference).");
    return *value;
}

std::optional<std::string> RetailScriptHostWorldRows::storedName(RetailScriptObject object, const char *callee) {
    if (!object)
        return std::nullopt;
    const char *name = RetailWorldScriptGame::levelObject(object, callee).name();
    if (!name)
        throw std::logic_error(std::string(callee) +
                               ": the native Player stores this LevelObject* by name and the object has none.");
    return std::string(name);
}

// ---- object lookup

// ScriptManager::findObject 0x33ed19 "Player": ldr s_playerTest; NULL stays NULL (0x33ed34), else its LevelObject
// base (0x33ed38 adds r6, r0, #4: the RetailLevelObject base of the RetailPlayerObject).
RetailScriptObject RetailScriptHostWorldRows::player() {
    auto *value = w.scriptPlayer();
    return value ? RetailWorldScriptGame::handle(value) : 0;
}

// GameObjectManager::GetGameObjectByName 0x315069 on s_gom: lists 0, 2, 1 (GameObjectList::GetGameObjectByName
// 0x314db9 with flag true and respawnDead) = RetailGameObjectManagerLists::getGameObjectByName.
RetailScriptObject RetailScriptHostWorldRows::gameObjectByName(const std::string &name, bool respawnDead) {
    auto *gom = w.gameObjectLists();
    if (!gom)
        throw std::logic_error("GameObjectManager::GetGameObjectByName 0x315069 on a NULL GameObjectManager::s_gom "
                               "(before GameObjectManager::Setup).");
    auto *entry = gom->getGameObjectByName(name, respawnDead);
    if (!entry)
        return 0;
    auto *level = dynamic_cast<RetailLevelObject *>(entry);
    if (!level)
        throw std::logic_error("GameObjectManager list holds an object that is not a LevelObject.");
    return RetailWorldScriptGame::handle(level);
}

// ldrb [obj, #0x24]; s_type[byte] (Script::executeCommand, e.g. 0x33a53c..0x33a540).
std::int32_t RetailScriptHostWorldRows::objectCategory(RetailScriptObject object) {
    const auto &level = RetailWorldScriptGame::levelObject(object, "LevelObject::s_type[+0x24]");
    return w.levelTables().category[level.cachedMetatype()];
}

// WaitStolen 0x33a2c8..0x33a2dc: ldr [vehicle, #0x1c]; NULL is "not the name" (0x33a2ca), else strcmp.
std::optional<std::string> RetailScriptHostWorldRows::objectName(RetailScriptObject object) {
    const char *name = RetailWorldScriptGame::levelObject(object, "LevelObject +0x1c name").name();
    return name ? std::optional<std::string>(name) : std::nullopt;
}

// ---- LevelObject / Character / NPC

// LevelObject vt+0x58 GetSpeed is overridden per class (Vehicle, Character, ...); RetailLevelObject has no GetSpeed
// virtual, so there is no native owner to dispatch to.
float RetailScriptHostWorldRows::speed(RetailScriptObject) {
    strict("speed", "LevelObject vt+0x58 GetSpeed (LevelObject::GetSpeed 0x2f1431)");
}

// movs r3, #0xec; ldr [obj, r3] (0x33b738): Character +0xec (PlayerTest flags240) = movementState().movementFlags.
std::uint32_t RetailScriptHostWorldRows::movementFlags(RetailScriptObject object) {
    return character(object, "Character +0xec movementFlags").movementState().movementFlags;
}

// The actor's vt+0xd0 / vt+0xd4 (0x33b3ca / 0x33b234) with the target position: Character::walkToLocation /
// runToLocation (0x2f400d / 0x2f3fa5) as each class overrides them (NPC 0x2fd7c5 / 0x2fd789, PlayerTest 0x301535 /
// 0x3014ed): the RetailCharacter virtuals.
void RetailScriptHostWorldRows::walkToLocation(RetailScriptObject object, const RetailScriptVec3 &p) {
    character(object, "Character vt+0xd0 walkToLocation").walkToLocation(point(p));
}
void RetailScriptHostWorldRows::runToLocation(RetailScriptObject object, const RetailScriptVec3 &p) {
    character(object, "Character vt+0xd4 runToLocation").runToLocation(point(p));
}

// movs r5, #0xb2; lsls #1; ldr [npc, r5] (0x33b0b0): NPC +0x164 = RetailNpc::flags356.
std::uint32_t RetailScriptHostWorldRows::npcFlags(RetailScriptObject object) {
    return npc(object, "NPC +0x164 flags").flags356Value();
}

void RetailScriptHostWorldRows::npcTagForKill(RetailScriptObject object, bool tag) {
    npc(object, "NPC::tagForKill 0x2fd661").tagForKill(tag);
}

// RetailVehicle ports only the tagForKill(false) body (RetailVehicle::untagForKill, private to its post-explosion
// path); the tag(true) body (+344 |= 1 << 25, +4 |= 4, displayOnMinimap(true), showHighlight(0)) is not ported.
void RetailScriptHostWorldRows::vehicleTagForKill(RetailScriptObject, bool) {
    strict("vehicleTagForKill", "Vehicle::tagForKill 0x30a8f5");
}

// ---- Checkpoint (ldr [checkpoint, #0x54] 0x33a9dc, #0x58 / #0x5c, the +0x60 byte): the Checkpoint::Load 0x2f7601
// fields of RetailCheckpointObject (a Shop is a Checkpoint).
std::int32_t RetailScriptHostWorldRows::checkpointRadius(RetailScriptObject object) {
    return checkpoint(object, "Checkpoint +0x54 radius").radius();
}
std::int32_t RetailScriptHostWorldRows::checkpointMinimumWanted(RetailScriptObject object) {
    return checkpoint(object, "Checkpoint +0x58 minimum wanted level").checkpointFields().minimumWanted;
}
std::int32_t RetailScriptHostWorldRows::checkpointMaximumWanted(RetailScriptObject object) {
    return checkpoint(object, "Checkpoint +0x5c maximum wanted level").checkpointFields().maximumWanted;
}
bool RetailScriptHostWorldRows::checkpointStopsPlayer(RetailScriptObject object) {
    return checkpoint(object, "Checkpoint +0x60 stops-player flag").checkpointFields().stopsPlayer;
}

// ---- PlayerTest

// movs r3, #0xd6; lsls #1; ldr [player, r3] (0x33bd96): PlayerTest +0x1ac, the context word.
std::int32_t RetailScriptHostWorldRows::playerContext() {
    return requirePlayer("PlayerTest +0x1ac context word").context();
}

// str [player, #0x138] (0x33b836: NULL in WaitCheckpoint's tail; 0x33bff4: the vehicle before initDriving(false)):
// RetailPlayerScriptState::nearVehicle (+312).
void RetailScriptHostWorldRows::setPlayerPendingVehicle(RetailScriptObject vehicle) {
    auto &p = requirePlayer("PlayerTest +0x138 store");
    p.scriptState().nearVehicle = storedName(vehicle, "PlayerTest +0x138 store");
}

// str [player, #0x170] (0x33b82e): RetailPlayerScriptState::moveToTarget (+368).
void RetailScriptHostWorldRows::setPlayerCheckpointObject(RetailScriptObject object) {
    auto &p = requirePlayer("PlayerTest +0x170 store");
    p.scriptState().moveToTarget = storedName(object, "PlayerTest +0x170 store");
}

// ---- Camera / menu / sound

// CamSet 0x33b5d6: setSceneCamera(object - 0x1c), the SceneCamera of its +28 Transformation base (NULL stays NULL,
// 0x33bf48); CameraManager::setSceneCamera 0x331ddd stores +0xac. Natively the manager keeps the SceneCamera's
// camera value (RetailSceneCameraObject::sceneCamera; SceneCamera::init / update are empty, so it never changes).
void RetailScriptHostWorldRows::setSceneCamera(RetailScriptObject camera) {
    if (!camera) {
        w.camera().setSceneCamera(std::nullopt);
        return;
    }
    const auto &scene = as<RetailSceneCameraObject>(camera, "CameraManager::setSceneCamera 0x331ddd", "SceneCamera");
    w.camera().setSceneCamera(scene.sceneCamera());
}

// CameraManager::setTouchScreenInputs 0x331de5: strb [cm, #0x98].
void RetailScriptHostWorldRows::setTouchScreenInputs(bool enabled) { w.camera().setTouchScreenInputs(enabled); }

// MenuManager::setTutorialIds 0x2e3e8d: +0x48 = first, +0x4c = second.
void RetailScriptHostWorldRows::setTutorialIds(std::int32_t title, std::int32_t text) {
    w.tutorial().setTutorialIds(title, text);
}

// strb [SoundManager::getInstance(), #0x8c] (0x339e54): RetailAudio::setUnknown140.
void RetailScriptHostWorldRows::setSoundUnknown140(bool value) { w.soundManager().setUnknown140(value); }

// ---- WantedLevelManager::getInstance 0x2dba05

void RetailScriptHostWorldRows::setWantedLevel(std::int32_t level) { w.wantedManager().level = level; } // +8
void RetailScriptHostWorldRows::processWantedLevel() { w.wantedManager().processWantedLevel(w.wantedHost()); }
void RetailScriptHostWorldRows::storeWantedLevel() { w.wantedManager().storeWantedLevel(); }
void RetailScriptHostWorldRows::resetWantedLevel() { w.wantedManager().resetWantedLevel(w.wantedHost()); }
void RetailScriptHostWorldRows::lockWantedLevel(std::int32_t value) { w.wantedManager().lock(value); }
void RetailScriptHostWorldRows::unlockWantedLevel() { w.wantedManager().unlock(); }
void RetailScriptHostWorldRows::restoreWantedLevel() { w.wantedManager().restoreWantedLevel(w.wantedHost()); }

// ---- Mission (ScriptManager +0x3c)

// ScriptManager::getInstance()->getMission()->getLastObjectiveText() (0x33a3ea..0x33a3ee): no NULL check.
std::int32_t RetailScriptHostWorldRows::missionLastObjectiveText() {
    auto *mission = w.mission();
    if (!mission)
        throw std::logic_error("Mission::getLastObjectiveText 0x335c35 on a NULL ScriptManager +0x3c Mission "
                               "(original NULL dereference).");
    return mission->getLastObjectiveText();
}
// ScriptManager::message 0x33e8c1 / missionResumeFadeOut 0x33e819 / missionSkipFadeOut 0x33e82d: `if (+0x3c)`
// Mission::message 0x336345 / resumeFadeOut 0x335cb5 / skipFadeOut 0x335cad.
void RetailScriptHostWorldRows::missionMessage(std::int32_t textId) {
    if (auto *mission = w.mission())
        mission->message(w.missionHost(), textId);
}
void RetailScriptHostWorldRows::missionResumeFadeOut() {
    if (auto *mission = w.mission())
        mission->resumeFadeOut();
}
void RetailScriptHostWorldRows::missionSkipFadeOut() {
    if (auto *mission = w.mission())
        mission->skipFadeOut();
}
