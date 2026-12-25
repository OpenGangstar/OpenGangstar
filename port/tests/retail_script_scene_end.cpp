// OG-297: a program blocked at the cinematic end (16) continues in the ScriptManager::update whose bars
// animation ends, against original execution (tests/retail_script_scene_end_original.inc,
// port/build/reviews/OG-297/og297_oracle.py).
//
// The oracle runs the original ScriptManager::update 0x33f511 with one loaded Script, so the real
// Script::execute 0x33cf55 / executeCommand 0x339cb9 (cinematic end 16 0x33b3e6, Wait 57 0x33ad06) /
// nextCommand 0x33ce19 run in its script loop (0x33f6b2..0x33f6dc). In state 3 the update sets state 0 when
// the bars animation is over (0x33f93e..0x33f958), then runs Mission::update and the script loop: the cinematic
// end returns true (state == 0) and the same Script::execute call loads the next Wait. A program after a scene
// therefore takes its first step in the scene's last update, not in the next one.
//
// Here the same steps run the native RetailScriptManager::update (retail_mission.h) over RetailScriptVm. The
// compared rows are the ones this behaviour consists of: setManagerState, missionUpdate, EventManager::refresh
// ("~ refresh", after each nextCommand) and the state after each step (ScriptManager +0x10, Script command
// index, +0x28 counter, Script state). The bars AnimObject rows (setInCutscene, updateSkipButton,
// checkScreenPress, setBarsAnimation, updateBars) are OG-216's world_host_script_manager trace; the oracle's
// own "setManagerState 0" row gives the double the update in which the bars animation is over. "vm execute"
// rows (the loop's Script::execute call) have no native hook; the state row after the step shows its effect.
#include "retail_mission.h"
#include "retail_script_vm.h"

#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct Row {
    const char* section;
    const char* line;
};
const Row originalRows[] = {
#include "retail_script_scene_end_original.inc"
};

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

class SceneHost : public RetailScriptHost {
    // Only the VM paths the cinematic end (16) and Wait (57) reach are answered; anything else fails the test.
#define OG297_NO(...) __VA_ARGS__ override { throw std::runtime_error("unexpected VM host call " #__VA_ARGS__); }
public:
    OG297_NO(RetailScriptObject player())
    int32_t playerContext() override { return 0; } // Script::setState(State2, AnyContext) of the test setup
    OG297_NO(int32_t raceState())
    std::vector<std::string>* log = nullptr;
    int32_t* state = nullptr; // ScriptManager +0x10, shared with the RetailScriptManagerHost double
    void refreshEvents() override { log->push_back("~ refresh"); }
    OG297_NO(void saveGame())
    OG297_NO(void missionIdle())
    OG297_NO(RetailScriptObject gameObjectByName(const std::string&, bool))
    OG297_NO(std::vector<RetailScriptObject> gameObjects())
    OG297_NO(int32_t objectCategory(RetailScriptObject))
    OG297_NO(std::optional<std::string> objectName(RetailScriptObject))
    OG297_NO(bool isEnabled(RetailScriptObject))
    OG297_NO(void enable(RetailScriptObject))
    OG297_NO(void disable(RetailScriptObject))
    OG297_NO(bool isDead(RetailScriptObject))
    OG297_NO(void showHighlight(RetailScriptObject, int32_t))
    OG297_NO(bool isPhotographed(RetailScriptObject))
    OG297_NO(int32_t metatype(RetailScriptObject))
    OG297_NO(void stop(RetailScriptObject))
    OG297_NO(float speed(RetailScriptObject))
    OG297_NO(RetailScriptVec3 position(RetailScriptObject))
    OG297_NO(RetailScriptQuaternion rotation(RetailScriptObject))
    OG297_NO(void setPosition(RetailScriptObject, const RetailScriptVec3&))
    OG297_NO(void setRotation(RetailScriptObject, const RetailScriptQuaternion&))
    OG297_NO(RetailScriptVec3 front(RetailScriptObject))
    OG297_NO(uint16_t materialId(RetailScriptObject))
    OG297_NO(uint16_t triangleId(RetailScriptObject))
    OG297_NO(void initPhysics(RetailScriptObject, uint16_t, uint16_t, const RetailScriptVec3&))
    OG297_NO(bool sceneNodeVisible(RetailScriptObject))
    OG297_NO(uint32_t objectFlags(RetailScriptObject))
    OG297_NO(void setObjectFlags(RetailScriptObject, uint32_t))
    OG297_NO(void setAnimation(RetailScriptObject, const std::string&, int32_t, bool, bool, bool))
    OG297_NO(void setNextAnimation(RetailScriptObject, const std::string&, int32_t, bool, bool, bool))
    OG297_NO(void setNextAnimationIndex(RetailScriptObject, int32_t, int32_t, bool, bool, bool))
    OG297_NO(void setAnimationSpeedMultiplier(RetailScriptObject, int32_t))
    OG297_NO(RetailScriptObject vehicle(RetailScriptObject))
    OG297_NO(uint32_t movementFlags(RetailScriptObject))
    OG297_NO(void walkToLocation(RetailScriptObject, const RetailScriptVec3&))
    OG297_NO(void runToLocation(RetailScriptObject, const RetailScriptVec3&))
    OG297_NO(void setTurnDirection(RetailScriptObject, const RetailScriptVec3&))
    OG297_NO(void startTurn(RetailScriptObject, float))
    OG297_NO(void initInVehicle(RetailScriptObject, RetailScriptObject))
    OG297_NO(void goToVehicle(RetailScriptObject, RetailScriptObject, bool, bool, bool, bool))
    OG297_NO(void getOutOfVehicle(RetailScriptObject, bool, bool))
    OG297_NO(void setFollowTarget(RetailScriptObject, RetailScriptObject))
    OG297_NO(void setHealth(RetailScriptObject, int32_t))
    OG297_NO(void setTarget(RetailScriptObject, RetailScriptObject))
    OG297_NO(uint32_t npcFlags(RetailScriptObject))
    OG297_NO(void setNpcFlags(RetailScriptObject, uint32_t))
    OG297_NO(int32_t npcFaction(RetailScriptObject))
    OG297_NO(void setNpcFaction(RetailScriptObject, int32_t))
    OG297_NO(uint32_t npcCategory(RetailScriptObject))
    OG297_NO(void setNpcSearchOrigin(RetailScriptObject, const RetailScriptVec3&))
    OG297_NO(void setNpcChaseVehicle(RetailScriptObject, RetailScriptObject))
    OG297_NO(void npcSetWeapon(RetailScriptObject, int32_t))
    OG297_NO(void npcEquipWeapon(RetailScriptObject, bool, bool))
    OG297_NO(void npcSetPath(RetailScriptObject, RetailScriptObject))
    OG297_NO(RetailScriptObject npcPath(RetailScriptObject))
    OG297_NO(int32_t npcWaypoint(RetailScriptObject))
    OG297_NO(void npcLoopPath(RetailScriptObject, bool))
    OG297_NO(void npcTagForKill(RetailScriptObject, bool))
    OG297_NO(void npcAttackTarget(RetailScriptObject, RetailScriptObject))
    OG297_NO(uint32_t vehicleFlags(RetailScriptObject))
    OG297_NO(void setVehicleFlags(RetailScriptObject, uint32_t))
    OG297_NO(void setVehicleAiTarget(RetailScriptObject, RetailScriptObject))
    OG297_NO(float vehicleCruiseSpeed(RetailScriptObject))
    OG297_NO(void setVehicleTargetSpeed(RetailScriptObject, float))
    OG297_NO(int32_t vehicleAiState(RetailScriptObject))
    OG297_NO(bool vehicleExploding(RetailScriptObject))
    OG297_NO(bool vehicleExplosionFinished(RetailScriptObject))
    OG297_NO(uint8_t vehicleEventFlags(RetailScriptObject))
    OG297_NO(void setVehicleEventFlags(RetailScriptObject, uint8_t))
    OG297_NO(std::array<bool, 4> vehicleWheelContacts(RetailScriptObject))
    OG297_NO(float vehicleSkid(RetailScriptObject))
    OG297_NO(RetailScriptObject vehiclePath(RetailScriptObject))
    OG297_NO(int32_t vehicleWaypoint(RetailScriptObject))
    OG297_NO(void vehicleSetPath(RetailScriptObject, RetailScriptObject))
    OG297_NO(void vehicleLoopPath(RetailScriptObject, bool))
    OG297_NO(void vehicleTagForKill(RetailScriptObject, bool))
    OG297_NO(void vehicleSetSpeed(RetailScriptObject))
    OG297_NO(void vehicleDriveTo(RetailScriptObject, const RetailScriptVec3&, bool))
    OG297_NO(void vehicleExplode(RetailScriptObject))
    OG297_NO(void vehicleStartDriving(RetailScriptObject))
    OG297_NO(float vehicleHealth(RetailScriptObject))
    OG297_NO(int32_t pathSize(RetailScriptObject))
    OG297_NO(int32_t checkpointRadius(RetailScriptObject))
    OG297_NO(int32_t checkpointMinimumWanted(RetailScriptObject))
    OG297_NO(int32_t checkpointMaximumWanted(RetailScriptObject))
    OG297_NO(bool checkpointStopsPlayer(RetailScriptObject))
    OG297_NO(void shopLock(RetailScriptObject))
    OG297_NO(void shopUnlock(RetailScriptObject))
    OG297_NO(void shopTrigger(RetailScriptObject, bool))
    OG297_NO(bool shopTriggered(RetailScriptObject))
    OG297_NO(RetailScriptObject lockTarget())
    OG297_NO(uint32_t playerFlags())
    OG297_NO(void setPlayerFlags(uint32_t))
    OG297_NO(void playerAddPhotoTarget(RetailScriptObject))
    OG297_NO(void playerAttack(bool))
    OG297_NO(void setPlayerPendingVehicle(RetailScriptObject))
    OG297_NO(void setPlayerCheckpointObject(RetailScriptObject))
    OG297_NO(int32_t playerCarState())
    OG297_NO(void setPlayerCarState(int32_t))
    OG297_NO(void playerInitDriving(bool))
    OG297_NO(void playerStopDriving(int32_t, bool))
    OG297_NO(void playerFinishedStopDriving())
    OG297_NO(void playerSwitchContext(int32_t, bool))
    OG297_NO(int32_t playerAmbientSound())
    OG297_NO(void aiAddNpc(RetailScriptObject, int32_t))
    OG297_NO(void aiAddVehicle(RetailScriptObject, int32_t))
    OG297_NO(void aiRemoveNpc(RetailScriptObject))
    OG297_NO(void aiRemoveVehicle(RetailScriptObject))
    OG297_NO(void setSceneCamera(RetailScriptObject))
    OG297_NO(void cameraEnterMode(int32_t, RetailScriptObject, float, int32_t))
    OG297_NO(void setTouchScreenInputs(bool))
    OG297_NO(void setTextId(int32_t, int32_t, int32_t*))
    OG297_NO(void setTextString(int32_t, const std::string&))
    OG297_NO(int32_t textId(int32_t))
    OG297_NO(void showDialogArrow())
    OG297_NO(void hideDialogArrow())
    OG297_NO(int32_t dialogBottomLimit())
    OG297_NO(void setTutorialIds(int32_t, int32_t))
    OG297_NO(void menuPopTo(const std::string&, bool, bool))
    OG297_NO(void menuPopAll(bool))
    OG297_NO(void menuPush(const std::string&, bool))
    OG297_NO(int32_t menuDepth())
    OG297_NO(int32_t menuStateDepth(const std::string&))
    OG297_NO(void pushBlockingTutorial())
    OG297_NO(void screenDimensions(int32_t&, int32_t&))
    OG297_NO(void hudLimitToWeapon(int32_t))
    OG297_NO(void hudSwitchWeapon(int32_t))
    OG297_NO(void hudShowSpyGauge(bool))
    OG297_NO(void hudSetSpyGauge(float))
    OG297_NO(void hudBlink(int32_t))
    OG297_NO(void hudShow())
    OG297_NO(void setIntroAnimation(int32_t))
    OG297_NO(void setDialogCharacterAnimation(int32_t))
    OG297_NO(int32_t unlockWeapon(int32_t))
    OG297_NO(int32_t weaponLimitedTo(int32_t))
    OG297_NO(void placeItem(int32_t, const RetailScriptVec3&))
    OG297_NO(void removeAllPlacedItems())
    OG297_NO(void setFactionAsEnemy(int32_t))
    OG297_NO(void recordEndChapter())
    OG297_NO(void controlLock())
    OG297_NO(void controlUnlock())
    OG297_NO(uint32_t lrand48())
    OG297_NO(void raiseNpcDespawn(RetailScriptObject))
    OG297_NO(void soundStop(int32_t, int32_t, int32_t))
    OG297_NO(void setSoundUnknown140(bool))
    OG297_NO(void soundPlayEx(int32_t, bool, float, int32_t, bool, float))
    OG297_NO(void soundPlayPriority(int32_t, bool))
    OG297_NO(int32_t wantedLevel())
    OG297_NO(void setWantedLevel(int32_t))
    OG297_NO(void processWantedLevel())
    OG297_NO(void storeWantedLevel())
    OG297_NO(void resetWantedLevel())
    OG297_NO(void lockWantedLevel(int32_t))
    OG297_NO(void unlockWantedLevel())
    OG297_NO(void restoreWantedLevel())
    OG297_NO(void raceReset())
    OG297_NO(bool raceEvaluate())
    OG297_NO(bool racePlayerWinner())
    OG297_NO(void raceReady())
    OG297_NO(void raceGo())
    OG297_NO(void raceSetPlayerPath(RetailScriptObject))
    OG297_NO(void raceAddOpponent(RetailScriptObject, RetailScriptObject, float))
    OG297_NO(int32_t missionState())
    OG297_NO(int32_t missionLastObjectiveText())
    OG297_NO(void missionUpdate(int32_t))
    OG297_NO(void missionStart(int32_t, int32_t))
    OG297_NO(void missionObjective(int32_t, bool))
    OG297_NO(void missionMessage(int32_t))
    OG297_NO(void missionOver())
    OG297_NO(void missionFail())
    OG297_NO(void missionClearConditions())
    OG297_NO(void missionResumeFadeOut())
    OG297_NO(void missionSkipFadeOut())
    OG297_NO(void missionRegisterCondition(const RetailScriptCondition&))
    int32_t cinematicState() override { return *state; }
    void setManagerState(int32_t s) override { *state = s, log->push_back("setManagerState " + std::to_string(s)); }
    OG297_NO(bool tutorialsEnabled())
    OG297_NO(bool screenPressed())
    OG297_NO(void moveObject(RetailScriptObject, RetailScriptObject))
    OG297_NO(void displayOnMinimap(RetailScriptObject, bool, bool))
#undef OG297_NO
};

// RetailScriptManagerHost over the same ScriptManager +0x10 the VM host reads; only the rows this test compares
// are logged.
class SceneWorld : public RetailScriptManagerHost {
public:
    std::vector<std::string>* log = nullptr;
    int32_t state = 0;
    bool barsOver = false;
    int32_t vehicleNameAnimation() override { return -1; }
    bool vehicleNameAnimationOver() override { throw std::runtime_error("unexpected vehicleNameAnimationOver"); }
    void updateVehicleNameAnimation(int32_t) override { throw std::runtime_error("unexpected updateVehicleNameAnimation"); }
    void setVehicleNameAnimation(int32_t) override { throw std::runtime_error("unexpected setVehicleNameAnimation"); }
    void setText(int32_t, int32_t) override { throw std::runtime_error("unexpected setText"); }
    int32_t textId(int32_t) override { throw std::runtime_error("unexpected textId"); }
    std::optional<int32_t> playerVehicleNameText() override { throw std::runtime_error("unexpected playerVehicleNameText"); }
    int32_t cinematicState() override { return state; }
    void setInCutscene() override {}
    void updateSkipButton() override {}
    bool skipButtonTouched() override { return false; }
    void checkScreenPress() override {}
    void setBarsAnimation(int32_t) override {}
    int32_t barsAnimation() override { return 1; }
    bool barsAnimationOver() override { return barsOver; }
    void updateBars(int32_t) override {}
    void setManagerState(int32_t s) override { state = s, log->push_back("setManagerState " + std::to_string(s)); }
    uint32_t playerFlags() override { return 0; }
    bool playerUnknown424() override { return false; }
    int32_t missionState() override { return 0; }
    void enterFailure() override { throw std::runtime_error("unexpected enterFailure"); }
    void missionUpdate(int32_t e) override { log->push_back("missionUpdate " + std::to_string(e)); }
    bool hasNewCompletedAchievements() override { return false; }
    void showNextAchievement() override { throw std::runtime_error("unexpected showNextAchievement"); }
    void hideAchievement() override { throw std::runtime_error("unexpected hideAchievement"); }
    bool tutorialsEnabled() override { return false; }
    int32_t menuDepth() override { return 1; }
    bool hudMessageDisplayed() override { return false; }
    bool playerFlag383() override { return false; }
    bool hudWeaponVisible() override { return false; }
    void showWeaponTutorial() override { throw std::runtime_error("unexpected showWeaponTutorial"); }
    int32_t introAnimation() override { return -1; }
    bool introAnimationOver() override { return true; }
    void updateIntroAnimation(int32_t) override { throw std::runtime_error("unexpected updateIntroAnimation"); }
    bool updateRevive(int32_t) override { return false; }
};

bool compared(const std::string& row)
{
    const auto starts = [&](const char* prefix) { return row.rfind(prefix, 0) == 0; };
    return starts("> update ") || starts("setManagerState ") || starts("missionUpdate ") || row == "~ refresh" ||
           starts("= ");
}

// The program the oracle loaded: the cinematic end, Wait(1000), Wait(1).
std::vector<RetailScriptCommand> program()
{
    std::vector<RetailScriptCommand> commands(3);
    commands[0].opcode = 16;
    commands[1].opcode = 57;
    commands[1].integers[1] = 1000;
    commands[2].opcode = 57;
    commands[2].integers[1] = 1;
    return commands;
}

void replay(const std::string& section, int32_t initialState)
{
    // The oracle's steps and rows of this section.
    std::vector<std::pair<int32_t, std::vector<std::string>>> steps;
    for (const auto& row : originalRows) {
        if (section != row.section) continue;
        const std::string line = row.line;
        if (line.rfind("> update ", 0) == 0) steps.push_back({std::stoi(line.substr(9)), {line}});
        else if (compared(line)) {
            require(!steps.empty(), section + ": a row before the first step");
            steps.back().second.push_back(line);
        }
    }
    require(!steps.empty(), section + ": no original rows");

    RetailScriptVm vm({program()});
    SceneHost host;
    SceneWorld world;
    std::vector<std::string> log;
    host.log = world.log = &log;
    host.state = &world.state;
    world.state = initialState;
    vm.bind(&host);
    vm.setState(0, RetailScriptVm::State::running, RetailScriptVm::anyContext);
    RetailScriptManager manager;
    for (size_t index = 0; index < steps.size(); ++index) {
        const auto& [elapsed, expected] = steps[index];
        world.barsOver = false;
        for (const auto& row : expected) world.barsOver = world.barsOver || row == "setManagerState 0";
        log = {"> update " + std::to_string(elapsed)};
        manager.update(vm, world, elapsed);
        log.push_back("= state=" + std::to_string(world.state) + " index=" + std::to_string(vm.commandIndex(0)) +
                      " counter=" + std::to_string(vm.counter(0)) +
                      " script=" + std::to_string(static_cast<int32_t>(vm.state(0))));
        if (log != expected) {
            std::string message = section + " step " + std::to_string(index) + " differs from the original:";
            for (const auto& row : expected) message += "\n  original: " + row;
            for (const auto& row : log) message += "\n  native:   " + row;
            throw std::runtime_error(message);
        }
    }
    vm.bind(nullptr);
}

void testSceneEndContinuesInTheSameUpdate()
{
    replay("sceneEnd", 3);
    replay("sceneEndIdle", 0);
    // The behaviour the production scene-end handoffs follow (vulkan.cpp, OG-297): in the update that ends the
    // bars animation, Wait(1000) is already loaded; 1000 ms of later updates leave it at 0 and the next update
    // releases it.
    RetailScriptVm vm({program()});
    SceneHost host;
    SceneWorld world;
    std::vector<std::string> log;
    host.log = world.log = &log;
    host.state = &world.state;
    world.state = 3;
    vm.bind(&host);
    vm.setState(0, RetailScriptVm::State::running, RetailScriptVm::anyContext);
    RetailScriptManager manager;
    manager.update(vm, world, 16);
    require(world.state == 3 && vm.commandIndex(0) == 0 && vm.counter(0) == -1, "blocked at the cinematic end");
    world.barsOver = true;
    manager.update(vm, world, 16);
    require(world.state == 0 && vm.commandIndex(0) == 1 && vm.counter(0) == 1000,
            "the cinematic end released and Wait(1000) loaded in the scene's last update");
    manager.update(vm, world, 1000);
    require(vm.commandIndex(0) == 1 && vm.counter(0) == 0, "Wait(1000) still running after 1000 ms");
    manager.update(vm, world, 1);
    require(vm.commandIndex(0) == 2 && vm.counter(0) == 1, "Wait(1000) released 1 ms later");
    vm.bind(nullptr);
}

// OG-711: the failure scenes 90 (arrest) and 91 (death), CinematicStart (15), Dialog (56), CinematicEnd (16) and, in 90,
// Wait 0 (57), as the retail scripts have them.
class DialogHost : public SceneHost {
public:
    int32_t text = -1;
    bool pressed = false;
    std::vector<int32_t> shown;
    RetailScriptObject player() override { return 1; }
    RetailScriptObject vehicle(RetailScriptObject) override { return 0; }
    int32_t raceState() override { return 0; }
    void saveGame() override {}
    void missionIdle() override {}
    uint32_t playerFlags() override { return 0; }
    void setPlayerFlags(uint32_t) override {}
    void setSceneCamera(RetailScriptObject) override {}
    void cameraEnterMode(int32_t, RetailScriptObject, float, int32_t) override {}
    void setTouchScreenInputs(bool) override {}
    void menuPopTo(const std::string&, bool, bool) override {}
    void setTextId(int32_t slot, int32_t id, int32_t* layout) override
    {
        require(slot == 2, "Dialog's text slot");
        if (layout) *layout = 0;
        if (id != -1) shown.push_back(id);
        text = id;
    }
    int32_t textId(int32_t) override { return text; }
    void screenDimensions(int32_t& width, int32_t& height) override { width = 480, height = 320; }
    int32_t dialogBottomLimit() override { return 0; }
    void setDialogCharacterAnimation(int32_t) override {}
    void showDialogArrow() override {}
    void hideDialogArrow() override {}
    bool screenPressed() override { return pressed; }
};

class FailureWorld final : public SceneWorld {
public:
    uint32_t flags = 0;
    bool arrested = false;
    int32_t mission = 0, failures = 0;
    uint32_t playerFlags() override { return flags; }
    bool playerUnknown424() override { return arrested; }
    int32_t missionState() override { return mission; }
    void enterFailure() override { ++failures; }
};

std::vector<std::vector<RetailScriptCommand>> failureScripts()
{
    std::vector<std::vector<RetailScriptCommand>> scripts(92, std::vector<RetailScriptCommand>(1));
    for (const uint32_t id : {90u, 91u}) {
        auto& commands = scripts[id];
        commands.resize(id == 90 ? 4 : 3);
        commands[0].opcode = 15;
        commands[1].opcode = 56;
        commands[1].integers[2] = 2;
        commands[1].integers[3] = id == 90 ? 12384 : 12380;
        commands[2].opcode = 16;
        if (id == 90) commands[3].opcode = 57;
    }
    return scripts;
}

// `first` runs with its Dialog open when the Player dies (`dead`), is arrested or fails the mission; `next` is the scene
// that GSFailure::update starts at the press (0: none, it was seen before). Returns the texts of the Dialogs after it.
// `early`: the second failure comes before the first scene has run a command (OG-706 review, seed 8023).
std::vector<int32_t> failureInScene(uint32_t first, uint32_t next, int32_t cause, bool early = false)
{
    using State = RetailScriptVm::State;
    RetailScriptVm vm(failureScripts());
    DialogHost host;
    FailureWorld world;
    std::vector<std::string> log;
    host.log = world.log = &log;
    host.state = &world.state;
    world.barsOver = true;
    vm.bind(&host);
    RetailScriptManager manager;
    vm.setState(first, State::running, RetailScriptVm::anyContext);
    if (!early) {
        for (int32_t i = 0; i < 6; ++i) manager.update(vm, world, 16);
        require(vm.commandIndex(first) == 1 && host.text != -1 && world.state == 2,
                "OG-711: the first scene's Dialog is open");
    }
    if (cause == 5) world.flags = 0x4000;
    else if (cause == 2) world.arrested = true;
    else world.mission = 6;
    manager.update(vm, world, 16);
    require(world.failures == 1 && manager.failure() == cause, "OG-711: GSFailure is pushed");
    if (next) vm.setState(next, State::running, RetailScriptVm::anyContext); // GSFailure::update 0x2e22c4
    world.flags = 0, world.arrested = false, world.mission = 0;               // PlayerTest::Respawn, Mission::idle
    host.shown.clear();
    manager.update(vm, world, 16); // rewindRunningScripts
    require(vm.commandIndex(first) == 0 && (vm.state(first) == State::running) == !next,
            "OG-711: the first scene starts over, or ends when another scene follows it");
    for (int32_t i = 0; i < 40; ++i) {
        host.pressed = i % 10 == 9; // the player taps the screen
        manager.update(vm, world, 16);
    }
    require(world.state == 0 && vm.state(90) == State::locked && vm.state(91) == State::locked && host.text == -1,
            "OG-711: the scenes end after the taps (" + std::to_string(first) + ", " + std::to_string(next) + ", cause " +
                std::to_string(cause) + "): cinematic state " + std::to_string(world.state) + ", " +
                std::to_string(host.shown.size()) + " Dialog texts");
    vm.bind(nullptr);
    return host.shown;
}

void testFailureInAFailureScene()
{
    using Texts = std::vector<int32_t>;
    require(failureInScene(90, 91, 5) == Texts{12380}, "OG-711: a death in the arrest scene plays the death scene once");
    require(failureInScene(91, 90, 2) == Texts{12384}, "OG-711: an arrest in the death scene plays the arrest scene once");
    require(failureInScene(90, 91, 5, true) == Texts{12380} && failureInScene(91, 90, 2, true) == Texts{12384},
            "OG-711: the same before the first scene has begun");
    // GSFailure::update tests Character::isDead (0x4000 or 0x2000) before +424, whatever s_failure is: a mission that fails, or
    // an arrest, while the Player is dying starts the death scene.
    require(failureInScene(90, 91, 1) == Texts{12380} && failureInScene(90, 91, 2) == Texts{12380},
            "OG-711: the scene that GSFailure started stays, with s_failure 1 or 2 as well");
    // One scene alone starts over, as in the original; its text is still in the slot, so the Dialog stores none.
    require(failureInScene(90, 0, 5) == Texts{}, "OG-711: a death with its scene seen starts the arrest scene over");
    require(failureInScene(91, 0, 2) == Texts{}, "OG-711: an arrest with its scene seen starts the death scene over");
    require(failureInScene(90, 0, 1) == Texts{} && failureInScene(91, 0, 1) == Texts{},
            "OG-711: a failed mission starts a running scene over");
}

// OG-747: the first death or arrest of a game while script 84, the end of script 18's scene, waits for its child 80. The
// expected order without the deviation is the original's (port/build/reviews/OG-748/arm/og747_oracle.txt): 84 starts again
// beside the failure scene, 80's CinematicEnd ends that scene's cinematic, and its Dialog stays. As there, 84 and 80 have
// only their fades, the PlayScript and the CinematicEnd.
class ChildHost final : public DialogHost {
public:
    RetailScriptObject player() override { return 1; }
    void controlLock() override {}
    void controlUnlock() override {}
    void missionSkipFadeOut() override {}
    void missionResumeFadeOut() override {}
};

struct ChildRun {
    bool sceneOver = false, childRestarted = false;
    int32_t text = -1;
};

ChildRun failureWhileAChildWaits(uint32_t scene, int32_t cause)
{
    using State = RetailScriptVm::State;
    auto scripts = failureScripts();
    const auto set = [&](uint32_t id, std::vector<std::pair<int32_t, int32_t>> commands) {
        scripts[id].assign(commands.size(), RetailScriptCommand{});
        for (size_t i = 0; i < commands.size(); ++i) {
            scripts[id][i].opcode = commands[i].first;
            scripts[id][i].integers[1] = commands[i].second;
        }
    };
    set(18, {{57, 60000000}, {15, 0}, {1, 84}, {57, 0}});
    set(80, {{57, 100}, {16, 0}});
    set(84, {{42, 250}, {1, 80}, {41, 250}});
    RetailScriptVm vm(std::move(scripts));
    ChildHost host;
    FailureWorld world;
    std::vector<std::string> log;
    host.log = world.log = &log;
    host.state = &world.state;
    world.barsOver = true;
    vm.bind(&host);
    RetailScriptManager manager;
    vm.setState(18, State::running, RetailScriptVm::anyContext);
    vm.nextCommand(18, -1); // past the wait for the player, which the script starts over with
    for (int32_t i = 0; i < 200 && vm.state(84) != State::waitingForChild; ++i) manager.update(vm, world, 16);
    require(vm.state(18) == State::waitingForChild && vm.state(84) == State::waitingForChild &&
                vm.state(80) == State::running && vm.parent(84) == 18u && world.state == 2,
            "OG-747: 18 waits for 84, 84 waits for 80, in the cinematic");
    if (cause == 5) world.flags = 0x4000;
    else world.arrested = true;
    manager.update(vm, world, 16);
    if (scene) vm.setState(scene, State::running, RetailScriptVm::anyContext); // GSFailure::update 0x2e22c4
    world.flags = 0, world.arrested = false, world.state = 0;
    manager.update(vm, world, 16); // rewindRunningScripts
    require(vm.state(18) == State::running && vm.commandIndex(18) == 0 && vm.state(80) == State::locked,
            "OG-747: the mission's script starts over and the running child ends");
    ChildRun result;
    result.childRestarted = vm.state(84) != State::locked;
    for (int32_t i = 1; i <= 600; ++i) {
        host.pressed = i % 100 == 0 && world.state != 0; // checkScreenPress runs in a cinematic only
        manager.update(vm, world, 16);
    }
    result.sceneOver = world.state == 0 && vm.state(90) == State::locked && vm.state(91) == State::locked;
    result.text = host.text;
    vm.bind(nullptr);
    return result;
}

void testFailureWhileAChildWaits()
{
    for (const auto& [scene, cause] : {std::pair<uint32_t, int32_t>{91, 5}, {90, 2}}) {
        const auto run = failureWhileAChildWaits(scene, cause);
        require(!run.childRestarted, "OG-747: 84 does not start again beside script " + std::to_string(scene));
        require(run.sceneOver && run.text == -1, "OG-747: the player's tap ends the Dialog of script " + std::to_string(scene));
    }
    // Without a failure scene 84 starts again, as in the original.
    const auto run = failureWhileAChildWaits(0, 5);
    require(run.childRestarted && run.sceneOver && run.text == -1, "OG-747: no failure scene, the original's rewind");
}

}

int main()
{
    try {
        testSceneEndContinuesInTheSameUpdate();
        testFailureInAFailureScene();
        testFailureWhileAChildWaits();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "retail_script_scene_end: all checks passed\n";
    return 0;
}
