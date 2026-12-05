// OG-270: the production K33 RetailScriptHost facade (world_host_script_facade.h): the explicit instantiation over
// the real K33..K38 parts and the 33 strict rows no part owns.
#include "world_host_script_facade.h"

#include <stdexcept>
#include <string>

template class RetailScriptHostFacade<RetailWorldScriptObjects, RetailWorldScriptVehicles, RetailWorldScriptNpcs,
                                      RetailWorldScriptPlayer, RetailWorldScriptFlow, RetailWorldScriptUi>;

// ---------------------------------------------------------------- RetailScriptHostStrictRows
const std::vector<RetailScriptHostStrictRows::Row> &RetailScriptHostStrictRows::rows() {
    static const std::vector<Row> table = {
        {"player", "PlayerTest::GetPlayer 0x300dc9 (ScriptManager::s_playerTest)"},
        {"gameObjectByName", "GameObjectManager::GetGameObjectByName 0x315069 (ScriptManager::findObject 0x33ed19)"},
        {"objectCategory", "LevelObject::s_type[LevelObject +0x24] (inline table read)"},
        {"objectName", "LevelObject +0x1c name (Vehicle::getName, inline)"},
        {"speed", "LevelObject vt+0x58 GetSpeed (LevelObject::GetSpeed 0x2f1431)"},
        {"movementFlags", "Character +0xec movementFlags (inline field read)"},
        {"walkToLocation", "Character::walkToLocation 0x2f400d"},
        {"runToLocation", "Character::runToLocation 0x2f3fa5"},
        {"npcFlags", "NPC +0x164 flags (inline field read)"},
        {"npcTagForKill", "NPC::tagForKill 0x2fd661"},
        {"vehicleTagForKill", "Vehicle::tagForKill 0x30a8f5"},
        {"checkpointRadius", "Checkpoint::getRadius (inline, Checkpoint +0x54)"},
        {"checkpointMinimumWanted", "Checkpoint +0x58 minimum wanted level (inline field read)"},
        {"checkpointMaximumWanted", "Checkpoint +0x5c maximum wanted level (inline field read)"},
        {"checkpointStopsPlayer", "Checkpoint +0x60 stops-player flag (inline field read)"},
        {"playerContext", "PlayerTest +0x1ac context word (inline field read)"},
        {"setPlayerPendingVehicle", "PlayerTest +0x138 store (inline)"},
        {"setPlayerCheckpointObject", "PlayerTest +0x170 store (inline)"},
        {"setSceneCamera", "CameraManager::setSceneCamera 0x331ddd"},
        {"setTouchScreenInputs", "CameraManager::setTouchScreenInputs 0x331de5"},
        {"setTutorialIds", "MenuManager::setTutorialIds 0x2e3e8d"},
        {"setSoundUnknown140", "SoundManager +0x8c store (inline)"},
        {"setWantedLevel", "WantedLevelManager +8 store (inline)"},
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

void RetailScriptHostStrictRows::strict(const char *method, const char *original) {
    throw std::logic_error(std::string("RetailScriptHost::") + method + ": " + original +
                           " has no K33..K38 part owner (OG-270 strict row).");
}

// The rows, in RetailScriptHost declaration order (each original is the rows() entry of the same method).
RetailScriptObject RetailScriptHostStrictRows::player() {
    strict("player", "PlayerTest::GetPlayer 0x300dc9 (ScriptManager::s_playerTest)");
}
RetailScriptObject RetailScriptHostStrictRows::gameObjectByName(const std::string&, bool) {
    strict("gameObjectByName", "GameObjectManager::GetGameObjectByName 0x315069 (ScriptManager::findObject 0x33ed19)");
}
std::int32_t RetailScriptHostStrictRows::objectCategory(RetailScriptObject) {
    strict("objectCategory", "LevelObject::s_type[LevelObject +0x24] (inline table read)");
}
std::optional<std::string> RetailScriptHostStrictRows::objectName(RetailScriptObject) {
    strict("objectName", "LevelObject +0x1c name (Vehicle::getName, inline)");
}
float RetailScriptHostStrictRows::speed(RetailScriptObject) {
    strict("speed", "LevelObject vt+0x58 GetSpeed (LevelObject::GetSpeed 0x2f1431)");
}
std::uint32_t RetailScriptHostStrictRows::movementFlags(RetailScriptObject) {
    strict("movementFlags", "Character +0xec movementFlags (inline field read)");
}
void RetailScriptHostStrictRows::walkToLocation(RetailScriptObject, const RetailScriptVec3&) {
    strict("walkToLocation", "Character::walkToLocation 0x2f400d");
}
void RetailScriptHostStrictRows::runToLocation(RetailScriptObject, const RetailScriptVec3&) {
    strict("runToLocation", "Character::runToLocation 0x2f3fa5");
}
std::uint32_t RetailScriptHostStrictRows::npcFlags(RetailScriptObject) {
    strict("npcFlags", "NPC +0x164 flags (inline field read)");
}
void RetailScriptHostStrictRows::npcTagForKill(RetailScriptObject, bool) {
    strict("npcTagForKill", "NPC::tagForKill 0x2fd661");
}
void RetailScriptHostStrictRows::vehicleTagForKill(RetailScriptObject, bool) {
    strict("vehicleTagForKill", "Vehicle::tagForKill 0x30a8f5");
}
std::int32_t RetailScriptHostStrictRows::checkpointRadius(RetailScriptObject) {
    strict("checkpointRadius", "Checkpoint::getRadius (inline, Checkpoint +0x54)");
}
std::int32_t RetailScriptHostStrictRows::checkpointMinimumWanted(RetailScriptObject) {
    strict("checkpointMinimumWanted", "Checkpoint +0x58 minimum wanted level (inline field read)");
}
std::int32_t RetailScriptHostStrictRows::checkpointMaximumWanted(RetailScriptObject) {
    strict("checkpointMaximumWanted", "Checkpoint +0x5c maximum wanted level (inline field read)");
}
bool RetailScriptHostStrictRows::checkpointStopsPlayer(RetailScriptObject) {
    strict("checkpointStopsPlayer", "Checkpoint +0x60 stops-player flag (inline field read)");
}
std::int32_t RetailScriptHostStrictRows::playerContext() {
    strict("playerContext", "PlayerTest +0x1ac context word (inline field read)");
}
void RetailScriptHostStrictRows::setPlayerPendingVehicle(RetailScriptObject) {
    strict("setPlayerPendingVehicle", "PlayerTest +0x138 store (inline)");
}
void RetailScriptHostStrictRows::setPlayerCheckpointObject(RetailScriptObject) {
    strict("setPlayerCheckpointObject", "PlayerTest +0x170 store (inline)");
}
void RetailScriptHostStrictRows::setSceneCamera(RetailScriptObject) {
    strict("setSceneCamera", "CameraManager::setSceneCamera 0x331ddd");
}
void RetailScriptHostStrictRows::setTouchScreenInputs(bool) {
    strict("setTouchScreenInputs", "CameraManager::setTouchScreenInputs 0x331de5");
}
void RetailScriptHostStrictRows::setTutorialIds(std::int32_t, std::int32_t) {
    strict("setTutorialIds", "MenuManager::setTutorialIds 0x2e3e8d");
}
void RetailScriptHostStrictRows::setSoundUnknown140(bool) {
    strict("setSoundUnknown140", "SoundManager +0x8c store (inline)");
}
void RetailScriptHostStrictRows::setWantedLevel(std::int32_t) {
    strict("setWantedLevel", "WantedLevelManager +8 store (inline)");
}
void RetailScriptHostStrictRows::processWantedLevel() {
    strict("processWantedLevel", "WantedLevelManager::_processWantedLevel 0x342e05");
}
void RetailScriptHostStrictRows::storeWantedLevel() {
    strict("storeWantedLevel", "WantedLevelManager::storeWantedLevel 0x342a5d");
}
void RetailScriptHostStrictRows::resetWantedLevel() {
    strict("resetWantedLevel", "WantedLevelManager::resetWantedLevel 0x342f7d");
}
void RetailScriptHostStrictRows::lockWantedLevel(std::int32_t) {
    strict("lockWantedLevel", "WantedLevelManager::lock 0x342a71");
}
void RetailScriptHostStrictRows::unlockWantedLevel() {
    strict("unlockWantedLevel", "WantedLevelManager::unlock 0x342a81");
}
void RetailScriptHostStrictRows::restoreWantedLevel() {
    strict("restoreWantedLevel", "WantedLevelManager::restoreWantedLevel 0x342f4d");
}
std::int32_t RetailScriptHostStrictRows::missionLastObjectiveText() {
    strict("missionLastObjectiveText", "Mission::getLastObjectiveText 0x335c35");
}
void RetailScriptHostStrictRows::missionMessage(std::int32_t) {
    strict("missionMessage", "ScriptManager::message 0x33e8c1");
}
void RetailScriptHostStrictRows::missionResumeFadeOut() {
    strict("missionResumeFadeOut", "ScriptManager::missionResumeFadeOut 0x33e819");
}
void RetailScriptHostStrictRows::missionSkipFadeOut() {
    strict("missionSkipFadeOut", "ScriptManager::missionSkipFadeOut 0x33e82d");
}
