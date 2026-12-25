#pragma once

// OG-224 (HOST_INVENTORY.md cluster K37, wave D): the K37 part of the RetailScriptHost facade, the Script VM
// (retail_script_vm.h) callees on ScriptManager, Mission, Race, EventManager, AchievementManager and the
// WantedLevelManager. K33 is the facade owner of RetailScriptHost; the facade links only once the K33..K38
// parts exist, so this file holds the K37 part as a plain class whose methods are the 27 K37 RetailScriptHost
// overrides (same names and signatures; the K33 pattern, OG-220). The production RetailScriptHost is still
// the hook-based RetailMissionScriptHost (retail_mission.cpp): it is the consolidation target this part
// replaces. Each method and its native owner:
//
//   recordEndChapter       AchievementManager::recordEndChapter 0x345a21 (incrementStat(24, 1)):
//                          RetailAchievementState::recordChapterEnd (K13)
//   raiseNpcDespawn        EventManager::raise 0x35494d of EvNPCDespawn {id 18, target +8}: RetailEventManager::raise
//                          of RetailAiEvent(18, 0, target) (the world_host_npc despawn event)
//   refreshEvents          EventManager::refresh 0x3548d9: RetailEventManager::refresh
//   wantedLevel            WantedLevelManager::getInstance 0x2dba05 +8: RetailWantedLevelManager::level
//   raceReset / raceEvaluate / racePlayerWinner / raceReady / raceGo / raceSetPlayerPath / raceAddOpponent
//                          Race::reset 0x3386c9 / evaluate 0x338891 / isPlayerWinner 0x338639 / ready 0x338651 /
//                          go 0x338659 / setPlayerPath 0x33875d / addOpponent 0x3387f9 on ScriptManager +0x44
//                          (created by ScriptManager::loadMissions 0x33e91d): ported here over RetailScriptFlowRace;
//                          their LevelObject / Vehicle / Path / AIManager / SoundManager callees go to the sibling
//                          parts through RetailScriptFlowWorld (the same RetailScriptHost methods)
//   missionState / missionUpdate  Mission::getState 0x335c99 / Mission::update 0x3365f1 on +0x3c: the K29
//                          RetailScriptManagerHost (OG-216 RetailWorldScriptManagerHost; NULL +0x3c throws there)
//   missionIdle / missionStart / missionObjective / missionOver / missionFail / missionClearConditions /
//   missionRegisterCondition  ScriptManager 0x33d2e1 / 0x33e8e9 / 0x33e8d5 / 0x33e889 / 0x33e8ad / 0x33e855 /
//                          0x33e869: `if (mission) mission->...` over the session's RetailMission and the K30
//                          RetailMissionHost (world_host_mission.h); missionOver stores bIsInCutscene = 0 through
//                          RetailMissionHost::clearInCutscene; the conditions go through
//                          retailMissionRegisterCondition / retailMissionClearConditions into the K30 host's
//                          RetailMissionConditions (OG-265: MissionConditionSetUsUpTheBomb 0x337bc9 is
//                          RetailSetUsUpTheBomb over vehicleExplode; DriveWell / SetUsUpTheBomb need no name)
//   cinematicState / setManagerState / tutorialsEnabled  ScriptManager +0x10 / setState 0x33f1ed / +0x4e: the K29
//                          RetailScriptManagerHost (setState throws there: OG-216)
//   screenPressed          ScriptManager +0x18 (checkScreenPress 0x33f4c9's stored result): the K30 host's
//                          RetailWorldMissionHost::lastScreenPress
//   moveObject             ScriptManager::moveObject 0x33f0f9 (ported here; callees through RetailScriptFlowWorld)
//   displayOnMinimap       ScriptManager::displayOnMinimap 0x33e975: retailScriptManagerDisplayOnMinimap over the
//                          CHudManager +0x88 MiniMap
//   saveGame               ScriptManager::saveGame 0x33e8fd (SaveGame; SampleAndSave(GetDefaultFilename()) 0x344821):
//                          the K30 RetailMissionHost::sampleAndSave (RetailSaveGame over the K41 save source)

#include "retail_mission.h"
#include "retail_mission_lifecycle.h"
#include "retail_script_vm.h"
#include "world_host_wanted.h" // OG-175: RetailWorldDriveWellVehicles

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>

class RetailAchievementState;
class RetailEventManager;
class RetailLevelObject;
class RetailMiniMap;
class RetailPlayerObject;
class RetailVehicle;
class RetailWorldSession;

// The handle of a kept object, or 0 when it has been destroyed (RetailScriptFlowWorld::keepObject, OG-753).
using RetailKeptScriptObject = std::function<RetailScriptObject()>;

// The callees of the ported ScriptManager::moveObject / Race functions on level objects. The first block is the
// RetailScriptHost methods of the sibling facade parts (K33 objects, K34 physics, K35 vehicles / paths, K36
// player / AI / sound, K37 displayOnMinimap), with the same names and signatures; the second block is the
// callees that are no RetailScriptHost method (each names its original).
class RetailScriptFlowWorld {
  public:
    virtual ~RetailScriptFlowWorld() = default;
    // ---- RetailScriptHost methods
    virtual RetailScriptObject player() = 0;                          // PlayerTest::GetPlayer 0x300dc9 (+4 base)
    virtual RetailScriptObject gameObjectByName(const std::string &name, bool respawnDead) = 0;
    virtual std::int32_t objectCategory(RetailScriptObject object) = 0; // LevelObject::s_type[+0x24]
    virtual std::optional<std::string> objectName(RetailScriptObject object) = 0;
    virtual bool isEnabled(RetailScriptObject object) = 0;            // LevelObject::isEnabled 0x31683d
    virtual void enable(RetailScriptObject object) = 0;               // vt+0x74
    virtual void disable(RetailScriptObject object) = 0;              // vt+0x78
    virtual void showHighlight(RetailScriptObject object, std::int32_t id) = 0; // LevelObject::showHighlight 0x316d09
    virtual RetailScriptVec3 position(RetailScriptObject object) = 0;         // vt+0x30 GetPosition
    virtual RetailScriptQuaternion rotation(RetailScriptObject object) = 0;   // vt+0x34 GetRotation
    virtual void setPosition(RetailScriptObject object, const RetailScriptVec3 &value) = 0;        // vt+0x40
    virtual void setRotation(RetailScriptObject object, const RetailScriptQuaternion &value) = 0;  // vt+0x48
    virtual std::uint16_t materialId(RetailScriptObject object) = 0;  // vt+0x28 GetMatID
    virtual std::uint16_t triangleId(RetailScriptObject object) = 0;  // vt+0x2c GetTriID
    virtual void initPhysics(RetailScriptObject object, std::uint16_t material, std::uint16_t triangle,
                             const RetailScriptVec3 &position) = 0;  // +0x18 PhysicAttributes::Init 0x3200f9
    virtual RetailScriptObject vehicle(RetailScriptObject character) = 0; // getVehicle (PlayerTest 0x301231)
    virtual void setVehicleTargetSpeed(RetailScriptObject vehicle, float speed) = 0; // Vehicle +776
    virtual RetailScriptObject vehiclePath(RetailScriptObject vehicle) = 0;   // Vehicle::getPathToFollow 0x307f29
    virtual std::int32_t vehicleWaypoint(RetailScriptObject vehicle) = 0;    // Vehicle::getCurrentWaypoint 0x307f39
    virtual void vehicleSetPath(RetailScriptObject vehicle, RetailScriptObject path) = 0; // setPathToFollow 0x307f69
    virtual void vehicleSetSpeed(RetailScriptObject vehicle) = 0;            // Vehicle::setSpeed 0x30bccd
    virtual std::int32_t pathSize(RetailScriptObject path) = 0;              // Path::getSize 0x300b11
    virtual std::int32_t checkpointRadius(RetailScriptObject checkpoint) = 0; // Checkpoint +0x54
    virtual std::uint32_t playerFlags() = 0;                                 // PlayerTest +0xf0 flags240
    virtual void setPlayerPendingVehicle(RetailScriptObject vehicle) = 0;    // PlayerTest +312
    virtual std::int32_t playerCarState() = 0;                               // PlayerTest +372
    virtual void setPlayerCarState(std::int32_t state) = 0;                  // PlayerTest +372
    virtual void playerStopDriving(std::int32_t carState, bool instant) = 0; // PlayerTest::stopDriving 0x304701
    virtual void playerFinishedStopDriving() = 0;                            // PlayerTest::finishedStopDriving 0x301df9
    virtual void aiAddVehicle(RetailScriptObject vehicle, std::int32_t state) = 0; // AIManager::addAI 0x340305
    virtual void aiRemoveVehicle(RetailScriptObject vehicle) = 0;            // AIManager::removeAI 0x340671
    virtual void setSoundUnknown140(bool value) = 0;                         // SoundManager +140
    virtual void soundPlayEx(std::int32_t sound, bool loop, float volume, std::int32_t fadeMs, bool flag,
                             float pitch) = 0;                               // SoundManager::playEx 0x352b69
    virtual void displayOnMinimap(RetailScriptObject object, bool visible, bool flag) = 0; // 0x33e975 (K37)
    // ---- callees that are no RetailScriptHost method
    virtual bool pathWaypoint(RetailScriptObject path, std::int32_t index, RetailScriptVec3 &point) = 0; // 0x300b15
    virtual std::uint32_t vehicleFlags344(RetailScriptObject vehicle) = 0;   // Vehicle +344
    virtual void setVehicleFlags344(RetailScriptObject vehicle, std::uint32_t flags) = 0;
    virtual void playerSetVehicle(RetailScriptObject vehicle) = 0;           // PlayerTest::setVehicle 0x301f01 (vt+0x10)
    virtual void playerTeleportTo(RetailScriptObject target) = 0;            // PlayerTest::teleportTo 0x304895
    // The Vehicle* MissionConditionDriveWell(Vehicle*) 0x337151 keeps (RetailDriveWellVehicleOf<RetailVehicle>).
    virtual RetailDriveWellVehicle &driveWellVehicle(RetailScriptObject vehicle) = 0;
    // OG-265: Vehicle::explode 0x3130a1 on the Vehicle* MissionConditionSetUsUpTheBomb 0x337bc9 keeps (+8).
    virtual void vehicleExplode(RetailScriptObject vehicle) = 0;
    // OG-748: PlayerTest::addPhotoTarget 0x300f49, made by MissionConditionPhotographQuickly's ctor 0x3374b5.
    virtual void playerAddPhotoTarget(RetailScriptObject target) = 0;
    // OG-753: the LevelObject* a mission condition keeps until its destructor. The returned function gives the object, or 0
    // once it was destroyed (the original would call the freed object).
    virtual RetailKeptScriptObject keepObject(RetailScriptObject object) = 0;
};

// RetailScriptFlowWorld in production: the RetailScriptHost methods go to the facade (which owns the sibling
// parts), the others to their native owners over the world session: RetailPath::getWaypoint,
// RetailVehicle::aiFlags (+344), RetailPlayerObject::setVehicleWord (setVehicle 0x301f01 by identity) and
// RetailPlayerObject::teleportTo (the destination's GetRotation / GetPosition / GetMatID / GetTriID read
// through the facade), RetailDriveWellVehicleOf<RetailVehicle> (owned here, one per Vehicle).
class RetailScriptFlowFacadeWorld final : public RetailScriptFlowWorld {
  public:
    RetailScriptFlowFacadeWorld(RetailScriptHost &facade, RetailWorldSession &session);
    ~RetailScriptFlowFacadeWorld() override;
    RetailScriptObject player() override;
    RetailScriptObject gameObjectByName(const std::string &name, bool respawnDead) override;
    std::int32_t objectCategory(RetailScriptObject object) override;
    std::optional<std::string> objectName(RetailScriptObject object) override;
    bool isEnabled(RetailScriptObject object) override;
    void enable(RetailScriptObject object) override;
    void disable(RetailScriptObject object) override;
    void showHighlight(RetailScriptObject object, std::int32_t id) override;
    RetailScriptVec3 position(RetailScriptObject object) override;
    RetailScriptQuaternion rotation(RetailScriptObject object) override;
    void setPosition(RetailScriptObject object, const RetailScriptVec3 &value) override;
    void setRotation(RetailScriptObject object, const RetailScriptQuaternion &value) override;
    std::uint16_t materialId(RetailScriptObject object) override;
    std::uint16_t triangleId(RetailScriptObject object) override;
    void initPhysics(RetailScriptObject object, std::uint16_t material, std::uint16_t triangle,
                     const RetailScriptVec3 &position) override;
    RetailScriptObject vehicle(RetailScriptObject character) override;
    void setVehicleTargetSpeed(RetailScriptObject vehicle, float speed) override;
    RetailScriptObject vehiclePath(RetailScriptObject vehicle) override;
    std::int32_t vehicleWaypoint(RetailScriptObject vehicle) override;
    void vehicleSetPath(RetailScriptObject vehicle, RetailScriptObject path) override;
    void vehicleSetSpeed(RetailScriptObject vehicle) override;
    std::int32_t pathSize(RetailScriptObject path) override;
    std::int32_t checkpointRadius(RetailScriptObject checkpoint) override;
    std::uint32_t playerFlags() override;
    void setPlayerPendingVehicle(RetailScriptObject vehicle) override;
    std::int32_t playerCarState() override;
    void setPlayerCarState(std::int32_t state) override;
    void playerStopDriving(std::int32_t carState, bool instant) override;
    void playerFinishedStopDriving() override;
    void aiAddVehicle(RetailScriptObject vehicle, std::int32_t state) override;
    void aiRemoveVehicle(RetailScriptObject vehicle) override;
    void setSoundUnknown140(bool value) override;
    void soundPlayEx(std::int32_t sound, bool loop, float volume, std::int32_t fadeMs, bool flag,
                     float pitch) override;
    void displayOnMinimap(RetailScriptObject object, bool visible, bool flag) override;
    bool pathWaypoint(RetailScriptObject path, std::int32_t index, RetailScriptVec3 &point) override;
    std::uint32_t vehicleFlags344(RetailScriptObject vehicle) override;
    void setVehicleFlags344(RetailScriptObject vehicle, std::uint32_t flags) override;
    void playerSetVehicle(RetailScriptObject vehicle) override;
    void playerTeleportTo(RetailScriptObject target) override;
    RetailDriveWellVehicle &driveWellVehicle(RetailScriptObject vehicle) override;
    void vehicleExplode(RetailScriptObject vehicle) override; // the facade's (K34 RetailVehicle::explode)
    void playerAddPhotoTarget(RetailScriptObject target) override; // the facade's (K35 RetailPlayerObject::photoTargets)
    RetailKeptScriptObject keepObject(RetailScriptObject object) override;
    // OG-486: the live DriveWell adapter over `vehicle` (RetailWorldDriveWellVehicles::find), or null. OG-475's
    // release on every GameObjectManager destroy is gone: ScriptManager::unload 0x33fcb0 now deletes the Mission and
    // its conditions before GS3DStuff::unload's Clear, and RetailWorldSession guards the other destroys (see
    // RetailWorldSession::levelObjectDestroyGuard), so a read of a destroyed car throws again (OG-472).
    const RetailDriveWellVehicle *driveWellAdapterOf(const RetailVehicle &vehicle) const;

  private:
    RetailScriptHost &h;
    RetailWorldSession &s;
    // OG-175: the one RetailDriveWellVehicleOf owner (world_host_wanted.h), one adapter per Vehicle.
    RetailWorldDriveWellVehicles<RetailVehicle> driveWell;
};

// The ScriptManager / application owners of the K37 callees, read at every call (the originals are globals
// and ScriptManager fields).
class RetailScriptFlowOwners {
  public:
    virtual ~RetailScriptFlowOwners() = default;
    virtual RetailAchievementState &achievements() = 0;     // AchievementManager (K13)
    virtual RetailEventManager &events() = 0;               // Application +0x38 EventManager
    virtual RetailWantedLevelManager &wantedManager() = 0;  // WantedLevelManager::getInstance 0x2dba05
    virtual const RetailWantedState &wantedState() = 0;     // the same manager (MissionConditionDriveWell's reads)
    virtual RetailMission *mission() = 0;                   // ScriptManager +0x3c (NULL before loadMissions)
    virtual bool raceCreated() = 0;                         // ScriptManager +0x44 != NULL (loadMissions)
    virtual RetailMissionHost &missionHost() = 0;           // K30: Mission's callees
    virtual RetailMissionConditions &conditions() = 0;      // K30: the Mission +0xc4 condition objects
    virtual bool screenPressResult() = 0;                   // ScriptManager +0x18
    virtual RetailScriptManagerHost &scriptManager() = 0;   // K29: ScriptManager +0x10 / setState / +0x4e
    virtual RetailMiniMap *minimap() = 0;                   // Application +0x4c CHudManager +0x88, or NULL
    // OG-242: Application::GetHudManager()'s +152 SpyGauge, which new MissionConditionDriveWell 0x337151 binds.
    virtual RetailSpyGaugeHud &spyGaugeHud() = 0;
};

// The production owners over the world session (K01): host() (the ScriptManager +0x3c Mission, +0x44 Race,
// the EventManager and WantedLevelManager), achievementState(), missionHost() (K30) and kindsHost()'s MiniMap.
// K29 is not composed into the session yet (OG-216), so it is a constructor argument.
class RetailWorldSessionScriptFlowOwners final : public RetailScriptFlowOwners {
  public:
    // OG-702: also binds the session's K33 facade, which exists by now, as the host of its scripts
    // (RetailSessionHost::bindScriptHost): the world session composes the script hosts before it loads the scripts.
    RetailWorldSessionScriptFlowOwners(RetailWorldSession &session, RetailScriptManagerHost &scriptManager);
    RetailAchievementState &achievements() override;
    RetailEventManager &events() override;
    RetailWantedLevelManager &wantedManager() override;
    const RetailWantedState &wantedState() override;
    RetailMission *mission() override;
    bool raceCreated() override;
    RetailMissionHost &missionHost() override;
    RetailMissionConditions &conditions() override;
    bool screenPressResult() override;
    RetailScriptManagerHost &scriptManager() override;
    RetailMiniMap *minimap() override;
    RetailSpyGaugeHud &spyGaugeHud() override;

  private:
    RetailWorldSession &s;
    RetailScriptManagerHost &k29;
};

// Race (Race.h, 40 bytes): ScriptManager +0x44 as Race::Race 0x3387c9 builds it. The session's RetailRace
// (retail_session.h) holds the same nine words as int32 and cannot hold the pointers on x64: this is the
// Race the K37 functions run on (consolidation target noted in OG-224 notes.md).
struct RetailScriptFlowRace {
    static constexpr std::int32_t waiting = 0, ready = 1, running = 2, finished = 3;
    RetailScriptObject playerPath = 0;       // +4 const Path*
    RetailScriptObject playerCheckpoint = 0; // +8 Checkpoint*
    std::int32_t currentWaypoint = -1;       // +0xc
    std::int32_t opponentCount = 0;          // +0x10
    std::int32_t rank = 0;                   // +0x14
    std::int32_t state = waiting;            // +0x18
    std::array<RetailScriptObject, 3> opponents{}; // +0x1c Vehicle*[3]
};

class RetailWorldScriptFlow {
  public:
    RetailWorldScriptFlow(RetailScriptFlowOwners &owners, RetailScriptFlowWorld &world) : o(owners), w(world) {}
    RetailWorldScriptFlow(const RetailWorldScriptFlow &) = delete;
    RetailWorldScriptFlow &operator=(const RetailWorldScriptFlow &) = delete;

    // ---- achievements / events
    void recordEndChapter();
    void raiseNpcDespawn(RetailScriptObject npc);
    void refreshEvents();
    // ---- wanted level
    std::int32_t wantedLevel();
    // ---- Race
    void raceReset();
    bool raceEvaluate();
    bool racePlayerWinner();
    void raceReady();
    void raceGo();
    void raceSetPlayerPath(RetailScriptObject path);
    void raceAddOpponent(RetailScriptObject vehicle, RetailScriptObject path, float speed);
    // ---- Mission and ScriptManager world state
    std::int32_t missionState();
    void missionUpdate(std::int32_t elapsed);
    void missionIdle();
    void missionStart(std::int32_t id, std::int32_t duration);
    void missionObjective(std::int32_t textId, bool silent);
    void missionOver();
    void missionFail();
    void missionClearConditions();
    void missionRegisterCondition(const RetailScriptCondition &condition);
    std::int32_t cinematicState();
    void setManagerState(std::int32_t state);
    bool tutorialsEnabled();
    bool screenPressed();
    void moveObject(RetailScriptObject object, RetailScriptObject target);
    void displayOnMinimap(RetailScriptObject object, bool visible, bool flag);
    void saveGame();

    // Race::getState 0x33864d (the facade's raceState) and the ScriptManager +0x44 object itself; throws while
    // loadMissions has not created it (the original dereferences NULL).
    std::int32_t raceState() { return race().state; }
    RetailScriptFlowRace &race();
    // OG-486: ScriptManager::unload 0x33fcb0's delete of Race +0x44 (0x33fcf6..0x33fd04): this +0x44 view goes with
    // the session host's (RetailSessionHost::unloadScriptManager); race() then throws until a loadMissions.
    void deleteRace() { raceObject.reset(); }

  private:
    RetailScriptFlowOwners &o;
    RetailScriptFlowWorld &w;
    std::optional<RetailScriptFlowRace> raceObject;
};

// PlayerTest::teleportTo 0x304895 of `player` to the LevelObject `target`, the destination's four virtual reads
// (GetRotation / GetPosition / GetMatID / GetTriID, retail_player.h RetailPlayerTeleportTarget) through the facade:
// RetailScriptFlowFacadeWorld::playerTeleportTo and retailWorldMenuStartMissionScript.
void retailScriptTeleportPlayer(RetailScriptHost &facade, RetailPlayerObject &player, RetailScriptObject target);

// OG-481: Widgets::Mission::OnEvent 0x2ed215's world part of a "btnStartMission" release with a script (the
// RetailMenuHost::startMissionScript row): Script::peekCommand(0) 0x3390e5 (the result is dereferenced without a NULL
// test, 0x2ed240: a NULL command throws); for opcode 64 (WaitCheckpoint) ScriptManager::findObject(command +4, false)
// 0x33ed19 (RetailScriptVm::findObject over the session's K33 facade, bound for the call as updateScripts binds it)
// and, for a found object, PlayerTest::GetPlayer()->teleportTo 0x304895, GSInGameMenu::skipFadeIn 0x2e2665
// (`skipFadeIn`: GSInGameMenu::s_skipFadeIn) and ScriptManager::missionSkipFadeOut 0x33e82d (the facade's
// `if (+0x3c) Mission::skipFadeOut`). The menu's popTo("Map", true, true) and finishReviveAnims follow in the widget.
void retailWorldMenuStartMissionScript(RetailWorldSession &session, std::uint32_t script, bool &skipFadeIn);

// OG-481: the Menus::OptionGameSettings cheats 5 / 6 (Notify 0x2eac65) outside ScriptManager::update:
// ScriptManager::reachRunningCommand(command) 0x33d271 and rewindRunningScripts 0x33ec05 on the session's Script VM,
// bound to the K33 facade for the call (updateScripts binds it only per update). No loaded scripts throws.
void retailWorldMenuReachRunningCommand(RetailWorldSession &session, std::int32_t command);
void retailWorldMenuRewindRunningScripts(RetailWorldSession &session);

// OG-483: the rented Vehicle of Menus::ServiceCarRental::Update 0x2eb12d (the RetailMenuHost::rentVehicle row), after
// the menu's price test and before its PlayerTest::subCash:
//   vehicle = GameObjectManager::CreateGameObjectFromMetatype(s_gom, metatype) 0x315969;
//   position = (PlayerTest +4) vt+0x30 GetPosition; when PlayerTest +0xf0 has 0x400 and (PlayerTest +4) vt+0xbc
//     getVehicle and PlayerTest vt+0x1c getVehicle are both non-NULL: the vehicle's vt+0x30 GetPosition;
//   best = the nearest SpawnPoint of GS3DStuff::getSceneOctTree 0x2dad45's root list (+4, in root order; a root's +8
//     SpawnPoint) whose group's SpawnPoint::s_metatypesSpawnCst type is 11 (a parked car) and that has no close
//     neighbours (SpawnPoint::hasCloseNeighbors 0x306d2d, tested only for a candidate nearer than the best so far:
//     `best && !(d < bestD)` skips first); no such point is the original's NULL `best` dereference (throws);
//   vehicle vt+0x74 enable (Vehicle::enable 0x30bb65); PhysicAttributes::SetPhysicInfo(vehicle +0x18, the Player's
//     (+0x1c) PhysicInfo[0], 0) 0x31eb15; location = best +4 with Z = PhysicAttributes::GetHeight(vehicle +0x18,
//     location, 0, false) 0x31ff49; vt+0x48 SetRotation(best +0x10); vt+0x40 SetPosition(location);
//     LevelObject::showHighlight(1) 0x316d09; PlayerTest::setLastUsedVehicle 0x301ebd (a previous rented car gets
//     rent(false)); Vehicle::rent(true) 0x308129 (flags344 |= 0x10000, showHighlight(1), ScriptManager::displayOnMinimap(
//     vehicle, true, true) 0x33e975); vt+0x18 OnSpawn (Vehicle::OnSpawn 0x30bbbd); vt+0x70 Stop (Vehicle::Stop
//     0x309ead).
void retailWorldMenuRentVehicle(RetailWorldSession &session, std::int32_t metatype);

// OG-692: the Menus::OptionGameSettings "Jump To" page (Notify 0x2eac65, setting id 7): ScriptManager::resetGame(
// skipAutomaticScripts, scriptId) 0x33ed95 in a running session. The statements are retailScriptManagerResetGame over
// the session's K28 world; missionIdle, the WantedLevelManager and the Script loop run on the K33 facade, the owner of
// the session's Script VM (OG-702). RetailSessionHost::resetGame throws for a script id outside the table. Returns the count the
// original leaves in ScriptManager +0x5c, which nothing in the original reads (its only accesses are the constructor's,
// resetGame's and loadScript's own stores and increments), so RetailSessionHost's copy of it is not changed here.
// No loaded scripts throws. A script id outside the table locks every script and starts none, as in the original.
std::int32_t retailWorldMenuResetGame(RetailWorldSession &session, bool skipAutomaticScripts, std::int32_t scriptId);
