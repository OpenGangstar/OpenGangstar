// OG-114 Script VM tests. Expected sequences marked "oracle" were produced by
// executing the original ARM Script::execute/nextCommand/executeCommand/setState
// and ScriptManager::freezeRunningScripts/unlockFrozenScripts from the retail
// libsanangeles.so under unicorn (see SCRIPT_VM.md, Evidence).
#include "retail_script_vm.h"
#include "city_assets.h"
#include "filesystem.h"
#include "retail_mission.h"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

using Object = RetailScriptObject;

class RecordingHost final : public RetailScriptHost {
public:
    std::vector<std::string> log;
    std::map<Object, std::string> labels;
    Object playerObject = 1;
    int32_t currentContext = 0, carState = 0, mission = 0, cinematic = 0, wanted = 0, lastObjective = -1;
    uint32_t playerFlagsValue = 0;
    uint32_t randomValue = 0;
    float cruiseSpeedValue = 0;
    bool raceRuns = false, raceWon = false;
    bool pressed = false, autoCreate = false, zeroWorld = false;
    int32_t defaultCategory = 0;
    std::map<std::string, Object> names;
    std::vector<Object> objectsInOrder;
    std::map<Object, int32_t> categories, metatypes, factions, aiStates, pathSizes, waypoints, radii;
    std::map<Object, uint32_t> moveFlags, npcFlagValues, levelFlags, vehicleFlagValues, npcCategories;
    std::map<Object, float> speeds;
    std::map<Object, RetailScriptVec3> positions;
    std::map<Object, Object> vehicles, npcPaths;
    std::map<Object, std::string> objectNames;
    std::set<Object> enabled, dead, photographed, visible;
    std::map<int32_t, int32_t> texts;

    Object add(const std::string& name, int32_t category = 0)
    {
        const Object object = 100 + objectsInOrder.size();
        names[name] = object;
        labels[object] = name;
        categories[object] = category;
        objectsInOrder.push_back(object);
        return object;
    }
    RecordingHost() { labels[playerObject] = "Player"; }
    size_t count(const std::string& prefix) const
    {
        size_t n = 0;
        for (const auto& entry : log) n += entry.rfind(prefix, 0) == 0;
        return n;
    }

private:
    template<class Map, class Key>
    static typename Map::mapped_type value(const Map& map, const Key& key, typename Map::mapped_type fallback = {})
    {
        const auto it = map.find(key);
        return it == map.end() ? fallback : it->second;
    }
    void put(std::ostringstream& out, Object v) const
    {
        const auto it = labels.find(v);
        if (it != labels.end()) out << it->second; else out << v;
    }
    void put(std::ostringstream& out, int32_t v) const { out << v; }
    void put(std::ostringstream& out, uint32_t v) const { out << v; }
    void put(std::ostringstream& out, uint16_t v) const { out << v; }
    void put(std::ostringstream& out, uint8_t v) const { out << static_cast<int>(v); }
    void put(std::ostringstream& out, bool v) const { out << (v ? "true" : "false"); }
    void put(std::ostringstream& out, float v) const { out << v; }
    void put(std::ostringstream& out, const std::string& v) const { out << v; }
    void put(std::ostringstream& out, int32_t* v) const { out << (v ? "ptr" : "null"); }
    void put(std::ostringstream& out, const RetailScriptVec3& v) const { out << v.x << '/' << v.y << '/' << v.z; }
    void put(std::ostringstream& out, const RetailScriptQuaternion&) const { out << "quat"; }
    void put(std::ostringstream& out, const RetailScriptCondition& c) const
    {
        out << static_cast<int>(c.kind) << '/';
        put(out, c.target);
        out << '/' << c.first << '/' << c.second;
    }
    template<class... A> void record(const char* name, const A&... args)
    {
        std::ostringstream out;
        out << name;
        ((out << ' ', put(out, args)), ...);
        log.push_back(out.str());
    }

public:
    // The place of the call's row in the log, or npos.
    template<class... A> size_t place(const char* name, const A&... args)
    {
        record(name, args...);
        const std::string row = log.back();
        log.pop_back();
        const auto it = std::find(log.begin(), log.end(), row);
        return it == log.end() ? std::string::npos : static_cast<size_t>(it - log.begin());
    }
    RetailScriptObject player() override
    {
        record("player");
        return playerObject;
    }
    RetailScriptObject gameObjectByName(const std::string& name, bool respawnDead) override
    {
        record("gameObjectByName", name, respawnDead);
        auto it = names.find(name); if (it == names.end() && autoCreate) return add(name, defaultCategory); return it == names.end() ? 0 : it->second;
    }
    std::vector<RetailScriptObject> gameObjects() override
    {
        record("gameObjects");
        return objectsInOrder;
    }
    int32_t objectCategory(RetailScriptObject object) override
    {
        record("objectCategory", object);
        return value(categories, object, defaultCategory);
    }
    std::optional<std::string> objectName(RetailScriptObject object) override
    {
        record("objectName", object);
        auto it = objectNames.find(object); if (it == objectNames.end()) return std::nullopt; return it->second;
    }
    bool isEnabled(RetailScriptObject object) override
    {
        record("isEnabled", object);
        return enabled.count(object) != 0;
    }
    void enable(RetailScriptObject object) override
    {
        record("enable", object);
        if (!zeroWorld) enabled.insert(object);
    }
    void disable(RetailScriptObject object) override
    {
        record("disable", object);
        if (!zeroWorld) enabled.erase(object);
    }
    bool isDead(RetailScriptObject object) override
    {
        record("isDead", object);
        return dead.count(object) != 0;
    }
    void showHighlight(RetailScriptObject object, int32_t id) override
    {
        record("showHighlight", object, id);
    }
    bool isPhotographed(RetailScriptObject object) override
    {
        record("isPhotographed", object);
        return photographed.count(object) != 0;
    }
    int32_t metatype(RetailScriptObject object) override
    {
        record("metatype", object);
        return value(metatypes, object);
    }
    void stop(RetailScriptObject object) override
    {
        record("stop", object);
    }
    float speed(RetailScriptObject object) override
    {
        record("speed", object);
        return value(speeds, object);
    }
    RetailScriptVec3 position(RetailScriptObject object) override
    {
        record("position", object);
        return value(positions, object);
    }
    RetailScriptQuaternion rotation(RetailScriptObject object) override
    {
        record("rotation", object);
        return {};
    }
    void setPosition(RetailScriptObject object, const RetailScriptVec3& value) override
    {
        record("setPosition", object, value);
    }
    void setRotation(RetailScriptObject object, const RetailScriptQuaternion& value) override
    {
        record("setRotation", object, value);
    }
    RetailScriptVec3 front(RetailScriptObject object) override
    {
        record("front", object);
        return {};
    }
    uint16_t materialId(RetailScriptObject object) override
    {
        record("materialId", object);
        return {};
    }
    uint16_t triangleId(RetailScriptObject object) override
    {
        record("triangleId", object);
        return {};
    }
    void initPhysics(RetailScriptObject object, uint16_t material, uint16_t triangle, const RetailScriptVec3& position) override
    {
        record("initPhysics", object, material, triangle, position);
    }
    bool sceneNodeVisible(RetailScriptObject object) override
    {
        record("sceneNodeVisible", object);
        return visible.count(object) != 0;
    }
    uint32_t objectFlags(RetailScriptObject object) override
    {
        record("objectFlags", object);
        return value(levelFlags, object);
    }
    void setObjectFlags(RetailScriptObject object, uint32_t flags) override
    {
        record("setObjectFlags", object, flags);
        levelFlags[object] = flags;
    }
    void setAnimation(RetailScriptObject object, const std::string& name, int32_t speed, bool a, bool b, bool c) override
    {
        record("setAnimation", object, name, speed, a, b, c);
    }
    void setNextAnimation(RetailScriptObject object, const std::string& name, int32_t speed, bool a, bool b, bool c) override
    {
        record("setNextAnimation", object, name, speed, a, b, c);
    }
    void setNextAnimationIndex(RetailScriptObject object, int32_t id, int32_t speed, bool a, bool b, bool c) override
    {
        record("setNextAnimationIndex", object, id, speed, a, b, c);
    }
    void setAnimationSpeedMultiplier(RetailScriptObject object, int32_t speed) override
    {
        record("setAnimationSpeedMultiplier", object, speed);
    }
    RetailScriptObject vehicle(RetailScriptObject character) override
    {
        record("vehicle", character);
        return value(vehicles, character);
    }
    uint32_t movementFlags(RetailScriptObject character) override
    {
        record("movementFlags", character);
        return character == playerObject ? playerFlagsValue : value(moveFlags, character);
    }
    void walkToLocation(RetailScriptObject character, const RetailScriptVec3& p) override
    {
        record("walkToLocation", character, p);
    }
    void runToLocation(RetailScriptObject character, const RetailScriptVec3& p) override
    {
        record("runToLocation", character, p);
    }
    void setTurnDirection(RetailScriptObject character, const RetailScriptVec3& d) override
    {
        record("setTurnDirection", character, d);
    }
    void startTurn(RetailScriptObject character, float speed) override
    {
        record("startTurn", character, speed);
    }
    void initInVehicle(RetailScriptObject character, RetailScriptObject vehicle) override
    {
        record("initInVehicle", character, vehicle);
    }
    void goToVehicle(RetailScriptObject character, RetailScriptObject vehicle, bool a, bool b, bool c, bool d) override
    {
        record("goToVehicle", character, vehicle, a, b, c, d);
    }
    void getOutOfVehicle(RetailScriptObject character, bool a, bool b) override
    {
        record("getOutOfVehicle", character, a, b);
    }
    void setFollowTarget(RetailScriptObject character, RetailScriptObject target) override
    {
        record("setFollowTarget", character, target);
    }
    void setHealth(RetailScriptObject character, int32_t health) override
    {
        record("setHealth", character, health);
    }
    void setTarget(RetailScriptObject character, RetailScriptObject target) override
    {
        record("setTarget", character, target);
    }
    uint32_t npcFlags(RetailScriptObject npc) override
    {
        record("npcFlags", npc);
        return value(npcFlagValues, npc);
    }
    void setNpcFlags(RetailScriptObject npc, uint32_t flags) override
    {
        record("setNpcFlags", npc, flags);
        npcFlagValues[npc] = flags;
    }
    int32_t npcFaction(RetailScriptObject npc) override
    {
        record("npcFaction", npc);
        return value(factions, npc);
    }
    void setNpcFaction(RetailScriptObject npc, int32_t faction) override
    {
        record("setNpcFaction", npc, faction);
        factions[npc] = faction;
    }
    uint32_t npcCategory(RetailScriptObject npc) override
    {
        record("npcCategory", npc);
        return value(npcCategories, npc);
    }
    void setNpcSearchOrigin(RetailScriptObject npc, const RetailScriptVec3& p) override
    {
        record("setNpcSearchOrigin", npc, p);
    }
    void setNpcChaseVehicle(RetailScriptObject npc, RetailScriptObject vehicle) override
    {
        record("setNpcChaseVehicle", npc, vehicle);
    }
    void npcSetWeapon(RetailScriptObject npc, int32_t weapon) override
    {
        record("npcSetWeapon", npc, weapon);
    }
    void npcEquipWeapon(RetailScriptObject npc, bool a, bool b) override
    {
        record("npcEquipWeapon", npc, a, b);
    }
    void npcSetPath(RetailScriptObject npc, RetailScriptObject path) override
    {
        record("npcSetPath", npc, path);
    }
    RetailScriptObject npcPath(RetailScriptObject npc) override
    {
        record("npcPath", npc);
        return value(npcPaths, npc);
    }
    int32_t npcWaypoint(RetailScriptObject npc) override
    {
        record("npcWaypoint", npc);
        return value(waypoints, npc);
    }
    void npcLoopPath(RetailScriptObject npc, bool loop) override
    {
        record("npcLoopPath", npc, loop);
    }
    void npcTagForKill(RetailScriptObject npc, bool tag) override
    {
        record("npcTagForKill", npc, tag);
    }
    void npcAttackTarget(RetailScriptObject npc, RetailScriptObject target) override
    {
        record("npcAttackTarget", npc, target);
    }
    uint32_t vehicleFlags(RetailScriptObject vehicle) override
    {
        record("vehicleFlags", vehicle);
        return value(vehicleFlagValues, vehicle);
    }
    void setVehicleFlags(RetailScriptObject vehicle, uint32_t flags) override
    {
        record("setVehicleFlags", vehicle, flags);
        vehicleFlagValues[vehicle] = flags;
    }
    void setVehicleAiTarget(RetailScriptObject vehicle, RetailScriptObject target) override
    {
        record("setVehicleAiTarget", vehicle, target);
    }
    float vehicleCruiseSpeed(RetailScriptObject vehicle) override
    {
        record("vehicleCruiseSpeed", vehicle);
        return cruiseSpeedValue;
    }
    void setVehicleTargetSpeed(RetailScriptObject vehicle, float speed) override
    {
        record("setVehicleTargetSpeed", vehicle, speed);
    }
    int32_t vehicleAiState(RetailScriptObject vehicle) override
    {
        record("vehicleAiState", vehicle);
        return value(aiStates, vehicle, zeroWorld ? 0 : -1);
    }
    bool vehicleExploding(RetailScriptObject vehicle) override
    {
        record("vehicleExploding", vehicle);
        return {};
    }
    bool vehicleExplosionFinished(RetailScriptObject vehicle) override
    {
        record("vehicleExplosionFinished", vehicle);
        return {};
    }
    uint8_t vehicleEventFlags(RetailScriptObject vehicle) override
    {
        record("vehicleEventFlags", vehicle);
        return {};
    }
    void setVehicleEventFlags(RetailScriptObject vehicle, uint8_t flags) override
    {
        record("setVehicleEventFlags", vehicle, flags);
    }
    std::array<bool, 4> vehicleWheelContacts(RetailScriptObject vehicle) override
    {
        record("vehicleWheelContacts", vehicle);
        return {};
    }
    float vehicleSkid(RetailScriptObject vehicle) override
    {
        record("vehicleSkid", vehicle);
        return {};
    }
    RetailScriptObject vehiclePath(RetailScriptObject vehicle) override
    {
        record("vehiclePath", vehicle);
        return {};
    }
    int32_t vehicleWaypoint(RetailScriptObject vehicle) override
    {
        record("vehicleWaypoint", vehicle);
        return {};
    }
    void vehicleSetPath(RetailScriptObject vehicle, RetailScriptObject path) override
    {
        record("vehicleSetPath", vehicle, path);
    }
    void vehicleLoopPath(RetailScriptObject vehicle, bool loop) override
    {
        record("vehicleLoopPath", vehicle, loop);
    }
    void vehicleTagForKill(RetailScriptObject vehicle, bool tag) override
    {
        record("vehicleTagForKill", vehicle, tag);
    }
    void vehicleSetSpeed(RetailScriptObject vehicle) override
    {
        record("vehicleSetSpeed", vehicle);
    }
    void vehicleDriveTo(RetailScriptObject vehicle, const RetailScriptVec3& p, bool flag) override
    {
        record("vehicleDriveTo", vehicle, p, flag);
    }
    void vehicleExplode(RetailScriptObject vehicle) override
    {
        record("vehicleExplode", vehicle);
    }
    void vehicleStartDriving(RetailScriptObject vehicle) override
    {
        record("vehicleStartDriving", vehicle);
    }
    float vehicleHealth(RetailScriptObject vehicle) override
    {
        record("vehicleHealth", vehicle);
        return {};
    }
    int32_t pathSize(RetailScriptObject path) override
    {
        record("pathSize", path);
        return value(pathSizes, path);
    }
    int32_t checkpointRadius(RetailScriptObject checkpoint) override
    {
        record("checkpointRadius", checkpoint);
        return value(radii, checkpoint);
    }
    int32_t checkpointMinimumWanted(RetailScriptObject checkpoint) override
    {
        record("checkpointMinimumWanted", checkpoint);
        return zeroWorld ? 0 : -1;
    }
    int32_t checkpointMaximumWanted(RetailScriptObject checkpoint) override
    {
        record("checkpointMaximumWanted", checkpoint);
        return zeroWorld ? 0 : -1;
    }
    bool checkpointStopsPlayer(RetailScriptObject checkpoint) override
    {
        record("checkpointStopsPlayer", checkpoint);
        return {};
    }
    void shopLock(RetailScriptObject shop) override
    {
        record("shopLock", shop);
    }
    void shopUnlock(RetailScriptObject shop) override
    {
        record("shopUnlock", shop);
    }
    void shopTrigger(RetailScriptObject shop, bool value) override
    {
        record("shopTrigger", shop, value);
    }
    bool shopTriggered(RetailScriptObject shop) override
    {
        record("shopTriggered", shop);
        return false;
    }
    RetailScriptObject lockTarget() override
    {
        record("lockTarget");
        return {};
    }
    uint32_t playerFlags() override
    {
        record("playerFlags");
        return playerFlagsValue;
    }
    void setPlayerFlags(uint32_t flags) override
    {
        record("setPlayerFlags", flags);
        playerFlagsValue = flags;
    }
    int32_t playerContext() override
    {
        record("playerContext");
        return currentContext;
    }
    void playerAddPhotoTarget(RetailScriptObject target) override
    {
        record("playerAddPhotoTarget", target);
    }
    void playerAttack(bool flag) override
    {
        record("playerAttack", flag);
    }
    void setPlayerPendingVehicle(RetailScriptObject vehicle) override
    {
        record("setPlayerPendingVehicle", vehicle);
    }
    void setPlayerCheckpointObject(RetailScriptObject object) override
    {
        record("setPlayerCheckpointObject", object);
    }
    int32_t playerCarState() override
    {
        record("playerCarState");
        return carState;
    }
    void setPlayerCarState(int32_t state) override
    {
        record("setPlayerCarState", state);
        carState = state;
    }
    void playerInitDriving(bool flag) override
    {
        record("playerInitDriving", flag);
    }
    void playerStopDriving(int32_t carState, bool instant) override
    {
        record("playerStopDriving", carState, instant);
    }
    void playerFinishedStopDriving() override
    {
        record("playerFinishedStopDriving");
    }
    void playerSwitchContext(int32_t context, bool flag) override
    {
        record("playerSwitchContext", context, flag);
        currentContext = context;
    }
    int32_t playerAmbientSound() override
    {
        record("playerAmbientSound");
        return {};
    }
    void aiAddNpc(RetailScriptObject npc, int32_t state) override
    {
        record("aiAddNpc", npc, state);
    }
    void aiAddVehicle(RetailScriptObject vehicle, int32_t state) override
    {
        record("aiAddVehicle", vehicle, state);
    }
    void aiRemoveNpc(RetailScriptObject npc) override
    {
        record("aiRemoveNpc", npc);
    }
    void aiRemoveVehicle(RetailScriptObject vehicle) override
    {
        record("aiRemoveVehicle", vehicle);
    }
    void setSceneCamera(RetailScriptObject camera) override
    {
        record("setSceneCamera", camera);
    }
    void cameraEnterMode(int32_t mode, RetailScriptObject target, float seconds, int32_t flag) override
    {
        record("cameraEnterMode", mode, target, seconds, flag);
    }
    void setTouchScreenInputs(bool enabled) override
    {
        record("setTouchScreenInputs", enabled);
    }
    void setTextId(int32_t slot, int32_t textId, int32_t* layout) override
    {
        record("setTextId", slot, textId, layout);
        if (zeroWorld) return; texts[slot] = textId; if (layout) *layout = 200;
    }
    void setTextString(int32_t slot, const std::string& text) override
    {
        record("setTextString", slot, text);
    }
    int32_t textId(int32_t slot) override
    {
        record("textId", slot);
        return value(texts, slot, zeroWorld ? 0 : -1);
    }
    void showDialogArrow() override
    {
        record("showDialogArrow");
    }
    void hideDialogArrow() override
    {
        record("hideDialogArrow");
    }
    int32_t dialogBottomLimit() override
    {
        record("dialogBottomLimit");
        return {};
    }
    void setTutorialIds(int32_t title, int32_t text) override
    {
        record("setTutorialIds", title, text);
    }
    void menuPopTo(const std::string& state, bool a, bool b) override
    {
        record("menuPopTo", state, a, b);
    }
    void menuPopAll(bool flag) override
    {
        record("menuPopAll", flag);
    }
    void menuPush(const std::string& state, bool flag) override
    {
        record("menuPush", state, flag);
    }
    int32_t menuDepth() override
    {
        record("menuDepth");
        return 0;
    }
    int32_t menuStateDepth(const std::string& state) override
    {
        record("menuStateDepth", state);
        return 0;
    }
    void pushBlockingTutorial() override
    {
        record("pushBlockingTutorial");
    }
    void screenDimensions(int32_t& width, int32_t& height) override
    {
        record("screenDimensions", width, height);
        if (!zeroWorld) { width = 480; height = 320; }
    }
    void hudLimitToWeapon(int32_t weapon) override
    {
        record("hudLimitToWeapon", weapon);
    }
    void hudSwitchWeapon(int32_t weapon) override
    {
        record("hudSwitchWeapon", weapon);
    }
    void hudShowSpyGauge(bool show) override
    {
        record("hudShowSpyGauge", show);
    }
    void hudSetSpyGauge(float fraction) override
    {
        record("hudSetSpyGauge", fraction);
    }
    void hudBlink(int32_t element) override
    {
        record("hudBlink", element);
    }
    void hudShow() override
    {
        record("hudShow");
    }
    void setIntroAnimation(int32_t animation) override
    {
        record("setIntroAnimation", animation);
    }
    void setDialogCharacterAnimation(int32_t animation) override
    {
        record("setDialogCharacterAnimation", animation);
    }
    int32_t unlockWeapon(int32_t weapon) override
    {
        record("unlockWeapon", weapon);
        return zeroWorld ? 0 : weapon;
    }
    int32_t weaponLimitedTo(int32_t context) override
    {
        record("weaponLimitedTo", context);
        return zeroWorld ? 0 : -1;
    }
    void placeItem(int32_t item, const RetailScriptVec3& p) override
    {
        record("placeItem", item, p);
    }
    void removeAllPlacedItems() override
    {
        record("removeAllPlacedItems");
    }
    void setFactionAsEnemy(int32_t faction) override
    {
        record("setFactionAsEnemy", faction);
    }
    void recordEndChapter() override
    {
        record("recordEndChapter");
    }
    void controlLock() override
    {
        record("controlLock");
    }
    void controlUnlock() override
    {
        record("controlUnlock");
    }
    uint32_t lrand48() override
    {
        record("lrand48");
        return randomValue;
    }
    void raiseNpcDespawn(RetailScriptObject npc) override
    {
        record("raiseNpcDespawn", npc);
    }
    void refreshEvents() override
    {
        record("refreshEvents");
    }
    void soundStop(int32_t sound, int32_t a, int32_t fadeMs) override
    {
        record("soundStop", sound, a, fadeMs);
    }
    void setSoundUnknown140(bool value) override
    {
        record("setSoundUnknown140", value);
    }
    void soundPlayEx(int32_t sound, bool loop, float volume, int32_t fadeMs, bool flag, float pitch) override
    {
        record("soundPlayEx", sound, loop, volume, fadeMs, flag, pitch);
    }
    void soundPlayPriority(int32_t sound, bool flag) override
    {
        record("soundPlayPriority", sound, flag);
    }
    int32_t wantedLevel() override
    {
        record("wantedLevel");
        return wanted;
    }
    void setWantedLevel(int32_t level) override
    {
        record("setWantedLevel", level);
        wanted = level;
    }
    void processWantedLevel() override
    {
        record("processWantedLevel");
    }
    void storeWantedLevel() override
    {
        record("storeWantedLevel");
    }
    void resetWantedLevel() override
    {
        record("resetWantedLevel");
    }
    void lockWantedLevel(int32_t value) override
    {
        record("lockWantedLevel", value);
    }
    void unlockWantedLevel() override
    {
        record("unlockWantedLevel");
    }
    void restoreWantedLevel() override
    {
        record("restoreWantedLevel");
    }
    int32_t raceState() override
    {
        record("raceState");
        return 0;
    }
    void raceReset() override
    {
        record("raceReset");
    }
    bool raceEvaluate() override
    {
        record("raceEvaluate");
        return raceRuns;
    }
    bool racePlayerWinner() override
    {
        record("racePlayerWinner");
        return raceWon;
    }
    void raceReady() override
    {
        record("raceReady");
    }
    void raceGo() override
    {
        record("raceGo");
    }
    void raceSetPlayerPath(RetailScriptObject path) override
    {
        record("raceSetPlayerPath", path);
    }
    void raceAddOpponent(RetailScriptObject vehicle, RetailScriptObject path, float speed) override
    {
        record("raceAddOpponent", vehicle, path, speed);
    }
    int32_t missionState() override
    {
        record("missionState");
        return mission;
    }
    int32_t missionLastObjectiveText() override
    {
        record("missionLastObjectiveText");
        return lastObjective;
    }
    void missionUpdate(int32_t elapsed) override
    {
        record("missionUpdate", elapsed);
    }
    void missionIdle() override
    {
        record("missionIdle");
    }
    void missionStart(int32_t id, int32_t duration) override
    {
        record("missionStart", id, duration);
    }
    void missionObjective(int32_t textId, bool silent) override
    {
        record("missionObjective", textId, silent);
        if (!zeroWorld) lastObjective = textId;
    }
    void missionMessage(int32_t textId) override
    {
        record("missionMessage", textId);
    }
    void missionOver() override
    {
        record("missionOver");
    }
    void missionFail() override
    {
        record("missionFail");
    }
    void missionClearConditions() override
    {
        record("missionClearConditions");
    }
    void missionResumeFadeOut() override
    {
        record("missionResumeFadeOut");
    }
    void missionSkipFadeOut() override
    {
        record("missionSkipFadeOut");
    }
    void missionRegisterCondition(const RetailScriptCondition& condition) override
    {
        record("missionRegisterCondition", condition);
    }
    int32_t cinematicState() override
    {
        record("cinematicState");
        return cinematic;
    }
    void setManagerState(int32_t state) override
    {
        record("setManagerState", state);
        if (!zeroWorld) cinematic = state;
    }
    bool tutorialsEnabled() override
    {
        record("tutorialsEnabled");
        return true;
    }
    bool screenPressed() override
    {
        record("screenPressed");
        return pressed;
    }
    void moveObject(RetailScriptObject object, RetailScriptObject target) override
    {
        record("moveObject", object, target);
    }
    void displayOnMinimap(RetailScriptObject object, bool visible, bool flag) override
    {
        record("displayOnMinimap", object, visible, flag);
    }
    void saveGame() override
    {
        record("saveGame");
    }
};

RetailScriptCommand cmd(int32_t opcode, std::vector<std::string> strings = {}, std::vector<int32_t> ints = {})
{
    // Arguments follow the loadCommand Read order of the opcode schema.
    const auto* info = findRetailScriptOpcode(opcode);
    require(info != nullptr, "unknown test opcode");
    RetailScriptCommand c;
    c.opcode = opcode;
    size_t s = 0, i = 0;
    int argument = 1;
    for (const char* kind = info->operands; *kind; ++kind, ++argument) {
        if (*kind == 'S') c.strings[argument] = strings.at(s++);
        else c.integers[argument] = ints.at(i++);
    }
    require(s == strings.size() && i == ints.size(), "test operand count");
    return c;
}

using Program = std::vector<std::vector<RetailScriptCommand>>;
using State = RetailScriptVm::State;

struct Snap {
    int32_t index, counter, state;
};

void expectSnap(const RetailScriptVm& vm, uint32_t id, const Snap& want, const std::string& where)
{
    const Snap got{vm.commandIndex(id), vm.counter(id), static_cast<int32_t>(vm.state(id))};
    require(got.index == want.index && got.counter == want.counter && got.state == want.state,
            where + ": got " + std::to_string(got.index) + "/" + std::to_string(got.counter) + "/" +
                std::to_string(got.state) + " want " + std::to_string(want.index) + "/" +
                std::to_string(want.counter) + "/" + std::to_string(want.state));
}

void testOpcodeTable()
{
    const auto& table = retailScriptOpcodes();
    require(table.size() == 97, "loadCommand constructs 97 opcodes");
    std::set<int32_t> seen;
    for (const auto& info : table) {
        require(seen.insert(info.opcode).second, "duplicate opcode");
        require(info.branch >= 0x339cb9 && info.branch < 0x339cb9 + 0x315c, "branch outside executeCommand");
    }
    require(findRetailScriptOpcode(5)->branch == 0x33b6be, "opcode 5 branch 0x0033b6be (existing citation)");
    require(findRetailScriptOpcode(64)->branch == findRetailScriptOpcode(105)->branch, "64/105 share a branch");
    require(findRetailScriptOpcode(4)->branch == 0x339cda && findRetailScriptOpcode(9)->branch == 0x339cda,
            "4 and 9 take the default branch");
    for (int32_t op : {10, 11, 14, 19, 20, 27, 28, 30, 31, 40, 50, 51, 54, 58, 59, 75, 78, 92, 93, 94, 95})
        require(findRetailScriptOpcode(op) == nullptr, "opcode without a loadCommand case");
}

void testUnboundHost()
{
    RetailScriptVm vm({{cmd(57, {}, {10})}});
    bool threw = false;
    try { vm.execute(0, 10); } catch (const RetailScriptError&) { threw = true; }
    require(threw, "unbound host must be a checked error");
}

void testDecodeSchema()
{
    CityScriptProgram program(1);
    // Opcode 24 MoveTo: two DataStream strings; opcode 10 has no loadCommand case.
    std::vector<uint8_t> payload = {0, 0, 0, 2, 'A', 0, 0, 0, 0, 3, 'B', 'C', 0, 9, 9};
    program[0].push_back({24, payload});
    program[0].push_back({10, {}});
    program[0].push_back({57, {0xff, 0xff, 0xff, 0xff}});
    RetailScriptDecodeReport report;
    const auto decoded = decodeRetailScriptProgram(program, &report);
    require(report.records == 3 && report.commands == 2 && report.dropped == 1, "unknown opcode dropped");
    require(report.trailingBytes == 2, "trailing bytes counted");
    require(decoded[0][0].text(1) == "A" && decoded[0][0].text(2) == "BC", "string operands");
    require(decoded[0][1].number(1) == -1 && decoded[0][1].sourceIndex == 2, "signed int operand and index");
    program[0].push_back({57, {0, 0}});
    bool threw = false;
    try { decodeRetailScriptProgram(program); } catch (const RetailScriptError&) { threw = true; }
    require(threw, "truncated payload must fail");
}

// Oracle: completion tick count of Wait(duration) with a fixed elapsed.
void testWait()
{
    const struct { int32_t duration, elapsed, ticks; } cases[] = {
        {400, 100, 6}, {0, 100, 2}, {400, 33, 14}, {1, 1, 3}, {0, 0, -1}};
    for (const auto& c : cases) {
        RecordingHost host;
        RetailScriptVm vm({{cmd(57, {}, {c.duration}), cmd(57, {}, {99999})}});
        vm.bind(&host);
        vm.setState(0, State::running, RetailScriptVm::anyContext);
        int32_t ticks = -1;
        for (int t = 0; t < 40; ++t) {
            vm.execute(0, c.elapsed);
            if (vm.commandIndex(0) == 1) { ticks = t + 1; break; }
        }
        require(ticks == c.ticks, "Wait(" + std::to_string(c.duration) + ") with elapsed " +
                std::to_string(c.elapsed) + " took " + std::to_string(ticks));
    }
}

std::vector<RetailScriptCommand> script33Slice()
{
    return {cmd(25, {"Player", "Marker_Pedro_C3M1_02C"}), cmd(57, {}, {700}),
            cmd(7, {"cut_gesture_comehere2", "move_idle", "Latisha_00"}), cmd(57, {}, {300}),
            cmd(56, {}, {0, 3, 0x600f}), cmd(57, {}, {400}), cmd(5, {"Player"}),
            cmd(24, {"Marker_Pedro_C3M1_02A", "Player"}), cmd(57, {}, {500})};
}

// Oracle: retail Script 33 commands 42-50 at 100 ms ticks. The player moves
// (flags240 & 0xfe) until stopTick; the screen is pressed from tick 20.
std::vector<Snap> runScript33(std::vector<RetailScriptCommand> commands, int stopTick, RecordingHost& host,
                              std::vector<std::vector<std::string>>* logs = nullptr)
{
    host.add("Marker_Pedro_C3M1_02C");
    host.add("Marker_Pedro_C3M1_02A");
    host.add("Latisha_00");
    host.enabled.insert(host.playerObject);
    RetailScriptVm vm({std::move(commands)});
    vm.bind(&host);
    vm.setState(0, State::running, RetailScriptVm::anyContext);
    host.playerFlagsValue = 2;
    std::vector<Snap> result;
    for (int t = 0; t < 40; ++t) {
        if (t == stopTick) host.playerFlagsValue = 0;
        host.pressed = t >= 20;
        host.log.clear();
        vm.execute(0, 100);
        if (logs) logs->push_back(host.log);
        result.push_back({vm.commandIndex(0), vm.counter(0), static_cast<int32_t>(vm.state(0))});
        if (vm.state(0) == State::locked) break;
    }
    return result;
}

std::vector<Snap> expectedScript33(bool late)
{
    std::vector<Snap> e;
    for (int t = 0; t <= 7; ++t) e.push_back({1, 700 - 100 * t, 2});
    for (int c : {300, 200, 100, 0}) e.push_back({3, c, 2});
    e.push_back({4, 0, 2});
    for (int t = 13; t <= 19; ++t) e.push_back({4, -100, 2});
    for (int c : {400, 300, 200, 100, 0}) e.push_back({5, c, 2});
    if (late) for (int t = 25; t <= 29; ++t) e.push_back({6, -1, 2});
    for (int c : {500, 400, 300, 200, 100, 0}) e.push_back({8, c, 2});
    e.push_back({0, -1, 0});
    return e;
}

void compare(const std::vector<Snap>& got, const std::vector<Snap>& want, const std::string& name)
{
    require(got.size() == want.size(), name + ": tick count " + std::to_string(got.size()));
    for (size_t i = 0; i < got.size(); ++i)
        require(got[i].index == want[i].index && got[i].counter == want[i].counter && got[i].state == want[i].state,
                name + ": tick " + std::to_string(i) + " got " + std::to_string(got[i].index) + "/" +
                    std::to_string(got[i].counter) + "/" + std::to_string(got[i].state));
}

void testScript33(const std::vector<RetailScriptCommand>& commands, const std::string& name)
{
    {
        RecordingHost host;
        std::vector<std::vector<std::string>> logs;
        compare(runScript33(commands, 3, host, &logs), expectedScript33(false), name + " stopped early");
        // Tick 0 (oracle order): GetFront, setTurnDirection, GetPosition, walkToLocation, refresh.
        const std::vector<std::string> first = {"player", "gameObjectByName Marker_Pedro_C3M1_02C false",
            "front Marker_Pedro_C3M1_02C", "setTurnDirection Player -0/-0/-0", "position Marker_Pedro_C3M1_02C",
            "walkToLocation Player 0/0/0", "refreshEvents"};
        require(logs[0].size() >= first.size(), name + ": tick 0 log");
        for (size_t i = 0; i < first.size(); ++i)
            require(logs[0][i] == first[i], name + ": tick 0 call " + std::to_string(i) + " " + logs[0][i]);
        // Tick 25: Wait(400) ends, WaitForStop passes and MoveTo runs in the same tick (oracle:
        // three refreshes, moveObject(Player, Marker_Pedro_C3M1_02A) after both GetPosition calls).
        size_t refresh = 0, move = 0;
        for (const auto& entry : logs[25]) {
            refresh += entry == "refreshEvents";
            move += entry == "moveObject Player Marker_Pedro_C3M1_02A";
        }
        require(refresh == 3 && move == 1, name + ": tick 25 same-timestamp order");
        require(logs[31].back() == "saveGame", name + ": finalize saves");
    }
    {
        RecordingHost host;
        compare(runScript33(commands, 30, host), expectedScript33(true), name + " stopped late");
    }
}

// Oracle: script 0 plays 2, script 2 plays 1. Parent links persist after
// finalize, so the chain restarts; update order is script index order.
void testChildren()
{
    RecordingHost host;
    RetailScriptVm vm({{cmd(1, {}, {2}), cmd(57, {}, {0}), cmd(4)}, {cmd(57, {}, {100})},
                       {cmd(57, {}, {0}), cmd(1, {}, {1})}});
    vm.bind(&host);
    vm.setState(0, State::running, RetailScriptVm::anyContext);
    const Snap expected[8][3] = {
        {{1, -1, 3}, {0, -1, 0}, {0, 0, 2}},  {{1, -1, 2}, {0, -1, 2}, {0, -1, 0}},
        {{1, 0, 2}, {0, 100, 2}, {0, -1, 0}}, {{0, -1, 0}, {0, 0, 2}, {0, -1, 0}},
        {{0, -1, 0}, {0, -1, 0}, {0, 0, 2}},  {{0, -1, 2}, {0, -1, 2}, {0, -1, 0}},
        {{1, -1, 3}, {0, 100, 2}, {0, 0, 2}}, {{1, -1, 2}, {0, 0, 2}, {0, -1, 0}}};
    const size_t saves[8] = {0, 0, 0, 1, 0, 0, 0, 0};
    for (int t = 0; t < 8; ++t) {
        host.log.clear();
        vm.executeRunningScripts(100);
        for (uint32_t id = 0; id < 3; ++id)
            expectSnap(vm, id, expected[t][id], "children tick " + std::to_string(t) + " script " + std::to_string(id));
        require(host.count("saveGame") == saves[t], "children saves tick " + std::to_string(t));
    }
    require(vm.parent(1) == 2u && vm.parent(2) == 0u, "parent links persist");
}

// Oracle: nextCommand(67) from index 0 skips two Waits with elapsed 0.
void testReachCommand()
{
    RecordingHost host;
    RetailScriptVm vm({{cmd(57, {}, {1000}), cmd(57, {}, {2000}), cmd(67), cmd(57, {}, {5})}});
    vm.bind(&host);
    vm.setState(0, State::running, RetailScriptVm::anyContext);
    require(vm.nextCommand(0, 67), "nextCommand reached opcode 67");
    expectSnap(vm, 0, {2, -1, 2}, "reach");
    require(!vm.areBlockingCommandsSkipped() && vm.manager().commandCursor == 0, "cursor restored");
    require(host.count("refreshEvents") == 2 && host.count("missionUpdate 0") == 1, "reach refresh/update");
    require(host.log.back() == "missionUpdate 0", "resumeBlockingCommands updates the mission last");
    // Checkpoints stop the skip while the mission state is 0.
    RecordingHost h2;
    RetailScriptVm vm2({{cmd(57, {}, {1000}), cmd(64, {"Checkpoint"}), cmd(67)}});
    vm2.bind(&h2);
    vm2.setState(0, State::running, RetailScriptVm::anyContext);
    require(!vm2.nextCommand(0, 67), "checkpoint blocks reach");
    expectSnap(vm2, 0, {1, -1, 2}, "reach checkpoint");
}

// Oracle: freezeRunningScripts(script 0, AnyContext) then unlockFrozenScripts.
void testFreeze()
{
    RecordingHost host;
    RetailScriptVm vm({{cmd(57, {}, {1000})}, {cmd(57, {}, {1000})}, {cmd(57, {}, {1000})}});
    vm.bind(&host);
    vm.setState(0, State::running, RetailScriptVm::anyContext);
    vm.setState(1, State::running, RetailScriptVm::anyContext);
    vm.setState(2, State::running, 1); // player context 0: frozen with context 1
    require(vm.state(2) == State::frozen && vm.context(2) == 1, "context mismatch freezes");
    vm.freezeRunningScripts(0u, RetailScriptVm::anyContext);
    require(vm.state(0) == State::running && vm.state(1) == State::frozen && vm.state(2) == State::frozen, "freeze");
    vm.unlockFrozenScripts();
    require(vm.state(1) == State::running && vm.state(2) == State::frozen, "unlock same context only");
}

// OG-708: a checkpoint that ends in every +372. Getting in (1..5) and pulling the driver out (12, 13) go on: +312 and +372
// stay. On foot and on the way out the statements are the original's (+368, +312, flag 0x1000, then +372 = 0
// or stopDriving(7)).
void testCheckpointCarStates()
{
    for (const uint8_t opcode : {uint8_t(64), uint8_t(105)})
        for (int32_t state = 0; state <= 16; ++state) {
            RecordingHost host;
            const Object checkpoint = host.add("Checkpoint", 3);
            host.metatypes[checkpoint] = 18;
            host.radii[checkpoint] = 300;
            host.positions[checkpoint] = {5000.0f, 0.0f, 0.0f};
            host.carState = state;
            host.playerFlagsValue = 0x1001u;
            RetailScriptVm vm({{cmd(opcode, opcode == 64 ? std::vector<std::string>{"Checkpoint"} : std::vector<std::string>{"Checkpoint", "Car"})}});
            vm.bind(&host);
            vm.setState(0, State::running, RetailScriptVm::anyContext);
            const std::string at = "OG-708: opcode " + std::to_string(opcode) + ", +372 " + std::to_string(state);
            vm.executeRunningScripts(33);
            require(vm.state(0) == State::running && host.count("setPlayer") == 0, at + ": the checkpoint is far away");
            host.positions[checkpoint] = {100.0f, 0.0f, 0.0f};
            host.log.clear();
            vm.executeRunningScripts(33);
            const bool gettingIn = (state >= 1 && state <= 5) || state == 12 || state == 13;
            const bool gettingOut = state > 5 && !gettingIn;
            require(vm.state(0) == State::locked && host.playerFlagsValue == 1u &&
                        host.count("setPlayerCheckpointObject") == 1, at + ": the checkpoint ends");
            require(host.count("setPlayerPendingVehicle") == (gettingIn ? 0u : 1u), at + ": +312");
            require(host.count("setPlayerCarState 0") == (state == 0 ? 1u : 0u), at + ": the +372 store");
            require(host.count("playerStopDriving 7 true") == (gettingOut ? 1u : 0u) &&
                        host.count("playerStopDriving") == (gettingOut ? 1u : 0u), at + ": stopDriving");
        }
}

// OG-702: a VM with an owner runs on it without a binding, and on no other host: the script keeps the checkpoint it
// waits at (Script +0x44) as the owner's object, which another host cannot release.
void testOwner()
{
    const auto rejected = [](const auto& call) {
        try { call(); } catch (const RetailScriptError&) { return true; }
        return false;
    };
    RecordingHost owner, other;
    const Object checkpoint = owner.add("Checkpoint", 3);
    owner.positions[checkpoint] = {5000.0f, 0.0f, 0.0f};
    CityScriptProgram program(1);
    program[0].push_back({64, {0, 0, 0, 11, 'C', 'h', 'e', 'c', 'k', 'p', 'o', 'i', 'n', 't', 0}});
    RetailScriptExecution scripts(program);
    auto& vm = scripts.vm();
    vm.bind(&other);
    require(rejected([&] { vm.setOwner(owner); }), "an owner beside another bound host");
    vm.bind(nullptr);
    vm.setOwner(owner);
    vm.setOwner(owner);
    require(rejected([&] { vm.setOwner(other); }), "a second owner");
    require(rejected([&] { vm.bind(&other); }) && !vm.boundHost(), "another host bound to an owned VM");
    vm.bind(&owner);
    require(vm.boundHost() == &owner, "the owner can be bound");
    vm.bind(nullptr);
    // ScriptManager::update with nothing bound: the script waits, its checkpoint is enabled and on the MiniMap.
    const auto waits = [&](const std::string& what) {
        vm.executeRunningScripts(33);
        require(vm.state(0) == State::running && vm.commandIndex(0) == 0 && owner.enabled.count(checkpoint) &&
                owner.log.end() != std::find(owner.log.begin(), owner.log.end(), "displayOnMinimap Checkpoint true true"),
                "the script waits at its checkpoint " + what);
        owner.log.clear();
    };
    const auto released = [&](const std::string& what) {
        require(!owner.enabled.count(checkpoint) && owner.count("displayOnMinimap Checkpoint false true") == 1, what);
        owner.log.clear();
    };
    scripts.unlock(0, RetailScriptVm::anyContext, 0);
    waits("after unlock");
    // PlayerTest::switchContext 0x301a75: freezeRunningScripts(0, old context), then unlockFrozenScripts.
    scripts.freezeRunningScripts(std::nullopt, 0, 0);
    require(vm.state(0) == State::frozen && vm.context(0) == 0, "frozen with its context");
    released("the frozen script releases its checkpoint");
    owner.currentContext = 1;
    scripts.unlockFrozenScripts(1);
    require(vm.state(0) == State::frozen, "a script of the city stays frozen in the prison");
    owner.currentContext = 0;
    scripts.unlockFrozenScripts(0);
    waits("again after the way back");
    require(scripts.reset(0, true) == 0 && vm.state(0) == State::locked, "resetGame locks the script");
    released("Script::rewind releases the checkpoint");
    require(other.log.empty(), "the other host is never called");
    // Hooks for an owned VM would be ignored: refused.
    const RetailMissionHooks hooks;
    require(rejected([&] { scripts.tick(33, 0, {}, {}, {}, false, nullptr, {}, &hooks); }) &&
            rejected([&] { scripts.execute(0, 33, 0, {}, {}, {}); }), "tick and execute with hooks on an owned VM");
}

// Script::rewind 0x003399f1 reverts per-object actions of an interrupted script.
void testRewindActions()
{
    RecordingHost host;
    const Object npc = host.add("Npc", 5);
    host.add("Marker");
    const Object shop = host.add("Shop", 13);
    host.npcCategories[npc] = 0xffffffffu;
    RetailScriptVm vm({{cmd(21, {"Marker", "Npc"}), cmd(85, {"Npc"}), cmd(76, {"Shop"}), cmd(80, {}, {3}),
                        cmd(57, {}, {1000})}});
    vm.bind(&host);
    vm.setState(0, State::running, RetailScriptVm::anyContext);
    vm.execute(0, 10);
    require(vm.commandIndex(0) == 4 && vm.manager().taggedCount == 1, "actions applied");
    require(vm.objectActions(0).at(npc) == (1 | 32) && vm.objectActions(0).at(shop) == 8 &&
            vm.objectActions(0).at(0) == 128, "action bits");
    require(host.enabled.count(npc) == 1, "Enable enabled the NPC");
    host.log.clear();
    vm.rewindRunningScripts();
    require(host.enabled.count(npc) == 0 && host.count("npcTagForKill Npc false") == 1 &&
            host.count("shopUnlock Shop") == 1 && host.count("hudLimitToWeapon") == 0, "rewind reverts");
    require(vm.commandIndex(0) == 0 && vm.objectActions(0).empty() && vm.manager().taggedCount == 0 &&
            vm.state(0) == State::running, "rewind resets the script");
    require(host.log.back() == "missionIdle", "rewindRunningScripts idles the mission");
}

// WaitForStop 0x33b6be in every object category. The Player waits on PlayerTest +0xf0 & 0xfe (0x33bf7c), category 1
// on Character +0xec & 0xfe (0x33c850), 2 and 3 on GetSpeed() == 0 (__aeabi_fcmpeq 0x33b704), 5 on NPC +0x164 bit
// 0x4000 (0x33bbd4); any other category goes on at once (0x33c848, 0x33bbca).
void testWaitForStop()
{
    struct Row { int32_t category; uint32_t flags; float speed; bool goesOn; };
    std::vector<Row> rows{{1, 0xffffff01u, 100, true}, {5, 0x4000u, 100, true}, {5, 0xffffbfffu, 0, false}};
    for (uint32_t bit = 2; bit <= 0x80; bit <<= 1) rows.push_back({1, bit, 0, false});
    for (const int32_t category : {2, 3}) {
        for (const float speed : {0.f, -0.f}) rows.push_back({category, UINT32_MAX, speed, true});
        for (const float speed : {1.f, -1.f, std::numeric_limits<float>::denorm_min(),
                                  std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
            rows.push_back({category, 0, speed, false});
    }
    for (const int32_t category : {-1, 0, 4, 6, 13}) rows.push_back({category, UINT32_MAX, 100, true});
    const auto waits = [](RecordingHost& host, const std::string& name, bool goesOn, const std::string& where) {
        RetailScriptVm vm({{cmd(5, {name}), cmd(57, {}, {99999})}});
        vm.bind(&host);
        vm.setState(0, State::running, RetailScriptVm::anyContext);
        vm.execute(0, 10);
        vm.execute(0, 10);
        require((vm.commandIndex(0) == 1) == goesOn, "WaitForStop: " + where);
    };
    for (size_t i = 0; i < rows.size(); ++i) {
        RecordingHost host;
        const Object object = host.add("Object", rows[i].category);
        host.moveFlags[object] = host.npcFlagValues[object] = rows[i].flags;
        host.speeds[object] = rows[i].speed;
        waits(host, "Object", rows[i].goesOn, "category " + std::to_string(rows[i].category) + ", row " + std::to_string(i));
    }
    for (uint32_t bit = 1; bit <= 0x100; bit <<= 1) {
        RecordingHost host;
        host.names["Player"] = host.playerObject;
        host.playerFlagsValue = bit;
        waits(host, "Player", (bit & 0xfeu) == 0, "Player flag " + std::to_string(bit));
    }
}

// Script::rewind 0x3399f1 over an object that the script enabled: it is disabled, but a living car (category 3 and not
// isDead, 0x339be2) that is the Player's getVehicle (0x339c04) while flags240 has 0x400 (0x339c1a) stays and gets
// +4 |= 0x400 (0x339c30).
void testRewindPlayerCar()
{
    struct Row { int32_t category; bool dead, playersCar; uint32_t playerFlags; bool stays; };
    for (const Row row : {Row{3, false, true, 0x400u, true}, Row{3, false, true, 0x401u, true},
                          Row{3, true, true, 0x400u, false}, Row{3, false, false, 0x400u, false},
                          Row{3, false, true, 0u, false}, Row{3, false, true, 0xfffffbffu, false},
                          Row{5, false, true, 0x400u, false}}) {
        RecordingHost host;
        host.add("Marker");
        const Object car = host.add("Car", row.category), other = host.add("Other", 3);
        RetailScriptVm vm({{cmd(21, {"Marker", "Car"}), cmd(57, {}, {99999})}});
        vm.bind(&host);
        vm.setState(0, State::running, RetailScriptVm::anyContext);
        vm.execute(0, 10);
        require(host.enabled.count(car) == 1 && vm.objectActions(0).at(car) == 1, "rewind: the script enabled the car");
        host.vehicles[host.playerObject] = row.playersCar ? car : other;
        host.playerFlagsValue = row.playerFlags;
        host.levelFlags[car] = 0x5u;
        if (row.dead) host.dead.insert(car);
        vm.rewindRunningScripts();
        const std::string at = "rewind: category " + std::to_string(row.category) + (row.dead ? ", dead" : "") +
                               (row.playersCar ? "" : ", another car") + ", flags240 " + std::to_string(row.playerFlags);
        require((host.enabled.count(car) == 1) == row.stays, at + ": disable");
        require(host.levelFlags[car] == (row.stays ? 0x405u : 0x5u), at + ": +4");
    }
}

// VehicleChasePlayer 0x33afda: the car's +344 gets 0x400800 (0x33b044, literal 0x33b36c) and then 0x200000 for an even
// lrand48 (0x33b052) or 0x100000 for an odd one (0x33b9d8); its AI target +140 is the Player's car while flags240 has 0x400
// (0x33b02a) and there is one (0x33bc5c), else the Player (0x33b032); a target gives +776 = +188 and +344 |= 0x1000
// (0x33b06c..0x33b07e). The car's AI is removed and added again in state 8 (0x33b012, 0x33b01a).
void testVehicleChasePlayer()
{
    for (const uint32_t random : {0u, 1u, 0x7ffffffeu, 0x7fffffffu})
        for (const uint32_t flags : {0u, 0x400u, 0xfffffbffu})
            for (const bool rides : {false, true})
                for (const bool present : {false, true}) {
                    RecordingHost host;
                    const Object npc = host.add("Cop", 2), car = host.add("Car", 3), own = host.add("Own", 3);
                    host.enabled.insert(npc);
                    if (!present) host.playerObject = 0;
                    host.vehicles[host.playerObject] = rides ? own : 0;
                    host.playerFlagsValue = flags;
                    host.randomValue = random;
                    host.cruiseSpeedValue = 12.5f;
                    host.vehicleFlagValues[car] = 0x3u;
                    RetailScriptVm vm({{cmd(37, {"Cop", "Car"}), cmd(57, {}, {99999})}});
                    vm.bind(&host);
                    vm.setState(0, State::running, RetailScriptVm::anyContext);
                    vm.execute(0, 10);
                    const Object target = (flags & 0x400u) && rides ? own : host.playerObject;
                    const std::string at = "VehicleChasePlayer: lrand48 " + std::to_string(random) + ", flags240 " +
                                           std::to_string(flags) + (rides ? ", in a car" : "") + (present ? "" : ", no target");
                    const uint32_t side = random % 2 ? 0x100000u : 0x200000u;
                    require(host.vehicleFlagValues[car] == (0x400803u | side | (target ? 0x1000u : 0u)), at + ": +344");
                    require(host.place("setVehicleAiTarget", car, target) != std::string::npos, at + ": +140");
                    require((host.place("setVehicleTargetSpeed", car, 12.5f) != std::string::npos) == (target != 0) &&
                                host.count("setVehicleTargetSpeed") == (target ? 1u : 0u), at + ": +776");
                    const size_t removed = host.place("aiRemoveVehicle", car);
                    require(removed != std::string::npos && host.place("aiAddVehicle", car, 8) == removed + 1, at + ": AI");
                    require(vm.commandIndex(0) == 1, at + ": one frame");
                }
}

// The wait for the race's end 0x339f64: while Race::evaluate answers true and no blocking commands are skipped it waits,
// the text of slot 12 goes once s_raceTimer is below 0 (0x339f90, 0x33cb3a), and the timer runs down (0x339f9a). Then a
// race that the Player did not win (0x33b8b6) is reset and fails the mission, and the command stays (0x33c580..0x33c5a4,
// r5 0); a won or skipped one (0x33b8c8) is reset, loses the script's action 0x40 and restores the wanted level.
void testRaceEnd()
{
    for (const bool won : {false, true})
        for (const bool skipped : {false, true}) {
            RecordingHost host;
            host.names["Path"] = host.add("Path");
            host.raceRuns = true;
            host.raceWon = won;
            RetailScriptVm vm({{cmd(102, {"Path"}), cmd(104), cmd(57, {}, {99999})}});
            vm.bind(&host);
            vm.setState(0, State::running, RetailScriptVm::anyContext);
            const std::string at = std::string("race end: ") + (won ? "won" : "lost") + (skipped ? ", skipped" : "");
            for (int frame = 0; frame < 50 && vm.commandIndex(0) == 0; ++frame) vm.execute(0, 100);
            require(vm.commandIndex(0) == 1 && vm.objectActions(0).at(0) == 64, at + ": the race is started");
            host.texts[12] = 77;
            const auto timer = vm.manager().raceTimer;
            require(timer > 0 && timer <= 2000, at + ": s_raceTimer");
            int waited = 0;
            while (vm.manager().raceTimer >= 0) {
                require(++waited <= 21, at + ": the timer runs");
                const auto before = vm.manager().raceTimer;
                vm.execute(0, 100);
                require(vm.manager().raceTimer == before - 100 && host.texts.at(12) == 77, at + ": waits with the text");
            }
            vm.execute(0, 100);
            require(host.texts.at(12) == -1 && vm.commandIndex(0) == 1, at + ": the text goes at the timer's end");
            host.texts[12] = 77;
            host.log.clear();
            if (skipped) vm.skipBlockingCommands();
            else host.raceRuns = false;
            vm.execute(0, 100);
            const bool passes = won || skipped;
            require(host.texts.at(12) == -1 && host.count("raceReset") == 1, at + ": reset");
            require(host.count("missionFail") == (passes ? 0u : 1u), at + ": missionFail");
            require(host.count("unlockWantedLevel") == (passes ? 1u : 0u), at + ": WantedLevelManager::unlock");
            require(host.count("restoreWantedLevel") == (passes ? 1u : 0u), at + ": restoreWantedLevel");
            const auto& actions = vm.objectActions(0);
            const auto race = actions.find(0);
            require((race != actions.end() && (race->second & 64) != 0) == !passes, at + ": action 0x40");
            require((vm.commandIndex(0) != 1) == passes, at + ": the command"); // a skipped script runs to its end
        }
}

// Four commands whose call-order trace (testTraceDigest) says nothing about their result: LockScript (opcode 2,
// Script::lockScript 0x33993c), StartRace's count-down (opcode 102, s_raceTimer 3000), the wait for the tagged kills (opcode
// 91, ScriptManager +96, 0x33a470) and KillNPC (opcode 107, Character +0xdc = 0, 0x339f50).
void testCommandResults()
{
    {
        RecordingHost host;
        RetailScriptVm vm({{cmd(2, {}, {1}), cmd(57, {}, {99999})}, {cmd(57, {}, {99999})}});
        vm.bind(&host);
        for (uint32_t id : {0u, 1u}) vm.setState(id, State::running, RetailScriptVm::anyContext);
        vm.execute(0, 10);
        require(vm.state(1) == State::locked && vm.state(0) == State::running && vm.commandIndex(0) == 1, "LockScript");
    }
    {
        RecordingHost host;
        host.names["Path"] = host.add("Path");
        RetailScriptVm vm({{cmd(102, {"Path"}), cmd(57, {}, {99999})}});
        vm.bind(&host);
        vm.setState(0, State::running, RetailScriptVm::anyContext);
        std::vector<std::string> shown;
        for (int frame = 1; frame <= 30; ++frame) {
            host.log.clear();
            vm.execute(0, 100);
            require(vm.commandIndex(0) == 0 && host.count("raceGo") == 0 && vm.manager().raceTimer == 3000 - 100 * frame,
                    "StartRace: frame " + std::to_string(frame) + " of the count-down");
            for (const auto& entry : host.log)
                if (entry.rfind("setTextString", 0) == 0) shown.push_back(std::to_string(frame) + ":" + entry.substr(entry.rfind(' ') + 1));
        }
        require(shown == std::vector<std::string>{"1:3", "11:2", "21:1"}, "StartRace: 3, 2, 1");
        vm.execute(0, 100);
        require(vm.commandIndex(0) == 1 && host.count("raceGo") == 1 && vm.manager().raceTimer == 2000, "StartRace: go");
    }
    for (const bool skipped : {false, true}) {
        RecordingHost host;
        host.names["Car"] = host.add("Car", 3);
        host.names["Man"] = host.add("Man", 5);
        RetailScriptVm vm({{cmd(85, {"Car"}), cmd(85, {"Man"}), cmd(91), cmd(57, {}, {99999})}});
        vm.bind(&host);
        vm.setState(0, State::running, RetailScriptVm::anyContext);
        for (int frame = 0; frame < 5; ++frame) vm.execute(0, 10);
        require(vm.commandIndex(0) == 2 && vm.manager().taggedCount == 2, "the wait for the tagged kills: two live");
        vm.taggedKilled();
        vm.execute(0, 10);
        require(vm.commandIndex(0) == 2, "the wait for the tagged kills: one lives");
        if (skipped) vm.skipBlockingCommands();
        else vm.taggedKilled();
        vm.execute(0, 10);
        require(vm.commandIndex(0) != 2, skipped ? "the wait for the tagged kills: skipped" : "the wait for the tagged kills: none lives");
    }
    {
        RecordingHost host;
        const Object man = host.names["Man"] = host.add("Man", 5);
        RetailScriptVm vm({{cmd(107, {"Man"}), cmd(57, {}, {99999})}});
        vm.bind(&host);
        vm.setState(0, State::running, RetailScriptVm::anyContext);
        host.log.clear();
        vm.execute(0, 10);
        const auto killed = std::find_if(host.log.begin(), host.log.end(),
                                         [](const std::string& entry) { return entry.rfind("setHealth", 0) == 0; });
        require(man && killed != host.log.end() && killed->substr(killed->rfind(' ') + 1) == "0" && host.count("setHealth") == 1,
                "KillNPC: health 0");
    }
}

// OG-430: ScriptManager::rewindRunningScripts 0x33ec05's per-script step (0x33ec4c..0x33ecaa, read in the ARM).
void testRewindStep()
{
    const auto step = [](State state, bool parent) { return retailRewindRunningScriptStep(state, parent); };
    require(step(State::running, false).rewind && !step(State::running, false).state, "running: rewind only");
    require(step(State::running, true).rewind && step(State::running, true).state == State::locked,
            "running child: rewind, setState(0)");
    for (const bool parent : {false, true}) {
        require(step(State::frozen, parent).rewind && step(State::frozen, parent).state == State::running,
                "frozen: rewind, setState(2)");
        require(step(State::waitingForChild, parent).rewind &&
                step(State::waitingForChild, parent).state == State::running, "waiting: rewind, setState(2)");
        require(!step(State::locked, parent).rewind && !step(State::locked, parent).state, "locked: nothing");
    }
}

// OG-430: the VM's rewindRunningScripts over every state: a parent waiting for its child and a frozen script restart
// running, the running child is locked, a script of another context is left alone.
void testRewindStates()
{
    RecordingHost host;
    RetailScriptVm vm({{cmd(1, {}, {2}), cmd(57, {}, {0})}, {cmd(57, {}, {1000})},
                       {cmd(57, {}, {1000}), cmd(57, {}, {1000})}, {cmd(57, {}, {1000})}});
    vm.bind(&host);
    vm.setState(0, State::running, RetailScriptVm::anyContext);
    vm.setState(1, State::running, RetailScriptVm::anyContext);
    vm.setState(3, State::running, 1);
    vm.executeRunningScripts(100);
    vm.freezeRunningScripts(2u, RetailScriptVm::anyContext);
    require(vm.state(0) == State::waitingForChild && vm.state(1) == State::frozen && vm.state(2) == State::running &&
            vm.parent(2) == 0u && vm.state(3) == State::frozen && vm.context(3) == 1, "rewind states staged");
    host.log.clear();
    vm.rewindRunningScripts();
    require(vm.state(0) == State::running && vm.commandIndex(0) == 0, "waiting parent rewound running");
    require(vm.state(1) == State::running, "frozen script rewound running");
    require(vm.state(2) == State::locked && vm.commandIndex(2) == 0, "running child rewound locked");
    require(vm.state(3) == State::frozen && vm.context(3) == 1, "other context untouched");
    require(host.log.back() == "missionIdle", "rewind idles the mission");
    require(vm.manager().fadeTime == -999 && vm.manager().fadeIntensity == -999, "rewind fade statics");
}

// OG-430: CityRender's route script states (RetailScriptStateTable) through the route's hand-offs, and the scripts the
// rewind restarts where the paid-flag ladder chose wrongly: after script 36's closing (37 and 43, not script 36's
// entrance) and in script 32's own cinematic (script 32, not script 20's entrance).
void testRouteScriptStates()
{
    using Rewound = RetailScriptStateTable::Rewound;
    RetailScriptStateTable table;
    std::optional<int32_t> main;
    const auto handOff = [&](std::initializer_list<int32_t> unlocked) {
        if (main) table.finalize(*main);
        for (const auto id : unlocked) table.unlock(id, 0);
        main = *unlocked.begin();
    };
    handOff({18});
    require(table.rewindRunningScripts(0) == std::vector<Rewound>{{18, State::running}}, "opening rewind");
    for (const int32_t id : {25, 26, 27, 28, 29, 30, 31, 19, 20}) handOff({id});
    require(table.running() == std::vector<int32_t>{20}, "one route script runs");
    handOff({32});
    // Script 32's wait triggered and its cinematic runs: the script is still the running one.
    require(table.rewindRunningScripts(0) == std::vector<Rewound>{{32, State::running}}, "script 32 cinematic rewind");
    handOff({33});
    handOff({36, 43});
    require(table.rewindRunningScripts(0) == (std::vector<Rewound>{{36, State::running}, {43, State::running}}),
            "script 36 rewind");
    // MissionStart froze 43 (freezeRunningScripts): the rewind restarts it running.
    table.setState(43, State::frozen, RetailScriptVm::anyContext, 0);
    require(table.rewindRunningScripts(0) == (std::vector<Rewound>{{36, State::running}, {43, State::running}}),
            "frozen parallel script rewound running");
    handOff({37});
    require(table.state(36) == State::locked && table.state(43) == State::running, "script 36 finalized");
    require(table.rewindRunningScripts(0) == (std::vector<Rewound>{{37, State::running}, {43, State::running}}),
            "after paid[12] the rewind restarts 37 and 43");
    table.setState(50, State::running, 1, 0);
    require(table.state(50) == State::frozen, "another context freezes");
    require(table.rewindRunningScripts(0).size() == 2 && table.state(50) == State::frozen, "other context kept");
    bool threw = false;
    try {
        table.finalize(36);
    } catch (const RetailScriptError&) {
        threw = true;
    }
    require(threw, "finalize of a locked script fails loudly");
    table.clear();
    require(table.running().empty() && table.rewindRunningScripts(0).empty(), "resetGame clears");
}

// OG-430: the entrance each route script restarts at (cityRouteScriptEntranceWait) over a synthetic route.
void testRouteScriptEntrances()
{
    auto route = std::make_unique<CityPostFightScene::MissionCheckpoint>();
    const auto wait = [](uint8_t tag) { return std::vector<uint8_t>{tag}; };
    route->lcUnlockedScript = 25;
    route->postLcCheckpointWait = wait(25);
    route->locoUnlockedScript = 26;
    route->locoNextCheckpointWait = wait(26);
    route->cooperUnlockedScript = 27;
    route->cooperNextCheckpointWait = wait(27);
    route->brawlUnlockedScript = 28;
    route->brawlNextCheckpointWait = wait(28);
    route->basketballUnlockedScript = 29;
    route->postBasketballCheckpointWait = wait(29);
    route->deliveryUnlockedScripts = {30};
    route->elToroCheckpointWait = wait(30);
    route->elToroUnlockedScript = 31;
    route->vanEntranceWait = wait(31);
    route->vanUnlockedScript = 19;
    route->vanUnlockedWait = wait(19);
    route->script19UnlockedScript = 20;
    route->script19UnlockedWait = wait(20);
    route->script20UnlockedScript = 32;
    route->script32CheckpointWait = wait(32);
    route->script32UnlockedScript = 33;
    route->script33CheckpointWait = wait(33);
    route->script33UnlockedScripts = {36, 43};
    route->script36EntranceWait = wait(36);
    route->script33UnlockedCheckpoints[1].emplace();
    route->script36UnlockedScript = 37;
    route->script37Checkpoint.emplace();
    for (const int32_t id : {25, 26, 27, 28, 29, 30, 31, 19, 20, 32, 33, 36}) {
        const auto entrance = cityRouteScriptEntranceWait(*route, static_cast<uint32_t>(id));
        require(entrance && *entrance && **entrance == wait(static_cast<uint8_t>(id)),
                "route script " + std::to_string(id) + " entrance");
    }
    for (const int32_t id : {37, 43}) {
        const auto entrance = cityRouteScriptEntranceWait(*route, static_cast<uint32_t>(id));
        require(entrance && !*entrance, "route script " + std::to_string(id) + " keeps only its marker");
    }
    for (const int32_t id : {0, 17, 18, 44})
        require(!cityRouteScriptEntranceWait(*route, static_cast<uint32_t>(id)),
                "script " + std::to_string(id) + " is not a route entrance");
    // A wait the data did not provide never matches (a default 0 id stays unmatched).
    route->vanUnlockedWait.clear();
    require(!cityRouteScriptEntranceWait(*route, 19), "an unread entrance fails");
}

// MissionStart freezes the other running scripts; MissionOver unlocks them.
void testMissionFreeze()
{
    RecordingHost host;
    RetailScriptVm vm({{cmd(65, {}, {7}), cmd(67)}, {cmd(57, {}, {1000})}});
    vm.bind(&host);
    require(vm.missionId(0) == 7, "addCommand records the mission id");
    vm.setState(0, State::running, RetailScriptVm::anyContext);
    vm.setState(1, State::running, RetailScriptVm::anyContext);
    vm.executeRunningScripts(10);
    require(host.count("missionStart 7 -1") == 1 && vm.state(1) == State::frozen && vm.commandIndex(0) == 0,
            "MissionStart blocks and freezes");
    host.mission = 3;
    vm.executeRunningScripts(10);
    require(vm.state(1) == State::running && host.count("missionOver") == 1 && vm.state(0) == State::locked,
            "MissionOver unlocks frozen scripts");
}

void testRetailScripts(const char* root)
{
    ResourceFileSystem files(root);
    const auto program = loadCityScriptProgram(files);
    RetailScriptDecodeReport report;
    const auto scripts = decodeRetailScriptProgram(program, &report);
    require(report.commands == 12450 && !report.opcodeCounts.count(9) && !report.opcodeCounts.count(32) &&
            !report.opcodeCounts.count(33) && !report.opcodeCounts.count(98), "retail opcode set");
    require(report.scripts == 106 && report.dropped == 0 && report.trailingBytes == 0, "retail decode clean");
    require(report.opcodeCounts.size() == 93 && report.commands == report.records,
            "retail opcode coverage " + std::to_string(report.opcodeCounts.size()) + " " +
                std::to_string(report.commands) + "/" + std::to_string(report.records));
    std::cout << "retail scripts " << report.scripts << " commands " << report.commands << " opcodes "
              << report.opcodeCounts.size() << " dropped " << report.dropped << '\n';
    const auto& s33 = scripts.at(33);
    require(s33.at(47).opcode == 57 && s33.at(47).number(1) == 400, "script 33 command 47 Wait(400)");
    require(s33.at(48).opcode == 5 && s33.at(48).text(1) == "Player", "script 33 command 48 WaitForStop(Player)");
    require(s33.at(49).opcode == 24 && s33.at(49).text(1) == "Marker_Pedro_C3M1_02A" &&
            s33.at(49).text(2) == "Player", "script 33 command 49 MoveTo");
    testScript33({s33.begin() + 42, s33.begin() + 51}, "retail script 33");
    RetailScriptVm vm(scripts);
    RecordingHost host;
    vm.bind(&host);
    require(vm.activateStartupScripts() >= 1, "startup script");
}

// Differential trace mode for the review oracle (og114_trace.py): one opcode in
// a zero world, with or without skipped blocking commands, with the named
// objects in one LevelObject::s_type category.
void traceOne(std::ostream& out, const RetailScriptOpcodeInfo& info, int32_t category, bool skip)
{
    RecordingHost host;
    host.autoCreate = true;
    host.zeroWorld = true;
    host.lastObjective = 0;
    host.defaultCategory = category;
    host.categories[host.playerObject] = -1; // LevelObject::s_type[0] in the retail image
    std::vector<std::string> strings;
    std::vector<int32_t> ints;
    int argument = 1;
    for (const char* kind = info.operands; *kind; ++kind, ++argument) {
        if (*kind == 'S') strings.push_back("Obj" + std::to_string(argument));
        else ints.push_back(argument == 1 ? 1000 : argument);
    }
    if (info.opcode >= 1 && info.opcode <= 3) ints = {1};
    RetailScriptVm vm({{cmd(info.opcode, strings, ints), cmd(57, {}, {99999})}, {cmd(57, {}, {99999})}});
    vm.bind(&host);
    vm.setState(0, State::running, RetailScriptVm::anyContext);
    if (skip) vm.skipBlockingCommands();
    host.log.clear();
    std::string error;
    try { vm.execute(0, 100); } catch (const std::exception& e) { error = e.what(); }
    out << info.opcode << '/' << skip;
    if (category != -1) out << '/' << category;
    out << ' ' << vm.commandIndex(0) << (error.empty() ? "" : " !");
    for (const auto& entry : host.log) {
        const auto name = entry.substr(0, entry.find(' '));
        out << ' ' << name;
        if (name == "gameObjectByName" || name == "position") // object operand
            out << ':' << entry.substr(name.size() + 1, entry.find(' ', name.size() + 1) - name.size() - 1);
    }
    out << '\n';
}

void trace(std::ostream& out)
{
    for (const auto& info : retailScriptOpcodes())
        for (int32_t category : {-1, 1, 3, 5, 13})
            for (bool skip : {false, true}) traceOne(out, info, category, skip);
}

// The trace text matched the original-code oracle on all 970 cases
// (SCRIPT_VM.md, Evidence); its FNV-1a digest locks it against regressions.
void testTraceDigest()
{
    std::ostringstream out;
    trace(out);
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const unsigned char c : out.str()) hash = (hash ^ c) * 0x100000001b3ull;
    require(hash == 13948938028991603ull, "opcode call-order trace changed (digest " + std::to_string(hash) +
                                "); re-run the oracle comparison");
}
} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc == 2 && std::string(argv[1]) == "--trace") {
            trace(std::cout);
            return 0;
        }
        testOpcodeTable();
        testUnboundHost();
        testDecodeSchema();
        testWait();
        testScript33(script33Slice(), "script 33 slice");
        testChildren();
        testReachCommand();
        testFreeze();
        testOwner();
        testCheckpointCarStates();
        testRewindActions();
        testWaitForStop();
        testRewindPlayerCar();
        testVehicleChasePlayer();
        testRaceEnd();
        testCommandResults();
        testMissionFreeze();
        testRewindStep();
        testRewindStates();
        testRouteScriptStates();
        testRouteScriptEntrances();
        testTraceDigest();
        if (argc == 3 && std::string(argv[1]) == "--assets") testRetailScripts(argv[2]);
        std::cout << "retail_script_vm ok\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
