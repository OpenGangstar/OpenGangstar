#pragma once

// OG-270 (HOST_INVENTORY.md cluster K33, wave D): the production RetailScriptHost (retail_script_vm.h) facade over
// the K33..K38 parts. Each of the 182 RetailScriptHost methods is routed to exactly one owner:
//
//   K33 RetailWorldScriptObjects  (world_host_script_objects.h)   31 rows: level objects, GameObjectManager, Items,
//                                                                   Shops, Paths, the Lock, lrand48
//   K34 RetailWorldScriptVehicles (world_host_script_vehicles.h)  22 rows: Vehicle fields and calls,
//                                                                   PhysicAttributes::Init
//   K35 RetailWorldScriptNpcs     (world_host_script_npcs.h)      26 rows: Character / NPC calls, the AIManager
//   K36 RetailWorldScriptPlayer   (world_host_script_player.h)    19 rows: PlayerTest, controls, camera, screen,
//                                                                   WeaponManager, Factions, ISceneNode::isVisible
//   K37 RetailWorldScriptFlow     (world_host_script_flow.h)      28 rows: ScriptManager, Mission, Race (raceState
//                                                                   is Race::getState 0x33864d), events, achievements
//   K38 RetailWorldScriptUi       (world_host_script_ui.h)        23 rows: MenuManager, CHudManager, AnimObjects,
//                                                                   sound
//   RetailScriptHostWorldRows     (this file)                     33 rows no K33..K38 part owns (OG-292): 31 are
//                                                                   the original read / store / call over their
//                                                                   native owner (RetailScriptHostOwners), 2 throw
//                                                                   std::logic_error naming their original
//
// The facade adds no behaviour: a part row is the part method of the same name and signature (the parts were
// written as the facade's plain halves, OG-220..OG-225), a world row is the original over its owner, a strict row
// is the explicit stop. The K29 ScriptManager
// host (world_host_script_manager.h) is reached through the K37 part (RetailScriptFlowOwners::scriptManager:
// cinematicState / setManagerState / tutorialsEnabled) and the K38 part (the +0x28 / +0x38 AnimObjects), never
// directly from the facade.
//
// The facade is a template over the six part types so a test can put recording parts behind every row
// (tests/world_host_script_facade.cpp); production is RetailWorldScriptHost, explicitly instantiated in
// world_host_script_facade.cpp over the real parts.
//
// Composition (the session's, OG-280). The parts are borrowed (each outlives the facade). The K37 part reaches its
// sibling rows back through the facade (RetailScriptFlowFacadeWorld(RetailScriptHost &facade, session)), so it
// is bound after the facade exists:
//
//   RetailWorldSessionScriptHostOwners owners(session, camera, tutorial);
//   RetailWorldScriptHost host(owners, k33, k34, k35, k36, k38);
//   RetailScriptFlowFacadeWorld flowWorld(host, session);
//   RetailWorldScriptFlow k37(flowOwners, flowWorld);
//   host.bindFlow(k37);
//
// A K37 row before bindFlow throws (a composition error, not a game state).
//
// Consolidation target: the hook-based RetailMissionScriptHost (retail_mission.cpp, the RetailScriptExecution
// adapter over the RetailMissionHooks / RetailTravelHooks std::functions of vulkan.cpp) answers the same 182 rows
// in the city playback; port/build/reviews/OG-270/notes.md maps each of its hook / mixed / throw rows to the part
// that owns it here. Its retirement is OG-289.

#include "retail_script_vm.h"
#include "world_host_script_flow.h"
#include "world_host_script_npcs.h"
#include "world_host_script_objects.h"
#include "world_host_script_player.h"
#include "world_host_script_ui.h"
#include "world_host_script_vehicles.h"

#include <array>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

class RetailAudio;
class RetailCameraManager;
class RetailGameObjectManagerLists;
struct RetailLevelObjectTables;
class RetailMission;
class RetailMissionHost;
class RetailPlayerObject;
class RetailWantedHost;
class RetailWantedLevelManager;
class RetailWorldSession;
class RetailWorldWantedTutorial;

// The world owners of the 33 rows no K33..K38 part owns (OG-292), read at every call: the originals are globals /
// singletons. Null where the original pointer does not exist yet.
class RetailScriptHostOwners {
  public:
    virtual ~RetailScriptHostOwners() = default;
    // ScriptManager::s_playerTest 0x4ba584 (ScriptManager::findObject 0x33ed19's "Player"; set by GS3DStuff::load
    // step 11's ScriptManager::setPlayer, RetailSessionHost::scriptPlayer).
    virtual RetailPlayerObject *scriptPlayer() = 0;
    // PlayerTest::GetPlayer 0x300dc9 (PlayerTest::s_player 0x4b80e8; GS3DStuff::playerTest natively): the PlayerTest
    // field rows, as the K36 part reads them.
    virtual RetailPlayerObject *player() = 0;
    // GameObjectManager::s_gom 0x4b88b0 (NULL before GameObjectManager::Setup): its three lists.
    virtual RetailGameObjectManagerLists *gameObjectLists() = 0;
    virtual RetailLevelObjectTables &levelTables() = 0;         // LevelObject::s_type
    virtual RetailAudio &soundManager() = 0;                    // SoundManager::getInstance 0x2d40cd
    virtual RetailWantedLevelManager &wantedManager() = 0;      // WantedLevelManager::getInstance 0x2dba05
    virtual RetailWantedHost &wantedHost() = 0;                 // the K32 callees of the WantedLevelManager
    virtual RetailMission *mission() = 0;                       // ScriptManager +0x3c (getMission 0x33d08d)
    virtual RetailMissionHost &missionHost() = 0;               // K30: Mission.cpp's callees
    virtual RetailCameraManager &camera() = 0;                  // CameraManager::getInstance 0x332539
    virtual RetailWorldWantedTutorial &tutorial() = 0;          // MenuManager::setTutorialIds' owner (K38 / K42)
};

// The production owners over the world session (K01): ScriptManager::s_playerTest is the session host's
// scriptPlayer, GetPlayer GS3DStuff::playerTest, s_gom the loader's manager, s_type the session's tables, the
// SoundManager the session's K12 RetailWorldSound's RetailAudio, the WantedLevelManager the session host's (with its
// K32 wanted host), the Mission the session host's ScriptManager +0x3c with the K30 RetailWorldMissionHost. The
// application's RetailCameraManager and the session's tutorial owner (RetailWorldSessionOwners::camera /
// wantedTutorial) are borrowed: the session does not expose them (as RetailWorldSessionScriptPlayerOwners /
// RetailWorldSessionScriptUiOwners take them).
class RetailWorldSessionScriptHostOwners final : public RetailScriptHostOwners {
  public:
    RetailWorldSessionScriptHostOwners(RetailWorldSession &session, RetailCameraManager &camera,
                                       RetailWorldWantedTutorial &tutorial)
        : s(session), cameraManager(camera), tutorialOwner(tutorial) {}
    RetailPlayerObject *scriptPlayer() override;
    RetailPlayerObject *player() override;
    RetailGameObjectManagerLists *gameObjectLists() override;
    RetailLevelObjectTables &levelTables() override;
    RetailAudio &soundManager() override;
    RetailWantedLevelManager &wantedManager() override;
    RetailWantedHost &wantedHost() override;
    RetailMission *mission() override;
    RetailMissionHost &missionHost() override;
    RetailCameraManager &camera() override { return cameraManager; }
    RetailWorldWantedTutorial &tutorial() override { return tutorialOwner; }

  private:
    RetailWorldSession &s;
    RetailCameraManager &cameraManager;
    RetailWorldWantedTutorial &tutorialOwner;
};

// The 33 RetailScriptHost rows no K33..K38 part owns (OG-270), in RetailScriptHost declaration order. OG-292 routes
// 31 of them to their native owner over RetailScriptHostOwners (each is the original read, store or call: see
// world_host_script_facade.cpp); the 2 left (speed, vehicleTagForKill) throw std::logic_error naming the method and
// the original before any side effect. A NULL handle throws (the original NULL dereference); a handle of the wrong
// class throws where the original would read another class's word.
class RetailScriptHostWorldRows : public RetailScriptHost {
  public:
    struct Row {
        const char *method;   // RetailScriptHost method
        const char *original; // the original callee or field it stands for
    };
    // The rows answered over RetailScriptHostOwners (31), and the strict rows (2), in declaration order.
    static const std::vector<Row> &worldRows();
    static const std::vector<Row> &strictRows();

    RetailScriptObject player() override;
    RetailScriptObject gameObjectByName(const std::string &name, bool respawnDead) override;
    std::int32_t objectCategory(RetailScriptObject object) override;
    std::optional<std::string> objectName(RetailScriptObject object) override;
    float speed(RetailScriptObject object) override;
    std::uint32_t movementFlags(RetailScriptObject character) override;
    void walkToLocation(RetailScriptObject character, const RetailScriptVec3 &p) override;
    void runToLocation(RetailScriptObject character, const RetailScriptVec3 &p) override;
    std::uint32_t npcFlags(RetailScriptObject npc) override;
    void npcTagForKill(RetailScriptObject npc, bool tag) override;
    void vehicleTagForKill(RetailScriptObject vehicle, bool tag) override;
    std::int32_t checkpointRadius(RetailScriptObject checkpoint) override;
    std::int32_t checkpointMinimumWanted(RetailScriptObject checkpoint) override;
    std::int32_t checkpointMaximumWanted(RetailScriptObject checkpoint) override;
    bool checkpointStopsPlayer(RetailScriptObject checkpoint) override;
    std::int32_t playerContext() override;
    void setPlayerPendingVehicle(RetailScriptObject vehicle) override;
    void setPlayerCheckpointObject(RetailScriptObject object) override;
    void setSceneCamera(RetailScriptObject camera) override;
    void setTouchScreenInputs(bool enabled) override;
    void setTutorialIds(std::int32_t title, std::int32_t text) override;
    void setSoundUnknown140(bool value) override;
    void setWantedLevel(std::int32_t level) override;
    void processWantedLevel() override;
    void storeWantedLevel() override;
    void resetWantedLevel() override;
    void lockWantedLevel(std::int32_t value) override;
    void unlockWantedLevel() override;
    void restoreWantedLevel() override;
    std::int32_t missionLastObjectiveText() override;
    void missionMessage(std::int32_t textId) override;
    void missionResumeFadeOut() override;
    void missionSkipFadeOut() override;

  protected:
    explicit RetailScriptHostWorldRows(RetailScriptHostOwners &owners) : w(owners) {}
    // Throws std::logic_error "RetailScriptHost::<method>: <original> has no native owner (strict row)".
    [[noreturn]] static void strict(const char *method, const char *original);

  private:
    RetailPlayerObject &requirePlayer(const char *callee);
    // A PlayerTest +0x138 / +0x170 LevelObject* store: the native Player keeps those words by object name (the
    // RetailPlayerScriptState the K06 car interaction reads); NULL clears.
    std::optional<std::string> storedName(RetailScriptObject object, const char *callee);
    RetailScriptHostOwners &w;
};

// The facade: every other row forwards to its one part.
template <class Objects, class Vehicles, class Npcs, class Player, class Flow, class Ui>
class RetailScriptHostFacade final : public RetailScriptHostWorldRows {
  public:
    RetailScriptHostFacade(RetailScriptHostOwners &owners, Objects &objects, Vehicles &vehicles, Npcs &npcs,
                           Player &player, Ui &ui)
        : RetailScriptHostWorldRows(owners), k33(objects), k34(vehicles), k35(npcs), k36(player), k38(ui) {}
    RetailScriptHostFacade(const RetailScriptHostFacade &) = delete;
    RetailScriptHostFacade &operator=(const RetailScriptHostFacade &) = delete;

    // The K37 part (built over a RetailScriptFlowWorld that calls back into this facade). Bound once.
    void bindFlow(Flow &part) {
        if (flow)
            throw std::logic_error("RetailScriptHostFacade::bindFlow: the K37 part is already bound.");
        flow = &part;
    }

    // ---- object lookup
    std::vector<RetailScriptObject> gameObjects() override { return k33.gameObjects(); }
    // ---- LevelObject
    bool isEnabled(RetailScriptObject object) override { return k33.isEnabled(object); }
    void enable(RetailScriptObject object) override { k33.enable(object); }
    void disable(RetailScriptObject object) override { k33.disable(object); }
    bool isDead(RetailScriptObject object) override { return k33.isDead(object); }
    void showHighlight(RetailScriptObject object, std::int32_t id) override { k33.showHighlight(object, id); }
    bool isPhotographed(RetailScriptObject object) override { return k33.isPhotographed(object); }
    std::int32_t metatype(RetailScriptObject object) override { return k33.metatype(object); }
    void stop(RetailScriptObject object) override { k33.stop(object); }
    RetailScriptVec3 position(RetailScriptObject object) override { return k33.position(object); }
    RetailScriptQuaternion rotation(RetailScriptObject object) override { return k33.rotation(object); }
    void setPosition(RetailScriptObject object, const RetailScriptVec3 &value) override {
        k33.setPosition(object, value);
    }
    void setRotation(RetailScriptObject object, const RetailScriptQuaternion &value) override {
        k33.setRotation(object, value);
    }
    RetailScriptVec3 front(RetailScriptObject object) override { return k33.front(object); }
    std::uint16_t materialId(RetailScriptObject object) override { return k33.materialId(object); }
    std::uint16_t triangleId(RetailScriptObject object) override { return k33.triangleId(object); }
    void initPhysics(RetailScriptObject object, std::uint16_t material, std::uint16_t triangle,
                     const RetailScriptVec3 &position) override {
        k34.initPhysics(object, material, triangle, position);
    }
    bool sceneNodeVisible(RetailScriptObject object) override { return k36.sceneNodeVisible(object); }
    std::uint32_t objectFlags(RetailScriptObject object) override { return k33.objectFlags(object); }
    void setObjectFlags(RetailScriptObject object, std::uint32_t flags) override { k33.setObjectFlags(object, flags); }
    void setAnimation(RetailScriptObject object, const std::string &name, std::int32_t speed, bool a, bool b,
                      bool c) override {
        k33.setAnimation(object, name, speed, a, b, c);
    }
    void setNextAnimation(RetailScriptObject object, const std::string &name, std::int32_t speed, bool a, bool b,
                          bool c) override {
        k33.setNextAnimation(object, name, speed, a, b, c);
    }
    void setNextAnimationIndex(RetailScriptObject object, std::int32_t id, std::int32_t speed, bool a, bool b,
                               bool c) override {
        k33.setNextAnimationIndex(object, id, speed, a, b, c);
    }
    void setAnimationSpeedMultiplier(RetailScriptObject object, std::int32_t speed) override {
        k33.setAnimationSpeedMultiplier(object, speed);
    }
    // ---- Character
    RetailScriptObject vehicle(RetailScriptObject character) override { return k35.vehicle(character); }
    void setTurnDirection(RetailScriptObject character, const RetailScriptVec3 &d) override {
        k35.setTurnDirection(character, d);
    }
    void startTurn(RetailScriptObject character, float speed) override { k35.startTurn(character, speed); }
    void initInVehicle(RetailScriptObject character, RetailScriptObject vehicle) override {
        k35.initInVehicle(character, vehicle);
    }
    void goToVehicle(RetailScriptObject character, RetailScriptObject vehicle, bool a, bool b, bool c,
                     bool d) override {
        k35.goToVehicle(character, vehicle, a, b, c, d);
    }
    void getOutOfVehicle(RetailScriptObject character, bool a, bool b) override {
        k35.getOutOfVehicle(character, a, b);
    }
    void setFollowTarget(RetailScriptObject character, RetailScriptObject target) override {
        k35.setFollowTarget(character, target);
    }
    void setHealth(RetailScriptObject character, std::int32_t health) override { k35.setHealth(character, health); }
    void setTarget(RetailScriptObject character, RetailScriptObject target) override {
        k35.setTarget(character, target);
    }
    // ---- NPC
    void setNpcFlags(RetailScriptObject npc, std::uint32_t flags) override { k35.setNpcFlags(npc, flags); }
    std::int32_t npcFaction(RetailScriptObject npc) override { return k35.npcFaction(npc); }
    void setNpcFaction(RetailScriptObject npc, std::int32_t faction) override { k35.setNpcFaction(npc, faction); }
    std::uint32_t npcCategory(RetailScriptObject npc) override { return k35.npcCategory(npc); }
    void setNpcSearchOrigin(RetailScriptObject npc, const RetailScriptVec3 &p) override {
        k35.setNpcSearchOrigin(npc, p);
    }
    void setNpcChaseVehicle(RetailScriptObject npc, RetailScriptObject vehicle) override {
        k35.setNpcChaseVehicle(npc, vehicle);
    }
    void npcSetWeapon(RetailScriptObject npc, std::int32_t weapon) override { k35.npcSetWeapon(npc, weapon); }
    void npcEquipWeapon(RetailScriptObject npc, bool a, bool b) override { k35.npcEquipWeapon(npc, a, b); }
    void npcSetPath(RetailScriptObject npc, RetailScriptObject path) override { k35.npcSetPath(npc, path); }
    RetailScriptObject npcPath(RetailScriptObject npc) override { return k35.npcPath(npc); }
    std::int32_t npcWaypoint(RetailScriptObject npc) override { return k35.npcWaypoint(npc); }
    void npcLoopPath(RetailScriptObject npc, bool loop) override { k35.npcLoopPath(npc, loop); }
    void npcAttackTarget(RetailScriptObject npc, RetailScriptObject target) override {
        k35.npcAttackTarget(npc, target);
    }
    // ---- Vehicle
    std::uint32_t vehicleFlags(RetailScriptObject vehicle) override { return k34.vehicleFlags(vehicle); }
    void setVehicleFlags(RetailScriptObject vehicle, std::uint32_t flags) override {
        k34.setVehicleFlags(vehicle, flags);
    }
    void setVehicleAiTarget(RetailScriptObject vehicle, RetailScriptObject target) override {
        k34.setVehicleAiTarget(vehicle, target);
    }
    float vehicleCruiseSpeed(RetailScriptObject vehicle) override { return k34.vehicleCruiseSpeed(vehicle); }
    void setVehicleTargetSpeed(RetailScriptObject vehicle, float speed) override {
        k34.setVehicleTargetSpeed(vehicle, speed);
    }
    std::int32_t vehicleAiState(RetailScriptObject vehicle) override { return k34.vehicleAiState(vehicle); }
    bool vehicleExploding(RetailScriptObject vehicle) override { return k34.vehicleExploding(vehicle); }
    bool vehicleExplosionFinished(RetailScriptObject vehicle) override { return k34.vehicleExplosionFinished(vehicle); }
    std::uint8_t vehicleEventFlags(RetailScriptObject vehicle) override { return k34.vehicleEventFlags(vehicle); }
    void setVehicleEventFlags(RetailScriptObject vehicle, std::uint8_t flags) override {
        k34.setVehicleEventFlags(vehicle, flags);
    }
    std::array<bool, 4> vehicleWheelContacts(RetailScriptObject vehicle) override {
        return k34.vehicleWheelContacts(vehicle);
    }
    float vehicleSkid(RetailScriptObject vehicle) override { return k34.vehicleSkid(vehicle); }
    RetailScriptObject vehiclePath(RetailScriptObject vehicle) override { return k34.vehiclePath(vehicle); }
    std::int32_t vehicleWaypoint(RetailScriptObject vehicle) override { return k34.vehicleWaypoint(vehicle); }
    void vehicleSetPath(RetailScriptObject vehicle, RetailScriptObject path) override {
        k34.vehicleSetPath(vehicle, path);
    }
    void vehicleLoopPath(RetailScriptObject vehicle, bool loop) override { k34.vehicleLoopPath(vehicle, loop); }
    void vehicleSetSpeed(RetailScriptObject vehicle) override { k34.vehicleSetSpeed(vehicle); }
    void vehicleDriveTo(RetailScriptObject vehicle, const RetailScriptVec3 &p, bool flag) override {
        k34.vehicleDriveTo(vehicle, p, flag);
    }
    void vehicleExplode(RetailScriptObject vehicle) override { k34.vehicleExplode(vehicle); }
    void vehicleStartDriving(RetailScriptObject vehicle) override { k34.vehicleStartDriving(vehicle); }
    float vehicleHealth(RetailScriptObject vehicle) override { return k34.vehicleHealth(vehicle); }
    // ---- Path / Checkpoint / Shop / Lock
    std::int32_t pathSize(RetailScriptObject path) override { return k33.pathSize(path); }
    void shopLock(RetailScriptObject shop) override { k33.shopLock(shop); }
    void shopUnlock(RetailScriptObject shop) override { k33.shopUnlock(shop); }
    void shopTrigger(RetailScriptObject shop, bool value) override { k33.shopTrigger(shop, value); }
    bool shopTriggered(RetailScriptObject shop) override { return k33.shopTriggered(shop); }
    RetailScriptObject lockTarget() override { return k33.lockTarget(); }
    // ---- PlayerTest
    std::uint32_t playerFlags() override { return k36.playerFlags(); }
    void setPlayerFlags(std::uint32_t flags) override { k36.setPlayerFlags(flags); }
    void playerAddPhotoTarget(RetailScriptObject target) override { k36.playerAddPhotoTarget(target); }
    void playerAttack(bool flag) override { k36.playerAttack(flag); }
    std::int32_t playerCarState() override { return k36.playerCarState(); }
    void setPlayerCarState(std::int32_t state) override { k36.setPlayerCarState(state); }
    void playerInitDriving(bool flag) override { k36.playerInitDriving(flag); }
    void playerStopDriving(std::int32_t carState, bool instant) override { k36.playerStopDriving(carState, instant); }
    void playerFinishedStopDriving() override { k36.playerFinishedStopDriving(); }
    void playerSwitchContext(std::int32_t context, bool flag) override { k36.playerSwitchContext(context, flag); }
    std::int32_t playerAmbientSound() override { return k36.playerAmbientSound(); }
    // ---- AI
    void aiAddNpc(RetailScriptObject npc, std::int32_t state) override { k35.aiAddNpc(npc, state); }
    void aiAddVehicle(RetailScriptObject vehicle, std::int32_t state) override { k35.aiAddVehicle(vehicle, state); }
    void aiRemoveNpc(RetailScriptObject npc) override { k35.aiRemoveNpc(npc); }
    void aiRemoveVehicle(RetailScriptObject vehicle) override { k35.aiRemoveVehicle(vehicle); }
    // ---- Camera
    void cameraEnterMode(std::int32_t mode, RetailScriptObject target, float seconds, std::int32_t flag) override {
        k36.cameraEnterMode(mode, target, seconds, flag);
    }
    // ---- Menu / HUD / text
    void setTextId(std::int32_t slot, std::int32_t textId, std::int32_t *layout) override {
        k38.setTextId(slot, textId, layout);
    }
    void setTextString(std::int32_t slot, const std::string &text) override { k38.setTextString(slot, text); }
    std::int32_t textId(std::int32_t slot) override { return k38.textId(slot); }
    void showDialogArrow() override { k38.showDialogArrow(); }
    void hideDialogArrow() override { k38.hideDialogArrow(); }
    std::int32_t dialogBottomLimit() override { return k38.dialogBottomLimit(); }
    void menuPopTo(const std::string &state, bool a, bool b) override { k38.menuPopTo(state, a, b); }
    void menuPopAll(bool flag) override { k38.menuPopAll(flag); }
    void menuPush(const std::string &state, bool flag) override { k38.menuPush(state, flag); }
    std::int32_t menuDepth() override { return k38.menuDepth(); }
    std::int32_t menuStateDepth(const std::string &state) override { return k38.menuStateDepth(state); }
    void pushBlockingTutorial() override { k38.pushBlockingTutorial(); }
    void screenDimensions(std::int32_t &width, std::int32_t &height) override { k36.screenDimensions(width, height); }
    void hudLimitToWeapon(std::int32_t weapon) override { k38.hudLimitToWeapon(weapon); }
    void hudSwitchWeapon(std::int32_t weapon) override { k38.hudSwitchWeapon(weapon); }
    void hudShowSpyGauge(bool show) override { k38.hudShowSpyGauge(show); }
    void hudSetSpyGauge(float fraction) override { k38.hudSetSpyGauge(fraction); }
    void hudBlink(std::int32_t element) override { k38.hudBlink(element); }
    void hudShow() override { k38.hudShow(); }
    void setIntroAnimation(std::int32_t animation) override { k38.setIntroAnimation(animation); }
    void setDialogCharacterAnimation(std::int32_t animation) override { k38.setDialogCharacterAnimation(animation); }
    // ---- Weapons / items / factions / achievements / controls
    std::int32_t unlockWeapon(std::int32_t weapon) override { return k36.unlockWeapon(weapon); }
    std::int32_t weaponLimitedTo(std::int32_t context) override { return k36.weaponLimitedTo(context); }
    void placeItem(std::int32_t item, const RetailScriptVec3 &p) override { k33.placeItem(item, p); }
    void removeAllPlacedItems() override { k33.removeAllPlacedItems(); }
    void setFactionAsEnemy(std::int32_t faction) override { k36.setFactionAsEnemy(faction); }
    void recordEndChapter() override { k37().recordEndChapter(); }
    void controlLock() override { k36.controlLock(); }
    void controlUnlock() override { k36.controlUnlock(); }
    std::uint32_t lrand48() override { return k33.lrand48(); }
    void raiseNpcDespawn(RetailScriptObject npc) override { k37().raiseNpcDespawn(npc); }
    void refreshEvents() override { k37().refreshEvents(); }
    // ---- Sound
    void soundStop(std::int32_t sound, std::int32_t a, std::int32_t fadeMs) override {
        k38.soundStop(sound, a, fadeMs);
    }
    void soundPlayEx(std::int32_t sound, bool loop, float volume, std::int32_t fadeMs, bool flag,
                     float pitch) override {
        k38.soundPlayEx(sound, loop, volume, fadeMs, flag, pitch);
    }
    void soundPlayPriority(std::int32_t sound, bool flag) override { k38.soundPlayPriority(sound, flag); }
    // ---- Wanted level
    std::int32_t wantedLevel() override { return k37().wantedLevel(); }
    // ---- Race
    std::int32_t raceState() override { return k37().raceState(); }
    void raceReset() override { k37().raceReset(); }
    bool raceEvaluate() override { return k37().raceEvaluate(); }
    bool racePlayerWinner() override { return k37().racePlayerWinner(); }
    void raceReady() override { k37().raceReady(); }
    void raceGo() override { k37().raceGo(); }
    void raceSetPlayerPath(RetailScriptObject path) override { k37().raceSetPlayerPath(path); }
    void raceAddOpponent(RetailScriptObject vehicle, RetailScriptObject path, float speed) override {
        k37().raceAddOpponent(vehicle, path, speed);
    }
    // ---- Mission and ScriptManager world state
    std::int32_t missionState() override { return k37().missionState(); }
    void missionUpdate(std::int32_t elapsed) override { k37().missionUpdate(elapsed); }
    void missionIdle() override { k37().missionIdle(); }
    void missionStart(std::int32_t id, std::int32_t duration) override { k37().missionStart(id, duration); }
    void missionObjective(std::int32_t textId, bool silent) override { k37().missionObjective(textId, silent); }
    void missionOver() override { k37().missionOver(); }
    void missionFail() override { k37().missionFail(); }
    void missionClearConditions() override { k37().missionClearConditions(); }
    void missionRegisterCondition(const RetailScriptCondition &condition) override {
        k37().missionRegisterCondition(condition);
    }
    std::int32_t cinematicState() override { return k37().cinematicState(); }
    void setManagerState(std::int32_t state) override { k37().setManagerState(state); }
    bool tutorialsEnabled() override { return k37().tutorialsEnabled(); }
    bool screenPressed() override { return k37().screenPressed(); }
    void moveObject(RetailScriptObject object, RetailScriptObject target) override { k37().moveObject(object, target); }
    void displayOnMinimap(RetailScriptObject object, bool visible, bool flag) override {
        k37().displayOnMinimap(object, visible, flag);
    }
    void saveGame() override { k37().saveGame(); }

  private:
    Flow &k37() {
        if (!flow)
            throw std::logic_error("RetailScriptHost K37 row before bindFlow: the K37 RetailWorldScriptFlow part is "
                                   "not composed yet.");
        return *flow;
    }

    Objects &k33;
    Vehicles &k34;
    Npcs &k35;
    Player &k36;
    Flow *flow = nullptr;
    Ui &k38;
};

// The production RetailScriptHost over the real K33..K38 parts.
using RetailWorldScriptHost = RetailScriptHostFacade<RetailWorldScriptObjects, RetailWorldScriptVehicles,
                                                     RetailWorldScriptNpcs, RetailWorldScriptPlayer,
                                                     RetailWorldScriptFlow, RetailWorldScriptUi>;
extern template class RetailScriptHostFacade<RetailWorldScriptObjects, RetailWorldScriptVehicles,
                                             RetailWorldScriptNpcs, RetailWorldScriptPlayer, RetailWorldScriptFlow,
                                             RetailWorldScriptUi>;
