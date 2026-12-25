#include "world_host_script_flow.h"

#include "retail_achievements.h"
#include "retail_ai.h"
#include "retail_events.h"
#include "retail_level_object.h"
#include "retail_level_object_kinds.h"
#include "retail_player.h"
#include "retail_player_object.h"
#include "retail_session.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"
#include "world_host_kinds.h"
#include "world_host_mission.h"
#include "world_host_npc_vehicle.h"
#include "world_host_vehicle_physics.h"
#include "world_host_script_game.h"
#include "world_host_script_objects.h"
#include "world_session.h"

#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

constexpr std::int32_t evNpcDespawn = 18;          // EvNPCDespawn {target +8} (retail_ai.h)
constexpr std::int32_t categoryVehicle = 3;        // LevelObject::s_type of a Vehicle
constexpr std::int32_t aiRaceDriving = 1;          // gameloft::ai::RaceDriving (addOpponent 0x338842: movs r2, #1)
constexpr std::uint32_t raceChaseFlag = 0x10000000u; // Vehicle +344 bit 28 (addOpponent sets, reset clears)
constexpr std::int32_t raceCheckpointSound = 211;   // Race::evaluate playEx(211, ...)
constexpr char raceCheckpointName[] = "CheckpointRace_dummy"; // RaceNames::checkpoint

[[noreturn]] void nullDereference(const std::string &where) {
    throw RetailScriptError(where + ": the original dereferences NULL here.");
}

RetailScriptObject required(RetailScriptObject value, const char *where) {
    if (!value)
        nullDereference(where);
    return value;
}

// The MissionConditionStayBetween(LevelObject*, float, float) 0x337eb5 arguments come from the integer
// operands of opcode 100 (RetailScriptVm: static_cast<float>(number)); RetailStayBetween keeps them as ints.
std::int32_t exactCentimetres(float value) {
    const auto whole = static_cast<std::int32_t>(value);
    if (static_cast<float>(whole) != value)
        throw RetailScriptError("MissionConditionStayBetween 0x337eb5: distance " + std::to_string(value) +
                                " is not an integer operand (RetailStayBetween holds whole centimetres).");
    return whole;
}

} // namespace

// ================================================================ RetailScriptFlowFacadeWorld

RetailScriptFlowFacadeWorld::RetailScriptFlowFacadeWorld(RetailScriptHost &facade, RetailWorldSession &session)
    : h(facade), s(session) {}
RetailScriptFlowFacadeWorld::~RetailScriptFlowFacadeWorld() = default;

RetailScriptObject RetailScriptFlowFacadeWorld::player() { return h.player(); }
RetailScriptObject RetailScriptFlowFacadeWorld::gameObjectByName(const std::string &name, bool respawnDead) {
    return h.gameObjectByName(name, respawnDead);
}
std::int32_t RetailScriptFlowFacadeWorld::objectCategory(RetailScriptObject object) { return h.objectCategory(object); }
std::optional<std::string> RetailScriptFlowFacadeWorld::objectName(RetailScriptObject object) {
    return h.objectName(object);
}
bool RetailScriptFlowFacadeWorld::isEnabled(RetailScriptObject object) { return h.isEnabled(object); }
void RetailScriptFlowFacadeWorld::enable(RetailScriptObject object) { h.enable(object); }
void RetailScriptFlowFacadeWorld::disable(RetailScriptObject object) { h.disable(object); }
void RetailScriptFlowFacadeWorld::showHighlight(RetailScriptObject object, std::int32_t id) {
    h.showHighlight(object, id);
}
RetailScriptVec3 RetailScriptFlowFacadeWorld::position(RetailScriptObject object) { return h.position(object); }
RetailScriptQuaternion RetailScriptFlowFacadeWorld::rotation(RetailScriptObject object) { return h.rotation(object); }
void RetailScriptFlowFacadeWorld::setPosition(RetailScriptObject object, const RetailScriptVec3 &value) {
    h.setPosition(object, value);
}
void RetailScriptFlowFacadeWorld::setRotation(RetailScriptObject object, const RetailScriptQuaternion &value) {
    h.setRotation(object, value);
}
std::uint16_t RetailScriptFlowFacadeWorld::materialId(RetailScriptObject object) { return h.materialId(object); }
std::uint16_t RetailScriptFlowFacadeWorld::triangleId(RetailScriptObject object) { return h.triangleId(object); }
void RetailScriptFlowFacadeWorld::initPhysics(RetailScriptObject object, std::uint16_t material,
                                              std::uint16_t triangle, const RetailScriptVec3 &value) {
    h.initPhysics(object, material, triangle, value);
}
RetailScriptObject RetailScriptFlowFacadeWorld::vehicle(RetailScriptObject character) { return h.vehicle(character); }
void RetailScriptFlowFacadeWorld::setVehicleTargetSpeed(RetailScriptObject vehicle, float speed) {
    h.setVehicleTargetSpeed(vehicle, speed);
}
RetailScriptObject RetailScriptFlowFacadeWorld::vehiclePath(RetailScriptObject vehicle) { return h.vehiclePath(vehicle); }
std::int32_t RetailScriptFlowFacadeWorld::vehicleWaypoint(RetailScriptObject vehicle) {
    return h.vehicleWaypoint(vehicle);
}
void RetailScriptFlowFacadeWorld::vehicleSetPath(RetailScriptObject vehicle, RetailScriptObject path) {
    h.vehicleSetPath(vehicle, path);
}
void RetailScriptFlowFacadeWorld::vehicleSetSpeed(RetailScriptObject vehicle) { h.vehicleSetSpeed(vehicle); }
std::int32_t RetailScriptFlowFacadeWorld::pathSize(RetailScriptObject path) { return h.pathSize(path); }
std::int32_t RetailScriptFlowFacadeWorld::checkpointRadius(RetailScriptObject checkpoint) {
    return h.checkpointRadius(checkpoint);
}
std::uint32_t RetailScriptFlowFacadeWorld::playerFlags() { return h.playerFlags(); }
void RetailScriptFlowFacadeWorld::setPlayerPendingVehicle(RetailScriptObject vehicle) {
    h.setPlayerPendingVehicle(vehicle);
}
std::int32_t RetailScriptFlowFacadeWorld::playerCarState() { return h.playerCarState(); }
void RetailScriptFlowFacadeWorld::setPlayerCarState(std::int32_t state) { h.setPlayerCarState(state); }
void RetailScriptFlowFacadeWorld::playerStopDriving(std::int32_t carState, bool instant) {
    h.playerStopDriving(carState, instant);
}
void RetailScriptFlowFacadeWorld::playerFinishedStopDriving() { h.playerFinishedStopDriving(); }
void RetailScriptFlowFacadeWorld::aiAddVehicle(RetailScriptObject vehicle, std::int32_t state) {
    h.aiAddVehicle(vehicle, state);
}
void RetailScriptFlowFacadeWorld::aiRemoveVehicle(RetailScriptObject vehicle) { h.aiRemoveVehicle(vehicle); }
void RetailScriptFlowFacadeWorld::setSoundUnknown140(bool value) { h.setSoundUnknown140(value); }
void RetailScriptFlowFacadeWorld::soundPlayEx(std::int32_t sound, bool loop, float volume, std::int32_t fadeMs,
                                              bool flag, float pitch) {
    h.soundPlayEx(sound, loop, volume, fadeMs, flag, pitch);
}
void RetailScriptFlowFacadeWorld::displayOnMinimap(RetailScriptObject object, bool visible, bool flag) {
    h.displayOnMinimap(object, visible, flag);
}

bool RetailScriptFlowFacadeWorld::pathWaypoint(RetailScriptObject path, std::int32_t index, RetailScriptVec3 &point) {
    // Path::getWaypoint 0x300b15: index < size (+0x70) copies the +0x74 waypoint; RetailPath::getWaypoint.
    auto *native = dynamic_cast<RetailPath *>(&RetailWorldScriptGame::levelObject(path, "Path::getWaypoint 0x300b15"));
    if (!native)
        throw RetailScriptError("Path::getWaypoint 0x300b15 on a LevelObject that is not a Path.");
    RetailNpcPathPoint value{};
    if (!native->getWaypoint(index, value))
        return false;
    point = {value[0], value[1], value[2]};
    return true;
}

namespace {
RetailVehicle &nativeVehicle(RetailScriptObject vehicle, const char *where) {
    auto *native = dynamic_cast<RetailVehicle *>(&RetailWorldScriptGame::levelObject(vehicle, where));
    if (!native)
        throw RetailScriptError(std::string(where) + " on a LevelObject that is not a Vehicle.");
    return *native;
}
RetailPlayerObject &nativePlayer(RetailWorldSession &s, const char *where) {
    auto *player = s.player().get();
    if (!player)
        nullDereference(std::string(where) + " (PlayerTest::GetPlayer 0x300dc9 is NULL)");
    return *player;
}
} // namespace

std::uint32_t RetailScriptFlowFacadeWorld::vehicleFlags344(RetailScriptObject vehicle) {
    return nativeVehicle(vehicle, "Vehicle +344").aiFlags();
}
void RetailScriptFlowFacadeWorld::setVehicleFlags344(RetailScriptObject vehicle, std::uint32_t flags) {
    nativeVehicle(vehicle, "Vehicle +344").aiFlags() = flags;
}
void RetailScriptFlowFacadeWorld::playerSetVehicle(RetailScriptObject vehicle) {
    // PlayerTest::setVehicle 0x301f01 (vt+0x10) by identity: RetailPlayerObject::setVehicleWord of the
    // Player's object word of the LevelObject (OG-255; named or not).
    auto &player = nativePlayer(s, "PlayerTest::setVehicle 0x301f01");
    auto &object = RetailWorldScriptGame::levelObject(vehicle, "PlayerTest::setVehicle 0x301f01");
    player.setVehicleWord(player.objectWords().word(object));
}
void RetailScriptFlowFacadeWorld::playerTeleportTo(RetailScriptObject target) {
    retailScriptTeleportPlayer(h, nativePlayer(s, "PlayerTest::teleportTo 0x304895"), target);
}
RetailDriveWellVehicle &RetailScriptFlowFacadeWorld::driveWellVehicle(RetailScriptObject vehicle) {
    return driveWell.of(nativeVehicle(vehicle, "MissionConditionDriveWell(Vehicle*) 0x337151"));
}
void RetailScriptFlowFacadeWorld::vehicleExplode(RetailScriptObject vehicle) { h.vehicleExplode(vehicle); }
void RetailScriptFlowFacadeWorld::playerAddPhotoTarget(RetailScriptObject target) { h.playerAddPhotoTarget(target); }
RetailKeptScriptObject RetailScriptFlowFacadeWorld::keepObject(RetailScriptObject object) {
    const auto kept = RetailWorldScriptGame::levelObject(object, "IMissionCondition target").weak_from_this();
    if (kept.expired())
        throw RetailScriptError("IMissionCondition target: the LevelObject is not owned by the GameObjectManager.");
    return [kept] { return RetailWorldScriptGame::handle(kept.lock().get()); };
}
const RetailDriveWellVehicle *RetailScriptFlowFacadeWorld::driveWellAdapterOf(const RetailVehicle &vehicle) const {
    return driveWell.find(vehicle);
}

// ================================================================ RetailWorldSessionScriptFlowOwners

RetailWorldSessionScriptFlowOwners::RetailWorldSessionScriptFlowOwners(RetailWorldSession &session,
                                                                       RetailScriptManagerHost &scriptManager)
    : s(session), k29(scriptManager) {
    s.host().bindScriptHost(s.scriptHost());
}
RetailAchievementState &RetailWorldSessionScriptFlowOwners::achievements() { return s.achievementState(); }
RetailEventManager &RetailWorldSessionScriptFlowOwners::events() { return s.host().events(); }
RetailWantedLevelManager &RetailWorldSessionScriptFlowOwners::wantedManager() { return s.host().wantedInstance(); }
const RetailWantedState &RetailWorldSessionScriptFlowOwners::wantedState() { return s.host().wanted(); }
RetailSpyGaugeHud &RetailWorldSessionScriptFlowOwners::spyGaugeHud() { return s.hud().hud(); }
RetailMission *RetailWorldSessionScriptFlowOwners::mission() { return s.host().mission(); }
bool RetailWorldSessionScriptFlowOwners::raceCreated() { return s.host().race().has_value(); }
RetailMissionHost &RetailWorldSessionScriptFlowOwners::missionHost() { return s.missionHost(); }
RetailMissionConditions &RetailWorldSessionScriptFlowOwners::conditions() { return s.missionHost().conditions(); }
bool RetailWorldSessionScriptFlowOwners::screenPressResult() { return s.missionHost().lastScreenPress(); }
RetailScriptManagerHost &RetailWorldSessionScriptFlowOwners::scriptManager() { return k29; }
RetailMiniMap *RetailWorldSessionScriptFlowOwners::minimap() { return s.kindsHost().minimap(); }

// ================================================================ RetailWorldScriptFlow

// ---- achievements / events / wanted level

void RetailWorldScriptFlow::recordEndChapter() {
    o.achievements().recordChapterEnd(); // AchievementManager::recordEndChapter 0x345a21
}

void RetailWorldScriptFlow::raiseNpcDespawn(RetailScriptObject npc) {
    // EventManager::raise 0x35494d (EvNPCDespawn: id 18, target +8). raise reads no field of the target.
    o.events().raise(RetailAiEvent(evNpcDespawn, 0, reinterpret_cast<RetailLevelObject *>(npc)));
}

void RetailWorldScriptFlow::refreshEvents() { o.events().refresh(); } // EventManager::refresh 0x3548d9

std::int32_t RetailWorldScriptFlow::wantedLevel() { return o.wantedManager().level; } // getInstance()+8

// ---- Race (ScriptManager +0x44)

RetailScriptFlowRace &RetailWorldScriptFlow::race() {
    if (!raceObject) {
        if (!o.raceCreated())
            nullDereference("Race (ScriptManager +0x44 before ScriptManager::loadMissions 0x33e91d)");
        raceObject.emplace(); // Race::Race 0x3387c9
    }
    return *raceObject;
}

void RetailWorldScriptFlow::raceReset() {
    // Race::reset 0x3386c9.
    auto &r = race();
    r.state = RetailScriptFlowRace::waiting;
    r.playerPath = 0;
    r.rank = 0;
    r.currentWaypoint = -1;
    for (std::int32_t i = 0; i < r.opponentCount; ++i) {
        const auto opponent = r.opponents.at(static_cast<std::size_t>(i));
        w.displayOnMinimap(opponent, false, true);
        w.showHighlight(opponent, -1);
        w.vehicleSetPath(opponent, 0);
        w.setVehicleFlags344(opponent, w.vehicleFlags344(opponent) & ~raceChaseFlag);
        r.opponents.at(static_cast<std::size_t>(i)) = 0;
    }
    r.opponentCount = 0;
    if (r.playerCheckpoint) {
        w.displayOnMinimap(r.playerCheckpoint, false, true);
        w.disable(r.playerCheckpoint); // vt+0x78
    }
}

bool RetailWorldScriptFlow::raceEvaluate() {
    // Race::evaluate 0x338891.
    auto &r = race();
    if (r.playerPath && r.playerCheckpoint) {
        if (r.currentWaypoint == w.pathSize(r.playerPath)) {
            ++r.rank;
            r.state = RetailScriptFlowRace::finished;
            return false;
        }
        const std::int32_t radius = w.checkpointRadius(r.playerCheckpoint); // Checkpoint +0x54
        const auto player = required(w.player(), "Race::evaluate PlayerTest::GetPlayer()->getVehicle (vt+0x1c)");
        const auto vehicle = w.vehicle(player);
        if (vehicle && r.rank <= 0) {
            const auto playerPosition = w.position(vehicle);
            const auto checkpointPosition = w.position(r.playerCheckpoint);
            // getDistanceFromSQ with both Z set to 0: (dx * dx + dy * dy) + 0 * 0 (0x338908..0x33893c).
            const float dx = playerPosition.x - checkpointPosition.x;
            const float dy = playerPosition.y - checkpointPosition.y;
            const float distance = dx * dx + dy * dy + 0.0f;
            const auto radiusSquared = static_cast<std::int32_t>(static_cast<std::uint32_t>(radius) *
                                                                 static_cast<std::uint32_t>(radius)); // muls
            if (static_cast<float>(radiusSquared) > distance) {
                ++r.currentWaypoint;
                if (r.currentWaypoint < w.pathSize(r.playerPath)) {
                    RetailScriptVec3 position{};
                    if (w.pathWaypoint(r.playerPath, r.currentWaypoint, position))
                        w.setPosition(r.playerCheckpoint, position); // vt+0x40
                }
                // SoundManager +140 = 1; playEx(211, NULL, false, 1.0f, 0, true, 1.0f, NULL); +140 = 0.
                w.setSoundUnknown140(true);
                w.soundPlayEx(raceCheckpointSound, false, 1.0f, 0, true, 1.0f);
                w.setSoundUnknown140(false);
            }
            for (std::int32_t i = 0; i < r.opponentCount; ++i) {
                const auto opponent = r.opponents.at(static_cast<std::size_t>(i));
                const auto path = w.vehiclePath(opponent);
                if (path && w.pathSize(path) == w.vehicleWaypoint(opponent))
                    ++r.rank;
            }
            return true;
        }
    }
    r.rank = 0;
    r.state = RetailScriptFlowRace::finished;
    return false;
}

bool RetailWorldScriptFlow::racePlayerWinner() { return race().rank == 1; } // Race::isPlayerWinner 0x338639
void RetailWorldScriptFlow::raceReady() { race().state = RetailScriptFlowRace::ready; } // Race::ready 0x338651
void RetailWorldScriptFlow::raceGo() { race().state = RetailScriptFlowRace::running; }  // Race::go 0x338659

void RetailWorldScriptFlow::raceSetPlayerPath(RetailScriptObject path) {
    // Race::setPlayerPath 0x33875d.
    auto &r = race();
    r.currentWaypoint = 0;
    r.playerPath = path;
    RetailScriptVec3 position{};
    if (!r.playerCheckpoint) // ScriptManager::findObject("CheckpointRace_dummy", false) 0x33ed19
        r.playerCheckpoint = w.gameObjectByName(raceCheckpointName, false);
    required(path, "Race::setPlayerPath Path::getWaypoint 0x300b15");
    if (w.pathWaypoint(path, r.currentWaypoint, position)) {
        required(r.playerCheckpoint, "Race::setPlayerPath (no CheckpointRace_dummy) Checkpoint vt+0x74");
        w.enable(r.playerCheckpoint);                   // vt+0x74
        w.setPosition(r.playerCheckpoint, position);    // vt+0x40
        w.displayOnMinimap(r.playerCheckpoint, true, true);
    }
}

void RetailWorldScriptFlow::raceAddOpponent(RetailScriptObject vehicle, RetailScriptObject path, float speed) {
    // Race::addOpponent 0x3387f9 (its bool result is unread by the Script VM).
    if (!vehicle) // `cmp r1, #0` before any Race field is read (0x33880a)
        return;
    auto &r = race();
    if (r.opponentCount < 0 || r.opponentCount >= static_cast<std::int32_t>(r.opponents.size()))
        throw RetailScriptError("Race::addOpponent 0x3387f9: opponent " + std::to_string(r.opponentCount) +
                                " is outside Race +0x1c Vehicle*[3] (the original writes past the 40-byte Race).");
    r.opponents[static_cast<std::size_t>(r.opponentCount++)] = vehicle;
    w.setVehicleTargetSpeed(vehicle, speed * 1000.0f / 3600.0f); // +776 (fmul, then fdiv)
    w.vehicleSetPath(vehicle, path);
    w.aiRemoveVehicle(vehicle);
    w.aiAddVehicle(vehicle, aiRaceDriving);
    w.vehicleSetSpeed(vehicle);
    w.showHighlight(vehicle, 0);
    w.displayOnMinimap(vehicle, true, true);
    w.setVehicleFlags344(vehicle, w.vehicleFlags344(vehicle) | raceChaseFlag);
    r.state = RetailScriptFlowRace::running;
}

// ---- Mission and ScriptManager world state

std::int32_t RetailWorldScriptFlow::missionState() { return o.scriptManager().missionState(); }
void RetailWorldScriptFlow::missionUpdate(std::int32_t elapsed) { o.scriptManager().missionUpdate(elapsed); }

void RetailWorldScriptFlow::missionIdle() {
    if (auto *mission = o.mission()) // ScriptManager::missionIdle 0x33d2e1
        mission->idle(o.missionHost());
}

void RetailWorldScriptFlow::missionStart(std::int32_t id, std::int32_t duration) {
    if (auto *mission = o.mission()) // ScriptManager::missionStart 0x33e8e9
        mission->start(o.missionHost(), id, duration);
}

void RetailWorldScriptFlow::missionObjective(std::int32_t textId, bool silent) {
    if (auto *mission = o.mission()) // ScriptManager::missionObjective 0x33e8d5
        mission->objective(o.missionHost(), textId, silent);
}

void RetailWorldScriptFlow::missionOver() {
    if (auto *mission = o.mission()) { // ScriptManager::missionOver 0x33e889
        mission->end(o.missionHost());
        o.missionHost().clearInCutscene(); // bIsInCutscene = 0
    }
}

void RetailWorldScriptFlow::missionFail() {
    if (auto *mission = o.mission()) // ScriptManager::missionFail 0x33e8ad
        mission->fail(o.missionHost());
}

void RetailWorldScriptFlow::missionClearConditions() {
    if (auto *mission = o.mission()) // ScriptManager::missionClearConditions 0x33e855
        retailMissionClearConditions(*mission, o.missionHost(), o.conditions());
}

void RetailWorldScriptFlow::missionRegisterCondition(const RetailScriptCondition &condition) {
    // The Script VM's opcode constructs the IMissionCondition, then ScriptManager::missionRegisterCondition
    // 0x33e869: Mission::registerCondition 0x335c4d, or `operator delete(condition)` (no destructor) without
    // a Mission. The condition objects are the OG-147 RetailMissionConditions kinds, named by their target.
    using Kind = RetailScriptCondition::Kind;
    const auto targetName = [&](const char *ctor) {
        auto name = w.objectName(required(condition.target, ctor));
        if (!name)
            throw RetailScriptError(std::string(ctor) +
                                    ": the native condition finds its target by name and the target has none.");
        return *name;
    };
    std::string target;
    std::int32_t cause = -1;
    std::function<void()> destructor; // OG-753: what the destructor of the condition does to its target
    const auto make = [&]() -> RetailMissionCondition {
        switch (condition.kind) {
        case Kind::protectNpc:
            target = targetName("MissionConditionProtectNPC(NPC*, int) 0x337915");
            cause = condition.first;
            return RetailProtectionTarget::character;
        case Kind::protectCar:
            target = targetName("MissionConditionProtectCar(Vehicle*, int) 0x337719");
            cause = condition.first;
            return RetailProtectionTarget::vehicle;
        case Kind::stayWithin:
            target = targetName("MissionConditionStayWithin(LevelObject*, int, int) 0x3381a9");
            // OG-753: 0x3381d8 / 0x3381e0; ~MissionConditionStayWithin 0x3385f4 / 0x3385fe takes both marks back.
            w.displayOnMinimap(condition.target, true, true);
            w.showHighlight(condition.target, 1);
            destructor = [&world = w, kept = w.keepObject(condition.target)] {
                if (const auto object = kept()) {
                    world.displayOnMinimap(object, false, true);
                    world.showHighlight(object, -1);
                }
            };
            return RetailStayWithin(condition.first, condition.second);
        case Kind::driveWell: {
            // OG-265: MissionConditionDriveWell(Vehicle*) 0x337151 stores the Vehicle* (+4) and makes no name
            // lookup; opcode 72's current player car may be an unnamed traffic Vehicle (its name, when it has
            // one, is kept for the list only).
            const auto vehicle = required(condition.target, "MissionConditionDriveWell(Vehicle*) 0x337151");
            auto &driven = w.driveWellVehicle(vehicle);
            if (auto name = w.objectName(vehicle))
                target = std::move(*name);
            return RetailDriveWellSlot(driven, o.wantedState(), o.spyGaugeHud());
        }
        case Kind::beQuick:
            return RetailBeQuick(condition.first);
        case Kind::setUsUpTheBomb: {
            // OG-265: MissionConditionSetUsUpTheBomb(int, Vehicle*) 0x337bc9 keeps the Vehicle* (+8); its
            // evaluate 0x337b65 explodes it (Vehicle::explode 0x3130a1 = the facade's vehicleExplode, K34
            // RetailVehicle::explode) once the BeQuick timer fails.
            const auto vehicle = required(condition.target, "MissionConditionSetUsUpTheBomb(int, Vehicle*) 0x337bc9");
            if (auto name = w.objectName(vehicle))
                target = std::move(*name);
            return RetailSetUsUpTheBomb(condition.first, [&world = w, vehicle] { world.vehicleExplode(vehicle); });
        }
        case Kind::stayBetween:
            target = targetName("MissionConditionStayBetween(LevelObject*, float, float) 0x337eb5");
            destructor = [&world = w, kept = w.keepObject(condition.target)] { // OG-753: 0x338148
                if (const auto object = kept())
                    world.showHighlight(object, -1);
            };
            return RetailStayBetween{exactCentimetres(condition.maximum), exactCentimetres(condition.minimum)};
        case Kind::photographQuickly:
            target = targetName("MissionConditionPhotographQuickly(LevelObject*, int) 0x3374b5");
            // OG-748: 0x3374ce..0x3374d8: PlayerTest::GetPlayer()->addPhotoTarget(target). Without it no photo counts: the
            // mission of script 1 has no SetPhotoTarget (114) of its own.
            w.playerAddPhotoTarget(condition.target);
            return RetailPhotographQuickly(condition.first);
        }
        throw RetailScriptError("ScriptManager::missionRegisterCondition 0x33e869: unknown condition kind.");
    };
    auto value = make();
    if (auto *mission = o.mission())
        retailMissionRegisterCondition(*mission, o.conditions(), std::move(value), std::move(target), cause,
                                       std::move(destructor));
    // OG-753: the last call of MissionConditionStayBetween's constructor (0x337f0e), after its HUD and EventManager calls.
    if (condition.kind == Kind::stayBetween)
        w.showHighlight(condition.target, 0);
}

std::int32_t RetailWorldScriptFlow::cinematicState() { return o.scriptManager().cinematicState(); }
void RetailWorldScriptFlow::setManagerState(std::int32_t state) { o.scriptManager().setManagerState(state); }
bool RetailWorldScriptFlow::tutorialsEnabled() { return o.scriptManager().tutorialsEnabled(); }
bool RetailWorldScriptFlow::screenPressed() { return o.screenPressResult(); }

void RetailWorldScriptFlow::moveObject(RetailScriptObject object, RetailScriptObject target) {
    // ScriptManager::moveObject 0x33f0f9.
    required(object, "ScriptManager::moveObject LevelObject::isEnabled 0x31683d");
    if (!w.isEnabled(object))
        return;
    const auto player = w.player(); // GetPlayer() ? GetPlayer() + 4 : NULL
    required(target, "ScriptManager::moveObject (target)");
    if (player && player == object) {
        if (w.objectCategory(target) == categoryVehicle) {
            if ((w.playerFlags() & 0x400u) && w.vehicle(player)) { // flags240 bit 10, +4 vt+0xbc getVehicle
                w.playerStopDriving(7, true);
                w.playerFinishedStopDriving();
            } else if (const auto state = w.playerCarState(); state >= 6 && state != 12 && state != 13) {
                // OG-712, a deliberate deviation (SCRIPT_VM.md "OG-712"): the Player is still on his way out of a car (+372
                // 6 to 11, 14 to 16). The original seats him in the target and leaves +376 cleared, as stopDriving 0x30471a
                // stored it, so PlayerTest::getVehicle 0x301231 answers NULL in the cutscene and CControlManager::enterCar
                // dereferences it (0x32d3be). His exit is over first, as it is for a Player who still sits.
                w.playerFinishedStopDriving();
            }
            w.playerSetVehicle(target);     // vt+0x10 PlayerTest::setVehicle
            w.setPlayerPendingVehicle(target); // +0x138 (312)
            w.setPlayerCarState(5);          // +0x174 (372)
        } else {
            w.playerTeleportTo(target);
        }
    } else {
        w.setRotation(object, w.rotation(target)); // vt+0x48 (target vt+0x34)
        w.setPosition(object, w.position(target)); // vt+0x40 (target vt+0x30)
    }
    // 0x33f152: object +0x18 PhysicAttributes::Init(target GetMatID, target GetTriID, object GetPosition).
    const auto material = w.materialId(target);
    const auto triangle = w.triangleId(target);
    w.initPhysics(object, material, triangle, w.position(object));
}

void RetailWorldScriptFlow::displayOnMinimap(RetailScriptObject object, bool visible, bool flag) {
    retailScriptManagerDisplayOnMinimap(o.minimap(),
                                        RetailWorldScriptGame::levelObject(object, "ScriptManager::displayOnMinimap 0x33e975"),
                                        visible, flag);
}

void RetailWorldScriptFlow::saveGame() { o.missionHost().sampleAndSave(); } // ScriptManager::saveGame 0x33e8fd

// ================================================================ OG-481: the teleport and the pause menu's mission start

void retailScriptTeleportPlayer(RetailScriptHost &h, RetailPlayerObject &player, RetailScriptObject target) {
    // The destination's four virtual reads (retail_player.h RetailPlayerTeleportTarget), through the facade.
    RetailPlayerTeleportTarget destination;
    const auto rotationValue = h.rotation(target);
    destination.rotation = {rotationValue.x, rotationValue.y, rotationValue.z, rotationValue.w};
    const auto positionValue = h.position(target);
    destination.position = {positionValue.x, positionValue.y, positionValue.z};
    destination.material = h.materialId(target);
    destination.triangle = h.triangleId(target);
    player.teleportTo(destination);
}

void retailWorldMenuStartMissionScript(RetailWorldSession &session, std::uint32_t script, bool &skipFadeIn) {
    static constexpr char site[] = "Widgets::Mission::OnEvent 0x2ed215";
    auto *scripts = session.host().scripts();
    if (!scripts)
        throw std::logic_error(std::string(site) + ": ScriptManager has no loaded scripts (Script::peekCommand on a "
                                                   "Script of an empty table).");
    auto &vm = scripts->vm();
    if (script >= vm.scriptCount())
        throw std::out_of_range(std::string(site) + ": script " + std::to_string(script) +
                                " is outside the ScriptManager table.");
    // 0x2ed23c Script::peekCommand(0) 0x3390e5, then 0x2ed240 `ldr r3, [r0]` with no NULL test.
    const RetailScriptCommand *command = vm.peekCommand(script, 0);
    if (!command)
        nullDereference(std::string(site) + " (Script::peekCommand(0) of script " + std::to_string(script) +
                        " is NULL)");
    if (command->opcode != 64) // 0x2ed242: cmp r3, #0x40
        return;
    // ScriptManager::findObject(name, false) 0x33ed19 ("Player", "Me", else GameObjectManager::GetGameObjectByName):
    // RetailScriptVm::findObject, whose world is the session's K33 facade (the VM's owner, OG-702).
    const RetailScriptObject object = vm.findObject(command->text(1)); // 0x2ed266: ldr r0, [r0, #0x4]
    if (!object) // 0x2ed270
        return;
    auto *player = session.player().get(); // 0x2ed274 PlayerTest::GetPlayer 0x300dc9
    if (!player)
        nullDereference(std::string(site) + " (PlayerTest::GetPlayer 0x300dc9 is NULL)");
    retailScriptTeleportPlayer(session.scriptHost(), *player, object); // 0x2ed27a teleportTo 0x304895
    skipFadeIn = true;                                                  // 0x2ed27e GSInGameMenu::skipFadeIn 0x2e2665
    session.scriptHost().missionSkipFadeOut();                          // 0x2ed286 ScriptManager::missionSkipFadeOut
}

namespace {
RetailScriptVm &menuScriptVm(RetailWorldSession &session, const char *site) {
    auto *scripts = session.host().scripts();
    if (!scripts) throw std::logic_error(std::string(site) + ": ScriptManager has no loaded scripts.");
    return scripts->vm();
}
} // namespace

void retailWorldMenuRentVehicle(RetailWorldSession &session, std::int32_t metatype) {
    static constexpr char site[] = "Menus::ServiceCarRental::Update 0x2eb12d";
    auto *manager = session.loader().manager();
    if (!manager)
        nullDereference(std::string(site) + " (GameObjectManager::s_gom before GS3DStuff::load step 2)");
    auto *player = session.player().get();
    if (!player) nullDereference(std::string(site) + " (PlayerTest::GetPlayer 0x300dc9 is NULL)");
    // 0x2eb1c4: GameObjectManager::CreateGameObjectFromMetatype 0x315969 (not added to a list).
    auto &object = manager->createGameObjectFromMetatype(metatype);
    auto *vehicle = dynamic_cast<RetailVehicle *>(&object);
    if (!vehicle)
        throw std::logic_error(std::string(site) + ": CarRentals.gmap metatype " + std::to_string(metatype) +
                               " did not create a Vehicle (the original calls Vehicle::rent 0x308129 on it).");
    // 0x2eb1d4..0x2eb1e0: (PlayerTest +4) vt+0x30 GetPosition; 0x2eb1f0: PlayerTest +0xf0 bit 0x400, then 0x2eb3ee
    // (PlayerTest +4) vt+0xbc and PlayerTest vt+0x1c getVehicle (both PlayerTest::getVehicle 0x301231).
    RetailActorHeadingPoint position = player->getPosition();
    if ((player->movementState().movementFlags & 0x400u) && player->getVehicle() && player->getVehicle()) {
        auto *seat = retailSeatVehicleObject(player->getVehicle().get(), session.npcVehicles());
        position = seat->getPosition(); // 0x2eb41e: vt+0x30 GetPosition of the getVehicle result
    }
    // 0x2eb1fa..0x2eb2b4: the octree root walk (OG-650: ScriptManager::setState's 0x33f304..0x33f3c4 is the same one).
    const RetailSpawnPoint *best = retailNearestFreeParkedCarPoint(session, position, site);
    if (!best)
        nullDereference(std::string(site) + " (no free parked-car SpawnPoint in the scene octree: the original reads "
                                            "+4 of the NULL best point)");
    RetailSpawnVector location = best->position();
    vehicle->enable(); // vt+0x74: Vehicle::enable 0x30bb65
    // PhysicAttributes::SetPhysicInfo(vehicle +0x18, (PlayerTest +0x1c) +8 PhysicInfo[0], 0) 0x31eb15.
    auto &physics = session.vehiclePhysics();
    physics.physicInfo(*vehicle).setPhysicInfo(physics.physicInfo(*player).state(0), 0);
    location[2] = physics.height(*vehicle, location); // PhysicAttributes::GetHeight(location, 0, false) 0x31ff49
    vehicle->setRotation(best->rotation());           // vt+0x48 SetRotation(best +0x10)
    vehicle->setPosition(location);                   // vt+0x40 SetPosition
    vehicle->showHighlight(1);                        // LevelObject::showHighlight 0x316d09
    player->setLastUsedVehicle(player->objectWords().word(*vehicle)); // PlayerTest::setLastUsedVehicle 0x301ebd
    // Vehicle::rent(true) 0x308129: flags344 |= 0x10000; showHighlight(1); ScriptManager::displayOnMinimap(this, true,
    // true) 0x33e975.
    vehicle->aiFlags() |= 0x10000u;
    vehicle->showHighlight(1);
    retailScriptManagerDisplayOnMinimap(session.kindsHost().minimap(), *vehicle, true, true);
    vehicle->onSpawn(); // vt+0x18: Vehicle::OnSpawn 0x30bbbd
    vehicle->stop();    // vt+0x70: Vehicle::Stop 0x309ead
}

void retailWorldMenuReachRunningCommand(RetailWorldSession &session, std::int32_t command) {
    menuScriptVm(session, "ScriptManager::reachRunningCommand 0x33d271").reachRunningCommand(command);
}

void retailWorldMenuRewindRunningScripts(RetailWorldSession &session) {
    menuScriptVm(session, "ScriptManager::rewindRunningScripts 0x33ec05").rewindRunningScripts();
}

namespace {
// resetGame's ScriptManager / WantedLevelManager callees on the session's K33 facade.
class MenuScriptGameManager final : public RetailScriptGameManager {
  public:
    MenuScriptGameManager(RetailScriptVm &vm, RetailScriptHost &facade) : vm(vm), facade(facade) {}
    void missionIdle() override { facade.missionIdle(); }                         // 0x33d2e1
    void setWantedLevel(std::int32_t level) override { facade.setWantedLevel(level); } // 0x33ee36
    void processWantedLevel() override { facade.processWantedLevel(); }           // 0x342e05
    std::int32_t resetScripts(bool skipAutomaticScripts, std::int32_t scriptId) override {
        return vm.resetScripts(skipAutomaticScripts, scriptId); // 0x33ee7a..0x33eef2
    }
    // SaveGame::LoadAndApply's callees, whose bodies are RetailSessionHost::ScriptGame's; resetGame calls neither.
    bool findScript(std::int32_t) override {
        throw std::logic_error("ScriptManager::findScript 0x33d021: not a callee of the menu's resetGame 0x33ed95.");
    }
    void completeScript(std::int32_t, std::int32_t) override {
        throw std::logic_error("Script::setState 0x33922d of a save: not a callee of the menu's resetGame 0x33ed95.");
    }

  private:
    RetailScriptVm &vm;
    RetailScriptHost &facade;
};
} // namespace

std::int32_t retailWorldMenuResetGame(RetailWorldSession &session, bool skipAutomaticScripts, std::int32_t scriptId) {
    MenuScriptGameManager manager(menuScriptVm(session, "ScriptManager::resetGame 0x33ed95"), session.scriptHost());
    std::int32_t started = 0; // ScriptManager +0x5c
    retailScriptManagerResetGame(manager, session.scriptGame(), started, skipAutomaticScripts, scriptId);
    return started;
}
