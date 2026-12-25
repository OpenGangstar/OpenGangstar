// OG-224 (cluster K37): the K37 RetailScriptHost part (world_host_script_flow.h).
//
//   world_host_script_flow_test   replays the original Race (Race.cpp) and ScriptManager::moveObject 0x33f0f9
//                                 traces of port/build/reviews/OG-224/og224_oracle.py (unicorn over the retail
//                                 libsanangeles.so; world_host_script_flow_original.inc) through
//                                 RetailWorldScriptFlow over a recording RetailScriptFlowWorld, then checks the
//                                 ScriptManager / Mission / EventManager / AchievementManager / WantedLevelManager
//                                 routing and the explicit-throw boundaries.
#include "world_host_script_flow.h"

#include "retail_achievements.h"
#include "retail_ai.h"
#include "retail_events.h"
#include "retail_hud.h"
#include "retail_wanted.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct Row {
    const char *section;
    const char *line;
};
const Row originalRows[] = {
#include "world_host_script_flow_original.inc"
};

constexpr std::int32_t evNpcDespawnForTest = 18; // EvNPCDespawn

int checks = 0;
void require(bool condition, const std::string &message) {
    ++checks;
    if (!condition)
        throw std::runtime_error(message);
}
template <class F> void requireThrows(F &&f, const std::string &needle, const std::string &message) {
    ++checks;
    try {
        f();
    } catch (const std::exception &error) {
        if (std::string(error.what()).find(needle) == std::string::npos)
            throw std::runtime_error(message + ": wrong exception: " + error.what());
        return;
    }
    throw std::runtime_error(message + ": no exception");
}

std::string g(float value) {
    char text[64];
    std::snprintf(text, sizeof text, "%.9g", static_cast<double>(value));
    return text;
}
std::string vec(const RetailScriptVec3 &v) { return g(v.x) + "," + g(v.y) + "," + g(v.z); }
std::string hex(std::uint32_t value) {
    char text[32];
    std::snprintf(text, sizeof text, "%#x", value);
    return text;
}

// ---- the recording world (the callees as the oracle logs them)

struct FakeObject {
    std::string name;
    bool enabled = true;
    std::int32_t category = 6;
    RetailScriptVec3 position{};
    RetailScriptQuaternion rotation{};
    std::uint16_t material = 0, triangle = 0;
    std::int32_t radius = 0;
    std::vector<RetailScriptVec3> points; // a Path
    RetailScriptObject path = 0;          // a Vehicle's getPathToFollow
    std::int32_t waypoint = 0;            // a Vehicle's getCurrentWaypoint
    std::uint32_t flags344 = 0x5;
    float speed776 = 0;
    bool destroyed = false; // keepObject finds it no more
};

class FakeWorld final : public RetailScriptFlowWorld {
  public:
    std::map<RetailScriptObject, FakeObject> objects;
    std::map<std::string, RetailScriptObject> handles;
    std::vector<std::string> log;
    RetailScriptObject playerHandle = 0;
    RetailScriptObject playerCar = 0;
    std::uint32_t flags240 = 0;
    RetailScriptObject pending = 0;
    std::int32_t carState = 0;
    bool unknown140 = false;
    bool findCheckpoint = true;

    RetailScriptObject add(const std::string &name) {
        const RetailScriptObject handle = 0x1000 + 0x10 * (objects.size() + 1);
        objects[handle].name = name;
        handles[name] = handle;
        return handle;
    }
    RetailScriptObject operator[](const std::string &name) const {
        if (name == "NULL")
            return 0;
        return handles.at(name);
    }
    FakeObject &at(RetailScriptObject handle) {
        auto found = objects.find(handle);
        if (found == objects.end())
            throw std::logic_error("fake world: no object " + std::to_string(handle));
        return found->second;
    }
    std::string name(RetailScriptObject handle) { return handle ? at(handle).name : "NULL"; }

    RetailScriptObject player() override { return playerHandle; }
    RetailScriptObject gameObjectByName(const std::string &value, bool respawnDead) override {
        log.push_back("findObject " + value + " " + std::to_string(respawnDead ? 1 : 0));
        return findCheckpoint ? (*this)["cp"] : 0;
    }
    std::int32_t objectCategory(RetailScriptObject object) override { return at(object).category; }
    std::optional<std::string> objectName(RetailScriptObject object) override {
        const auto &value = at(object).name; // "" is a LevelObject with no name (LevelObject::GetName NULL)
        return value.empty() ? std::nullopt : std::optional<std::string>(value);
    }
    bool isEnabled(RetailScriptObject object) override { return at(object).enabled; }
    void enable(RetailScriptObject object) override { log.push_back("enable " + name(object)); }
    void disable(RetailScriptObject object) override { log.push_back("disable " + name(object)); }
    void showHighlight(RetailScriptObject object, std::int32_t id) override {
        log.push_back("showHighlight " + name(object) + " " + std::to_string(id));
    }
    RetailScriptVec3 position(RetailScriptObject object) override { return at(object).position; }
    RetailScriptQuaternion rotation(RetailScriptObject object) override { return at(object).rotation; }
    void setPosition(RetailScriptObject object, const RetailScriptVec3 &value) override {
        at(object).position = value;
        log.push_back("SetPosition " + name(object) + " " + vec(value));
    }
    void setRotation(RetailScriptObject object, const RetailScriptQuaternion &q) override {
        log.push_back("SetRotation " + name(object) + " " + g(q.x) + "," + g(q.y) + "," + g(q.z) + "," + g(q.w));
    }
    std::uint16_t materialId(RetailScriptObject object) override { return at(object).material; }
    std::uint16_t triangleId(RetailScriptObject object) override { return at(object).triangle; }
    void initPhysics(RetailScriptObject object, std::uint16_t material, std::uint16_t triangle,
                     const RetailScriptVec3 &value) override {
        log.push_back("PhysicAttributes::Init " + name(object) + ".physics " + std::to_string(material) + " " +
                      std::to_string(triangle) + " " + vec(value));
    }
    RetailScriptObject vehicle(RetailScriptObject character) override {
        if (character != playerHandle)
            throw std::logic_error("fake world: getVehicle of a non-player");
        return playerCar;
    }
    void setVehicleTargetSpeed(RetailScriptObject vehicle, float speed) override { at(vehicle).speed776 = speed; }
    RetailScriptObject vehiclePath(RetailScriptObject vehicle) override { return at(vehicle).path; }
    std::int32_t vehicleWaypoint(RetailScriptObject vehicle) override { return at(vehicle).waypoint; }
    void vehicleSetPath(RetailScriptObject vehicle, RetailScriptObject path) override {
        log.push_back("setPathToFollow " + name(vehicle) + " " + name(path));
    }
    void vehicleSetSpeed(RetailScriptObject vehicle) override { log.push_back("setSpeed " + name(vehicle)); }
    std::int32_t pathSize(RetailScriptObject path) override {
        return static_cast<std::int32_t>(at(path).points.size());
    }
    std::int32_t checkpointRadius(RetailScriptObject checkpoint) override { return at(checkpoint).radius; }
    std::uint32_t playerFlags() override { return flags240; }
    void setPlayerPendingVehicle(RetailScriptObject vehicle) override { pending = vehicle; }
    std::int32_t playerCarState() override { return carState; }
    void setPlayerCarState(std::int32_t state) override { carState = state; }
    void playerStopDriving(std::int32_t state, bool instant) override {
        log.push_back("stopDriving " + std::to_string(state) + " " + std::to_string(instant ? 1 : 0));
    }
    void playerFinishedStopDriving() override { log.push_back("finishedStopDriving"); }
    void aiAddVehicle(RetailScriptObject vehicle, std::int32_t state) override {
        log.push_back("addAI " + name(vehicle) + " " + std::to_string(state));
    }
    void aiRemoveVehicle(RetailScriptObject vehicle) override { log.push_back("removeAI " + name(vehicle)); }
    void setSoundUnknown140(bool value) override { unknown140 = value; }
    void soundPlayEx(std::int32_t sound, bool loop, float volume, std::int32_t fadeMs, bool flag,
                     float pitch) override {
        log.push_back("playEx " + std::to_string(sound) + " pos=NULL loop=" + std::to_string(loop ? 1 : 0) +
                      " vol=" + g(volume) + " fade=" + std::to_string(fadeMs) + " flag=" + std::to_string(flag ? 1 : 0) +
                      " pitch=" + g(pitch) + " cb=0 u140=" + std::to_string(unknown140 ? 1 : 0));
    }
    void displayOnMinimap(RetailScriptObject object, bool visible, bool flag) override {
        log.push_back("displayOnMinimap " + name(object) + " " + std::to_string(visible ? 1 : 0) + " " +
                      std::to_string(flag ? 1 : 0));
    }
    bool pathWaypoint(RetailScriptObject path, std::int32_t index, RetailScriptVec3 &point) override {
        const auto &points = at(path).points;
        if (index < 0)
            throw std::logic_error("fake world: negative waypoint");
        if (static_cast<std::size_t>(index) >= points.size())
            return false;
        point = points[static_cast<std::size_t>(index)];
        return true;
    }
    std::uint32_t vehicleFlags344(RetailScriptObject vehicle) override { return at(vehicle).flags344; }
    void setVehicleFlags344(RetailScriptObject vehicle, std::uint32_t flags) override { at(vehicle).flags344 = flags; }
    void playerSetVehicle(RetailScriptObject vehicle) override { log.push_back("setVehicle " + name(vehicle)); }
    void playerTeleportTo(RetailScriptObject target) override { log.push_back("teleportTo " + name(target)); }
    struct Car final : RetailDriveWellVehicle {
        std::int32_t health() override { return 100; }
        std::uint8_t flags511() override { return 0; }
        void setFlags511(std::uint8_t) override {}
        float speedKmh() override { return 0; }
        std::array<bool, 4> wheelContacts() override { return {true, true, true, true}; }
        float skid() override { return 0; }
    } car;
    RetailDriveWellVehicle &driveWellVehicle(RetailScriptObject vehicle) override {
        log.push_back("driveWellVehicle " + name(vehicle));
        return car;
    }
    void vehicleExplode(RetailScriptObject vehicle) override { log.push_back("explode " + name(vehicle)); }
    void playerAddPhotoTarget(RetailScriptObject target) override { log.push_back("addPhotoTarget " + name(target)); }
    RetailKeptScriptObject keepObject(RetailScriptObject object) override {
        return [this, object] { return at(object).destroyed ? 0 : object; };
    }
};

// ---- the owners

class RecordingMissionHost final : public RetailMissionHost {
  public:
    explicit RecordingMissionHost(RetailMissionConditions &conditions) : slots(conditions) {}
    std::vector<std::string> log;
    RetailMissionConditionSlots slots;
    void note(const std::string &line) { log.push_back(line); }
    void clearInCutscene() override { note("clearInCutscene"); }
    void sampleAndSave() override { note("sampleAndSave"); }
    void setText(std::int32_t slot, std::int32_t text) override {
        note("setText " + std::to_string(slot) + " " + std::to_string(text));
    }
    void setTouchScreenInputs(bool enabled) override { note("setTouchScreenInputs " + std::to_string(enabled)); }
    void loadIntroSprite(const std::string &name) override { note("loadIntroSprite " + name); }
    void setIntroAnimation(std::int32_t a) override { note("setIntroAnimation " + std::to_string(a)); }
    void restartIntroAnimation() override { note("restartIntroAnimation"); }
    std::int32_t introAnimation() override { return 0; }
    bool introAnimationOver() override { return false; }
    void updateIntroAnimation(std::int32_t) override { note("updateIntroAnimation"); }
    void drawIntroAnimation() override { note("drawIntroAnimation"); }
    void soundStop(std::int32_t s) override { note("soundStop " + std::to_string(s)); }
    void playPriorityAudio(std::int32_t s) override { note("playPriorityAudio " + std::to_string(s)); }
    void playSound(std::int32_t s, bool loop) override {
        note("playSound " + std::to_string(s) + " " + std::to_string(loop));
    }
    bool hudVisible() override { return true; }
    void hideHud() override { note("hideHud"); }
    void showHud() override { note("showHud"); }
    void resetWantedLevel() override { note("resetWantedLevel"); }
    bool screenPressed() override { return false; }
    bool blockingCommandsSkipped() override { return false; }
    bool inCinematic() override { return false; }
    void unloadAllSounds() override { note("unloadAllSounds"); }
    void clearPhotoTargets() override { note("clearPhotoTargets"); }
    void addCash(std::int32_t amount, std::int32_t) override { note("addCash " + std::to_string(amount)); }
    void recordMissionCash(std::int32_t amount) override { note("recordMissionCash " + std::to_string(amount)); }
    void recordMissionEnded() override { note("recordMissionEnded"); }
    std::int32_t ambientSound() override { return 0; }
    bool evaluateCondition(std::int32_t, std::int32_t) override { return true; }
    std::int32_t conditionCause(std::int32_t) override { return -1; }
    void drawCondition(std::int32_t) override {}
    void deleteCondition(std::int32_t index) override {
        note("deleteCondition " + std::to_string(index));
        slots.remove(index);
    }
    std::array<std::int32_t, 2> screenDimensions() override { return {480, 320}; }
    void drawRectangle(std::uint8_t, std::int32_t, std::int32_t) override { note("drawRectangle"); }
};

#define K29_UNUSED(sig)                                                                                          \
    sig override { throw std::logic_error("unused K29 call"); }
class RecordingScriptManager final : public RetailScriptManagerHost {
  public:
    std::vector<std::string> log;
    K29_UNUSED(std::int32_t vehicleNameAnimation())
    K29_UNUSED(bool vehicleNameAnimationOver())
    K29_UNUSED(void updateVehicleNameAnimation(std::int32_t))
    K29_UNUSED(void setVehicleNameAnimation(std::int32_t))
    K29_UNUSED(void setText(std::int32_t, std::int32_t))
    K29_UNUSED(std::int32_t textId(std::int32_t))
    K29_UNUSED(std::optional<std::int32_t> playerVehicleNameText())
    std::int32_t cinematicState() override {
        log.push_back("cinematicState");
        return 4;
    }
    K29_UNUSED(void setInCutscene())
    K29_UNUSED(void updateSkipButton())
    K29_UNUSED(bool skipButtonTouched())
    K29_UNUSED(void checkScreenPress())
    K29_UNUSED(void setBarsAnimation(std::int32_t))
    K29_UNUSED(std::int32_t barsAnimation())
    K29_UNUSED(bool barsAnimationOver())
    K29_UNUSED(void updateBars(std::int32_t))
    void setManagerState(std::int32_t state) override { log.push_back("setManagerState " + std::to_string(state)); }
    K29_UNUSED(std::uint32_t playerFlags())
    K29_UNUSED(bool playerUnknown424())
    std::int32_t missionState() override {
        log.push_back("missionState");
        return 6;
    }
    K29_UNUSED(void enterFailure())
    void missionUpdate(std::int32_t elapsed) override { log.push_back("missionUpdate " + std::to_string(elapsed)); }
    K29_UNUSED(bool hasNewCompletedAchievements())
    K29_UNUSED(void showNextAchievement())
    K29_UNUSED(void hideAchievement())
    bool tutorialsEnabled() override {
        log.push_back("tutorialsEnabled");
        return true;
    }
    K29_UNUSED(std::int32_t menuDepth())
    K29_UNUSED(bool hudMessageDisplayed())
    K29_UNUSED(bool playerFlag383())
    K29_UNUSED(bool hudWeaponVisible())
    K29_UNUSED(void showWeaponTutorial())
    K29_UNUSED(std::int32_t introAnimation())
    K29_UNUSED(bool introAnimationOver())
    K29_UNUSED(void updateIntroAnimation(std::int32_t))
    K29_UNUSED(bool updateRevive(std::int32_t))
};

RetailAchievements catalogue() {
    RetailAchievements catalog;
    catalog.stats.resize(50);
    return catalog;
}

class FakeOwners final : public RetailScriptFlowOwners {
  public:
    RetailAchievementState achievementState{catalogue()};
    std::unique_ptr<RetailEventManager> eventManager = std::make_unique<RetailEventManager>();
    RetailWantedLevelManager wanted;
    RetailWantedState wantedStateValue;
    RetailMissionTextState text;
    std::unique_ptr<RetailMission> missionObject;
    bool race = true;
    RetailMissionConditions conditionList;
    RecordingMissionHost host{conditionList};
    bool pressed = false;
    RecordingScriptManager k29;

    RetailAchievementState &achievements() override { return achievementState; }
    RetailEventManager &events() override { return *eventManager; }
    RetailWantedLevelManager &wantedManager() override { return wanted; }
    const RetailWantedState &wantedState() override { return wantedStateValue; }
    RetailMission *mission() override { return missionObject.get(); }
    bool raceCreated() override { return race; }
    RetailMissionHost &missionHost() override { return host; }
    RetailMissionConditions &conditions() override { return conditionList; }
    bool screenPressResult() override { return pressed; }
    RetailScriptManagerHost &scriptManager() override { return k29; }
    RetailMiniMap *minimap() override { return nullptr; }
    // OG-242: the CHudManager +152 SpyGauge MissionConditionDriveWell binds (retail_hud.h).
    struct SpyGauge final : RetailSpyGaugeHud {
        RetailSprite sprite = [] {
            RetailSprite value;
            value.modules.push_back({0, 0, 0, 64, 16});
            value.parts.push_back({0, 0, 0, 0, 0});
            value.frames.resize(141);
            return value;
        }();
        RetailHudSpyGauge gauge{sprite, 140, 141, 143, 109, 177};
        void showSpyGauge(bool show) override { show ? gauge.show() : gauge.hide(); }
        void useSpyBGInSpyGauge() override { gauge.useSpyBG(); }
        void useDriveBadBGInSpyGauge() override { gauge.useDriveBadBG(); }
        void useDriveWellBGInSpyGauge() override { gauge.useDriveWellBG(); }
        void setSpyGaugePercentage(float value) override { gauge.setPercentage(value); }
        const RetailHudSpyGauge &spyGaugeComponent() const override { return gauge; }
    } spyGauge;
    RetailSpyGaugeHud &spyGaugeHud() override { return spyGauge; }
    // OG-264: the condition list reaches the same CHudManager (StayBetween / ProtectCar ctors and dtors), as
    // the world session binds RetailWorldMissionHost::conditions to the application RetailHud.
    FakeOwners() { conditionList.bindSpyGauge(&spyGauge); }
};

// ---- oracle replay

std::map<std::string, std::vector<std::string>> originalSections() {
    std::map<std::string, std::vector<std::string>> sections;
    for (const auto &row : originalRows)
        sections[row.section].push_back(row.line);
    return sections;
}

struct RaceConfig {
    RetailScriptVec3 cpPos{0, 0, 0};
    std::int32_t radius = 5;
    bool playerHasVehicle = true;
    std::map<std::string, RetailScriptVec3> positions;
    std::map<std::string, std::uint32_t> flags;
    std::map<std::string, std::string> paths;
    std::map<std::string, std::int32_t> waypoints;
};
struct RaceInit {
    std::string path = "NULL", cp = "NULL";
    std::int32_t wp = -1, count = 0, rank = 0, state = 0;
    std::array<std::string, 3> opponents{"NULL", "NULL", "NULL"};
};
struct RaceOp {
    std::string name;
    std::string a = {}, b = {};
    float speed = 0;
};

std::vector<std::string> replayRace(const RaceConfig &cfg, const RaceInit &init, const std::vector<RaceOp> &ops) {
    FakeWorld w;
    FakeOwners owners;
    const auto cp = w.add("cp");
    w.at(cp).position = cfg.cpPos;
    w.at(cp).radius = cfg.radius;
    w.at(w.add("path1")).points = {{10, 20, 1}, {30, 40, 2}, {50, 60, 3}};
    w.add("path0");
    for (const char *name : {"v1", "v2", "v3", "pv"}) {
        const auto v = w.add(name);
        auto &object = w.at(v);
        object.category = 3;
        if (cfg.positions.count(name))
            object.position = cfg.positions.at(name);
        if (cfg.flags.count(name))
            object.flags344 = cfg.flags.at(name);
        if (cfg.paths.count(name))
            object.path = w[cfg.paths.at(name)];
        if (cfg.waypoints.count(name))
            object.waypoint = cfg.waypoints.at(name);
    }
    w.playerHandle = w.add("player");
    w.playerCar = cfg.playerHasVehicle ? w["pv"] : 0;

    RetailWorldScriptFlow flow(owners, w);
    auto &r = flow.race();
    r.playerPath = w[init.path];
    r.playerCheckpoint = w[init.cp];
    r.currentWaypoint = init.wp;
    r.opponentCount = init.count;
    r.rank = init.rank;
    r.state = init.state;
    for (std::size_t i = 0; i < 3; ++i)
        r.opponents[i] = w[init.opponents[i]];

    std::vector<std::string> lines;
    const auto state = [&] {
        return "path=" + w.name(r.playerPath) + " cp=" + w.name(r.playerCheckpoint) + " wp=" +
               std::to_string(r.currentWaypoint) + " count=" + std::to_string(r.opponentCount) +
               " rank=" + std::to_string(r.rank) + " state=" + std::to_string(r.state) + " opp=" +
               w.name(r.opponents[0]) + "," + w.name(r.opponents[1]) + "," + w.name(r.opponents[2]);
    };
    lines.push_back("= init " + state());
    for (const auto &op : ops) {
        w.log.clear();
        std::int32_t shown = 0;
        std::string text = op.name;
        if (op.name == "isPlayerWinner")
            shown = flow.racePlayerWinner() ? 1 : 0;
        else if (op.name == "getState")
            shown = flow.raceState();
        else if (op.name == "ready")
            flow.raceReady();
        else if (op.name == "go")
            flow.raceGo();
        else if (op.name == "reset")
            flow.raceReset();
        else if (op.name == "evaluate")
            shown = flow.raceEvaluate() ? 1 : 0;
        else if (op.name == "setPlayerPath") {
            text += " " + op.a;
            flow.raceSetPlayerPath(w[op.a]);
        } else if (op.name == "addOpponent") {
            text += " " + op.a + " " + op.b + " " + g(op.speed);
            flow.raceAddOpponent(w[op.a], w[op.b], op.speed);
        } else
            throw std::logic_error("unknown race op " + op.name);
        for (const auto &line : w.log)
            lines.push_back(text + ": " + line);
        lines.push_back("= " + text + " ret=" + std::to_string(shown) + " " + state());
    }
    for (const char *name : {"v1", "v2", "v3"}) {
        const auto &v = w.at(w[name]);
        lines.push_back(std::string("= ") + name + " speed776=" + g(v.speed776) + " flags344=" + hex(v.flags344));
    }
    return lines;
}

RaceInit raceInit(std::string path, std::string cp, std::int32_t wp, std::int32_t count, std::int32_t rank,
                  std::int32_t state, std::array<std::string, 3> opponents = {"NULL", "NULL", "NULL"}) {
    return RaceInit{std::move(path), std::move(cp), wp, count, rank, state, std::move(opponents)};
}

void compare(const std::map<std::string, std::vector<std::string>> &sections, const std::string &section,
             const std::vector<std::string> &actual) {
    const auto found = sections.find(section);
    require(found != sections.end(), "missing oracle section " + section);
    const auto &expected = found->second;
    for (std::size_t i = 0; i < std::max(expected.size(), actual.size()); ++i) {
        const std::string e = i < expected.size() ? expected[i] : "<none>";
        const std::string a = i < actual.size() ? actual[i] : "<none>";
        require(e == a, section + " row " + std::to_string(i) + ": original `" + e + "` native `" + a + "`");
    }
}

std::size_t replayRaces(const std::map<std::string, std::vector<std::string>> &sections) {
    std::size_t count = 0;
    const auto run = [&](const std::string &label, const RaceConfig &cfg, const RaceInit &init,
                         const std::vector<RaceOp> &ops) {
        compare(sections, "race " + label, replayRace(cfg, init, ops));
        ++count;
    };
    const RaceInit fresh;
    run("lifecycle", {}, fresh,
        {{"isPlayerWinner"}, {"getState"}, {"ready"}, {"getState"}, {"go"}, {"getState"}, {"isPlayerWinner"}});
    run("winner", {}, raceInit("NULL", "NULL", -1, 0, 1, 0), {{"isPlayerWinner"}});
    run("winnerTwo", {}, raceInit("NULL", "NULL", -1, 0, 2, 0), {{"isPlayerWinner"}});
    run("setPlayerPathFind", {}, fresh, {{"setPlayerPath", "path1"}});
    {
        RaceConfig cfg;
        cfg.cpPos = {1, 1, 1};
        run("setPlayerPathKnown", cfg, raceInit("NULL", "cp", 2, 0, 0, 0), {{"setPlayerPath", "path1"}});
    }
    run("setPlayerPathEmpty", {}, raceInit("NULL", "cp", 5, 0, 0, 0), {{"setPlayerPath", "path0"}});
    {
        RaceConfig cfg;
        cfg.flags["v2"] = 0x10000005;
        run("addOpponents", cfg, fresh,
            {{"addOpponent", "NULL", "path1", 100.0f},
             {"addOpponent", "v1", "path1", 120.0f},
             {"addOpponent", "v2", "path0", 87.5f},
             {"addOpponent", "v3", "NULL", 33.3f}});
    }
    {
        RaceConfig cfg;
        cfg.flags["v1"] = 0x10000005;
        cfg.flags["v2"] = 0xffffffff;
        run("reset", cfg, raceInit("path1", "cp", 2, 2, 1, 2, {"v1", "v2", "NULL"}), {{"reset"}});
    }
    run("resetEmpty", {}, raceInit("NULL", "NULL", 7, 0, 3, 3), {{"reset"}});
    RaceConfig base;
    run("evaluateNoPath", base, raceInit("NULL", "cp", -1, 0, 4, 2), {{"evaluate"}});
    run("evaluateNoCp", base, raceInit("path1", "NULL", -1, 0, 4, 2), {{"evaluate"}});
    run("evaluateLastWaypoint", base, raceInit("path1", "cp", 3, 0, 0, 2), {{"evaluate"}});
    {
        RaceConfig cfg = base;
        cfg.playerHasVehicle = false;
        run("evaluateNoVehicle", cfg, raceInit("path1", "cp", 0, 0, 0, 2), {{"evaluate"}});
    }
    run("evaluateRanked", base, raceInit("path1", "cp", 0, 0, 1, 2), {{"evaluate"}});
    {
        RaceConfig cfg = base;
        cfg.positions["pv"] = {10, 0, 99};
        cfg.paths["v1"] = "path1";
        cfg.waypoints["v1"] = 3;
        cfg.waypoints["v2"] = 0;
        run("evaluateOutside", cfg, raceInit("path1", "cp", 0, 2, 0, 2, {"v1", "v2", "NULL"}), {{"evaluate"}});
    }
    {
        RaceConfig cfg = base;
        cfg.cpPos = {0, 0, 7};
        cfg.positions["pv"] = {3, 3.5f, -40};
        cfg.paths["v3"] = "path0";
        cfg.waypoints["v3"] = 0;
        run("evaluateInsideNext", cfg, raceInit("path1", "cp", 0, 1, 0, 2, {"v3", "NULL", "NULL"}),
            {{"evaluate"}, {"evaluate"}, {"isPlayerWinner"}});
    }
    {
        RaceConfig cfg = base;
        cfg.positions["pv"] = {-1.25f, 2.5f, 0};
        run("evaluateInsideLast", cfg, raceInit("path1", "cp", 2, 0, 0, 2), {{"evaluate"}, {"evaluate"}});
    }
    {
        RaceConfig cfg = base;
        cfg.positions["pv"] = {3, 4, 0};
        run("evaluateBoundary", cfg, raceInit("path1", "cp", 0, 0, 0, 2), {{"evaluate"}});
    }
    {
        RaceConfig cfg = base;
        cfg.radius = -5;
        cfg.positions["pv"] = {1, 1, 0};
        run("evaluateNegativeRadius", cfg, raceInit("path1", "cp", 1, 0, 0, 2), {{"evaluate"}});
    }
    {
        RaceConfig cfg = base;
        cfg.cpPos = {100.5f, -20.25f, 0};
        cfg.radius = 3;
        cfg.positions["pv"] = {102.625f, -18.125f, 5};
        run("evaluateFraction", cfg, raceInit("path1", "cp", 0, 0, 0, 2), {{"evaluate"}});
    }
    {
        RaceConfig cfg = base;
        cfg.cpPos = {5, 5, 0};
        cfg.positions["pv"] = {9, 22, 0};
        cfg.paths["v1"] = "path1";
        cfg.waypoints["v1"] = 1;
        run("sequence", cfg, fresh,
            {{"setPlayerPath", "path1"},
             {"addOpponent", "v1", "path1", 72.0f},
             {"evaluate"},
             {"evaluate"},
             {"evaluate"},
             {"reset"},
             {"evaluate"}});
    }
    return count;
}

struct MoveConfig {
    std::string object, target;
    bool o1Enabled = true, playerEnabled = true, hasPlayer = true, driving = false;
    std::uint32_t flags240 = 0;
};

std::vector<std::string> replayMove(const MoveConfig &cfg) {
    FakeWorld w;
    FakeOwners owners;
    const auto object = [&](const std::string &name, RetailScriptVec3 position, RetailScriptQuaternion rotation,
                            std::uint16_t material, std::uint16_t triangle, std::int32_t category) {
        auto &o = w.at(w.add(name));
        o.position = position;
        o.rotation = rotation;
        o.material = material;
        o.triangle = triangle;
        o.category = category;
        return &o;
    };
    object("o1", {1, 2, 3}, {0, 0, 0, 1}, 1, 2, 6)->enabled = cfg.o1Enabled;
    object("t1", {5, 6, 7}, {0, 0, 0.6f, 0.8f}, 12, 345, 6);
    object("v1", {-8, 9.5f, 0.25f}, {0, 0.70710677f, 0, 0.70710677f}, 7, 8, 3);
    auto *player = object("player", {11, -12, 13.5f}, {0, 0, 0, 1}, 0, 0, 255);
    player->enabled = cfg.playerEnabled;
    const auto pv = w.add("pv");
    w.playerHandle = cfg.hasPlayer ? w["player"] : 0;
    w.playerCar = cfg.driving ? pv : 0;
    w.flags240 = cfg.flags240;

    RetailWorldScriptFlow flow(owners, w);
    flow.moveObject(w[cfg.object], w[cfg.target]);
    auto lines = w.log;
    lines.push_back("= +312 " + w.name(w.pending) + " +372 " + std::to_string(w.carState));
    return lines;
}

std::size_t replayMoves(const std::map<std::string, std::vector<std::string>> &sections) {
    std::size_t count = 0;
    const auto run = [&](const std::string &label, const MoveConfig &cfg) {
        compare(sections, "moveObject " + label, replayMove(cfg));
        ++count;
    };
    MoveConfig c;
    c = {"o1", "t1"};
    c.o1Enabled = false;
    run("disabled", c);
    run("object", {"o1", "t1"});
    run("objectToVehicle", {"o1", "v1"});
    c = {"o1", "t1"};
    c.hasPlayer = false;
    run("objectNoPlayer", c);
    c = {"player", "t1"};
    c.playerEnabled = false;
    run("playerDisabled", c);
    c = {"player", "t1"};
    c.flags240 = 0x400;
    c.driving = true;
    run("playerTeleport", c);
    run("playerVehicle", {"player", "v1"});
    c = {"player", "v1"};
    c.flags240 = 0x400;
    c.driving = true;
    run("playerVehicleDriving", c);
    c = {"player", "v1"};
    c.flags240 = 0xffffffff;
    run("playerVehicleFlagNoCar", c);
    c = {"player", "v1"};
    c.flags240 = 0xfffffbff;
    c.driving = true;
    run("playerVehicleCarNoFlag", c);
    return count;
}

// ---- routing and the explicit-throw boundaries

struct Receiver final : RetailEventReceiver {
    std::vector<std::pair<std::int32_t, const RetailLevelObject *>> events;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        const auto *ai = dynamic_cast<const RetailAiEvent *>(&event);
        if (!ai)
            throw std::logic_error("EvNPCDespawn is not a RetailAiEvent");
        events.emplace_back(event.eventId(), ai->subject());
    }
};

void routing() {
    FakeWorld w;
    FakeOwners owners;
    RetailWorldScriptFlow flow(owners, w);

    // AchievementManager::recordEndChapter 0x345a21: incrementStat(24, 1).
    flow.recordEndChapter();
    flow.recordEndChapter();
    require(owners.achievementState.stat(24) == 2, "recordEndChapter increments stat 24");

    // EventManager::raise (EvNPCDespawn 18, target +8) / refresh.
    Receiver receiver;
    owners.eventManager->attach(evNpcDespawnForTest, &receiver);
    flow.raiseNpcDespawn(0x1230); // raise refreshes first: the pending attach applies
    require(receiver.events.size() == 1 && receiver.events[0].first == 18 &&
                reinterpret_cast<std::uintptr_t>(receiver.events[0].second) == 0x1230,
            "raiseNpcDespawn raises EvNPCDespawn(18, target)");
    owners.eventManager->detach(evNpcDespawnForTest, &receiver);
    flow.refreshEvents(); // applies the pending detach
    flow.raiseNpcDespawn(0x1240);
    require(receiver.events.size() == 1, "refreshEvents applies the pending detach");

    // WantedLevelManager +8.
    owners.wanted.level = 4;
    require(flow.wantedLevel() == 4, "wantedLevel reads WantedLevelManager +8");

    // K29 ScriptManager rows.
    require(flow.cinematicState() == 4 && flow.missionState() == 6 && flow.tutorialsEnabled(), "K29 reads");
    flow.setManagerState(3);
    flow.missionUpdate(0);
    require(owners.k29.log == std::vector<std::string>{"cinematicState", "missionState", "tutorialsEnabled",
                                                       "setManagerState 3", "missionUpdate 0"},
            "K29 routing order");

    // ScriptManager +0x18 / saveGame.
    owners.pressed = true;
    require(flow.screenPressed(), "screenPressed reads ScriptManager +0x18");
    flow.saveGame();
    require(owners.host.log == std::vector<std::string>{"sampleAndSave"}, "saveGame is SaveGame::SampleAndSave");
    owners.host.log.clear();

    // Without a Mission (+0x3c NULL) the ScriptManager wrappers do nothing; a condition is dropped.
    flow.missionIdle();
    flow.missionStart(0, 1000);
    flow.missionObjective(5, false);
    flow.missionOver();
    flow.missionFail();
    flow.missionClearConditions();
    w.add("npc");
    flow.missionRegisterCondition({RetailScriptCondition::Kind::protectNpc, w["npc"], 7});
    require(owners.host.log.empty() && owners.conditionList.size() == 0, "NULL Mission: no callee, no condition");

    // With a Mission: the conditions enter Mission +0xc4 in order, clearConditions deletes them in order.
    owners.missionObject = std::make_unique<RetailMission>(owners.text);
    auto &mission = *owners.missionObject;
    w.add("car");
    w.add("marker");
    flow.missionRegisterCondition({RetailScriptCondition::Kind::protectNpc, w["npc"], 7});
    flow.missionRegisterCondition({RetailScriptCondition::Kind::protectCar, w["car"], 9});
    flow.missionRegisterCondition({RetailScriptCondition::Kind::stayWithin, w["marker"], 5000, 1234});
    flow.missionRegisterCondition({RetailScriptCondition::Kind::beQuick, 0, 60000});
    RetailScriptCondition spy{RetailScriptCondition::Kind::stayBetween, w["npc"]};
    spy.maximum = 4000;
    spy.minimum = 500;
    flow.missionRegisterCondition(spy);
    w.log.clear();
    flow.missionRegisterCondition({RetailScriptCondition::Kind::photographQuickly, w["npc"], 20000});
    require(w.log == std::vector<std::string>{"addPhotoTarget npc"},
            "OG-748: PhotographQuickly's constructor makes its target a photo target of the Player");
    flow.missionRegisterCondition({RetailScriptCondition::Kind::driveWell, w["car"]});
    require(mission.registeredConditions() == 7 && owners.conditionList.size() == 7, "seven conditions registered");
    require(owners.conditionList.cause(0) == 7 && owners.conditionList.cause(1) == 9 &&
                owners.conditionList.cause(2) == -1,
            "ProtectNPC / ProtectCar failure causes");
    require(owners.conditionList.driveWell(6) != nullptr && w.log.back() == "driveWellVehicle car",
            "DriveWell keeps the Vehicle");
    flow.missionRegisterCondition({RetailScriptCondition::Kind::beQuick, 0, 1});
    flow.missionRegisterCondition({RetailScriptCondition::Kind::beQuick, 0, 2}); // a ninth: dropped
    require(mission.registeredConditions() == 8 && owners.conditionList.size() == 8, "Mission holds eight");
    flow.missionClearConditions();
    require(mission.registeredConditions() == 0 && owners.conditionList.size() == 0 &&
                owners.host.log.size() == 8 && owners.host.log.front() == "deleteCondition 0" &&
                owners.host.log.back() == "deleteCondition 7",
            "missionClearConditions deletes slots 0..7");
    owners.host.log.clear();

    // missionOver: Mission::end (its own clearInCutscene for an unstarted mission), then bIsInCutscene = 0.
    flow.missionOver();
    require(owners.host.log == std::vector<std::string>{"clearInCutscene", "clearInCutscene"}, "missionOver");
    owners.host.log.clear();
    flow.missionStart(3, 1000); // no such mission: Mission::start returns at once
    flow.missionObjective(42, true);
    require(owners.host.log.empty() && owners.text.lastObjectiveText == 42, "missionObjective(silent)");
    flow.missionIdle();
    require(!owners.host.log.empty() && owners.host.log.back() == "setText 9 -1", "missionIdle runs Mission::idle");

    // OG-265: SetUsUpTheBomb (opcode 74) keeps its Vehicle; the failing BeQuick timer explodes it through
    // vehicleExplode, on every failing evaluate (0x337b65), and nothing earlier. Its cause is -1.
    owners.host.log.clear();
    w.log.clear();
    flow.missionRegisterCondition({RetailScriptCondition::Kind::setUsUpTheBomb, w["car"], 30});
    require(mission.registeredConditions() == 1 && owners.conditionList.size() == 1 &&
                owners.conditionList.cause(0) == -1 && w.log.empty(),
            "SetUsUpTheBomb registered, nothing exploded at construction");
    RetailMissionConditionSlots bombSlots(owners.conditionList);
    bombSlots.setFrame({false, {}, [](std::string_view) -> std::optional<RetailMissionTargetState> {
                            throw std::logic_error("SetUsUpTheBomb looked a target up by name");
                        }});
    require(bombSlots.evaluate(0, 30) && w.log.empty(), "SetUsUpTheBomb timer running");
    require(!bombSlots.evaluate(0, 16) && w.log == std::vector<std::string>{"explode car"},
            "SetUsUpTheBomb expired: Vehicle::explode on its Vehicle");
    require(!bombSlots.evaluate(0, 16) && w.log.size() == 2 && w.log.back() == "explode car",
            "every failing evaluate explodes again");
    flow.missionClearConditions();
    require(mission.registeredConditions() == 0 && owners.conditionList.size() == 0 && w.log.size() == 2,
            "clearing the bomb does not explode");
    owners.host.log.clear();
    w.log.clear();

    // Strict stops.
    requireThrows([&] { flow.missionRegisterCondition({RetailScriptCondition::Kind::setUsUpTheBomb, 0, 30}); },
                  "NULL", "SetUsUpTheBomb of NULL");
    spy.maximum = 4000.5f;
    requireThrows([&] { flow.missionRegisterCondition(spy); }, "not an integer", "fractional StayBetween");
    requireThrows([&] { flow.missionRegisterCondition({RetailScriptCondition::Kind::protectNpc, 0, 1}); }, "NULL",
                  "ProtectNPC of NULL");
    require(owners.conditionList.size() == 0 && mission.registeredConditions() == 0, "strict stops add nothing");
    // A target with no name: the native conditions are keyed by target name (RetailMissionConditions::add).
    const auto unnamed = w.add("");
    requireThrows([&] { flow.missionRegisterCondition({RetailScriptCondition::Kind::protectCar, unnamed, 9}); },
                  "has none", "ProtectCar of an unnamed Vehicle");
    require(owners.conditionList.size() == 0 && mission.registeredConditions() == 0, "unnamed targets add nothing");
    // OG-265: DriveWell (ctor 0x337151) and SetUsUpTheBomb (ctor 0x337bc9) keep their Vehicle* with no name
    // lookup: opcode 72's unnamed traffic car registers.
    flow.missionRegisterCondition({RetailScriptCondition::Kind::driveWell, unnamed});
    require(owners.conditionList.size() == 1 && mission.registeredConditions() == 1 &&
                owners.conditionList.driveWell(0) != nullptr && w.log.back() == "driveWellVehicle ",
            "DriveWell of an unnamed Vehicle keeps that Vehicle");
    flow.missionRegisterCondition({RetailScriptCondition::Kind::setUsUpTheBomb, unnamed, 0});
    require(owners.conditionList.size() == 2 && mission.registeredConditions() == 2, "SetUsUpTheBomb of an unnamed Vehicle");
    w.log.clear();
    RetailMissionConditionSlots unnamedSlots(owners.conditionList);
    unnamedSlots.setFrame({false, {}, [](std::string_view) -> std::optional<RetailMissionTargetState> {
                               throw std::logic_error("looked an unnamed Vehicle up by name");
                           }});
    require(!unnamedSlots.evaluate(1, 16) && w.log == std::vector<std::string>{"explode "},
            "the unnamed bomb Vehicle explodes by identity");
    flow.missionClearConditions();
    require(owners.conditionList.size() == 0 && mission.registeredConditions() == 0, "cleared");
}

// OG-753: every call the constructors, evaluates and destructors of the conditions make on their target, the HUD, the
// EventManager, the MenuManager and the Player, in the order of the ARM code (review/calls.tsv).
void conditionCalls() {
    using Kind = RetailScriptCondition::Kind;
    using Log = std::vector<std::string>;
    FakeWorld w;
    FakeOwners owners;
    RetailWorldScriptFlow flow(owners, w);
    owners.missionObject = std::make_unique<RetailMission>(owners.text);
    struct World final : RetailMissionConditionWorld {
        std::vector<std::string> &log;
        std::map<std::int32_t, std::string> shown;
        explicit World(std::vector<std::string> &sink) : log(sink) {}
        void setMenuText(std::int32_t slot, const std::string *text) override {
            log.push_back("setText " + std::to_string(slot) + " " + (text ? *text : "NULL"));
            if (text)
                shown[slot] = *text;
            else
                shown.erase(slot);
        }
        bool menuText(std::int32_t slot) override { return shown.count(slot) != 0; }
        std::string gameString(std::int32_t id) override { return "string" + std::to_string(id); }
        void clearPhotoTargets() override { log.push_back("clearPhotoTargets"); }
    } world{w.log};
    owners.conditionList.bindWorld(&world);
    RetailStayBetweenEvents events;
    events.attach = [&](std::string_view target, std::shared_ptr<bool>) -> std::shared_ptr<void> {
        w.log.push_back("attach " + std::string(target));
        return std::make_shared<int>(0);
    };
    events.detach = [&](std::shared_ptr<void>) { w.log.push_back("detach"); };
    owners.conditionList.bindStayBetweenEvents(&events);
    const auto marker = w.add("marker"), npc = w.add("npc"), car = w.add("car");

    RetailMissionTargetState target{};
    std::array<float, 3> position{};
    bool cinematic = false;
    auto &slots = owners.host.slots;
    const auto evaluate = [&](std::int32_t elapsed) {
        w.log.clear();
        slots.setFrame({cinematic, position, [&](std::string_view) { return std::optional{target}; }});
        return slots.evaluate(0, elapsed);
    };
    const auto calls = [&](const Log &expected, const std::string &what) {
        std::string got;
        for (const auto &line : w.log)
            got += " [" + line + "]";
        require(w.log == expected, "OG-753 " + what + ", got" + got);
    };
    const auto add = [&](const RetailScriptCondition &condition) {
        w.log.clear();
        flow.missionRegisterCondition(condition);
    };
    const auto clear = [&] {
        w.log.clear();
        flow.missionClearConditions();
    };

    // MissionConditionStayWithin 0x3381a9, 0x33820d, 0x3385d9.
    add({Kind::stayWithin, marker, 5000, 1234});
    calls({"displayOnMinimap marker 1 1", "showHighlight marker 1"}, "StayWithin constructor");
    require(evaluate(100), "StayWithin inside");
    calls({"setText 15 NULL"}, "StayWithin inside: slot 16 has no text");
    position = {60 * 100, 0, 0};
    require(evaluate(100), "StayWithin outside");
    calls({"setText 16 string1234", "setText 15 00:09:9"}, "StayWithin leaves its radius");
    require(evaluate(1000), "StayWithin outside");
    calls({"setText 15 00:08:9"}, "StayWithin stays outside: slot 16 is set once");
    position = {};
    require(evaluate(100), "StayWithin inside again");
    calls({"setText 16 NULL", "setText 15 NULL"}, "StayWithin comes back");
    clear();
    calls({"displayOnMinimap marker 0 1", "showHighlight marker -1", "setText 15 NULL", "setText 16 NULL"},
          "StayWithin destructor");

    // A target that was destroyed first has no marks to take back.
    add({Kind::stayWithin, marker, 5000, 1234});
    w.at(marker).destroyed = true;
    clear();
    calls({"setText 15 NULL", "setText 16 NULL"}, "StayWithin destructor without its target");
    w.at(marker).destroyed = false;

    // MissionConditionStayBetween 0x337eb5, 0x338111.
    RetailScriptCondition spy{Kind::stayBetween, npc};
    spy.maximum = 4000;
    spy.minimum = 500;
    add(spy);
    calls({"attach npc", "showHighlight npc 0"}, "StayBetween constructor");
    clear();
    calls({"detach", "showHighlight npc -1"}, "StayBetween destructor");

    // MissionConditionBeQuick::evaluate 0x336af9 and its destructor.
    add({Kind::beQuick, 0, 61000});
    calls({}, "BeQuick constructor");
    require(evaluate(60950), "BeQuick runs");
    calls({"setText 15 01:01:0"}, "BeQuick shows the time before the subtraction");
    cinematic = true;
    require(evaluate(100), "BeQuick waits in a cinematic");
    calls({"setText 15 NULL"}, "BeQuick hides its timer in a cinematic");
    require(evaluate(100), "BeQuick waits in a cinematic");
    calls({}, "BeQuick has no timer left to hide");
    cinematic = false;
    require(evaluate(100), "BeQuick runs on");
    calls({"setText 15 00:00:0"}, "BeQuick shows its last time");
    require(!evaluate(100), "BeQuick ends");
    calls({"setText 15 NULL"}, "BeQuick ends");
    clear();
    calls({"setText 15 NULL"}, "BeQuick destructor");

    // MissionConditionSetUsUpTheBomb 0x337b65: BeQuick's evaluate, then the explosion.
    add({Kind::setUsUpTheBomb, car, 30});
    require(evaluate(30), "the bomb ticks");
    calls({"setText 15 00:00:0"}, "SetUsUpTheBomb shows its timer");
    require(!evaluate(30), "the bomb explodes");
    require(w.log.size() == 2 && std::count(w.log.begin(), w.log.end(), "setText 15 NULL") == 1 &&
                std::count(w.log.begin(), w.log.end(), "explode car") == 1,
            "OG-753 SetUsUpTheBomb ends");
    clear();
    calls({"setText 15 NULL"}, "SetUsUpTheBomb destructor");

    // MissionConditionPhotographQuickly 0x3374b5, 0x3373d1 and its destructor.
    add({Kind::photographQuickly, npc, 1000});
    calls({"addPhotoTarget npc"}, "PhotographQuickly constructor");
    require(evaluate(100), "PhotographQuickly runs");
    calls({"setText 15 00:01:0"}, "PhotographQuickly shows its timer");
    target.photographed = true;
    require(evaluate(100), "photographed");
    calls({"clearPhotoTargets", "setText 15 NULL"}, "PhotographQuickly: the photograph");
    require(evaluate(100), "photographed before");
    calls({}, "PhotographQuickly: nothing after the photograph");
    clear();
    calls({"setText 15 NULL"}, "PhotographQuickly destructor");
    target.photographed = false;
    add({Kind::photographQuickly, npc, 50});
    evaluate(100);
    require(!evaluate(100), "PhotographQuickly too late");
    calls({}, "PhotographQuickly too late: the text stays for the destructor");
    clear();

    // The conditions without a text.
    add({Kind::protectNpc, npc, 7});
    require(evaluate(100), "ProtectNPC");
    clear();
    add({Kind::protectCar, car, 9});
    require(evaluate(100), "ProtectCar");
    clear();
    calls({}, "ProtectNPC and ProtectCar call nothing on these");
    owners.conditionList.bindWorld(nullptr);
    owners.conditionList.bindStayBetweenEvents(nullptr);
}

void boundaries() {
    {
        FakeWorld w;
        FakeOwners owners;
        owners.race = false;
        RetailWorldScriptFlow flow(owners, w);
        requireThrows([&] { flow.raceReady(); }, "loadMissions", "Race before ScriptManager::loadMissions");
        // addOpponent(NULL) returns before reading any Race field (0x33880a), so it does not stop here.
        flow.raceAddOpponent(0, 0, 50);
        require(w.log.empty(), "addOpponent(NULL) touches nothing");
    }
    FakeWorld w;
    FakeOwners owners;
    RetailWorldScriptFlow flow(owners, w);
    for (const char *name : {"cp", "path1", "v1", "v2", "v3", "v4", "o1"})
        w.add(name);
    w.at(w["path1"]).points = {{1, 2, 3}};
    for (const char *name : {"v1", "v2", "v3", "v4"})
        flow.raceAddOpponent(w[name] == w["v4"] ? 0 : w[name], w["path1"], 50);
    require(flow.race().opponentCount == 3, "three opponents");
    w.log.clear();
    requireThrows([&] { flow.raceAddOpponent(w["v4"], w["path1"], 50); }, "40-byte Race", "a fourth opponent");
    require(w.log.empty() && flow.race().opponentCount == 3, "the fourth opponent throws before any callee");

    // setPlayerPath: NULL path (Path::getWaypoint on NULL), no CheckpointRace_dummy with a waypoint.
    requireThrows([&] { flow.raceSetPlayerPath(0); }, "NULL", "setPlayerPath(NULL)");
    flow.raceReset();
    flow.race().playerCheckpoint = 0;
    w.findCheckpoint = false;
    requireThrows([&] { flow.raceSetPlayerPath(w["path1"]); }, "CheckpointRace_dummy", "no race checkpoint");
    // evaluate without a Player.
    flow.race().playerPath = w["path1"];
    flow.race().playerCheckpoint = w["cp"];
    flow.race().currentWaypoint = 0;
    w.playerHandle = 0;
    requireThrows([&] { flow.raceEvaluate(); }, "GetPlayer", "evaluate without a Player");
    // OG-712: moveObject of a Player on his way out of a car: his exit ends before he sits in the target. The states of
    // getting in (1 to 5, 12, 13) and a Player on foot (0) go through the original's statements alone.
    {
        const auto car = w.add("og712 car");
        w.at(car).category = 3;
        w.playerHandle = w.add("og712 player");
        w.at(w.playerHandle).category = 255;
        w.playerCar = car;
        w.flags240 = 0;
        for (std::int32_t state = 0; state <= 16; ++state) {
            w.log.clear();
            w.carState = state;
            flow.moveObject(w.playerHandle, car);
            const auto ended = std::count(w.log.begin(), w.log.end(), "finishedStopDriving");
            const bool leaving = state >= 6 && state != 12 && state != 13;
            require(ended == (leaving ? 1 : 0) && (!leaving || w.log.front() == "finishedStopDriving") &&
                        w.carState == 5 && w.pending == car,
                    "OG-712: moveObject with +372 = " + std::to_string(state));
        }
        w.playerHandle = 0;
    }
    // moveObject on NULL.
    requireThrows([&] { flow.moveObject(0, w["o1"]); }, "NULL", "moveObject(NULL, target)");
    requireThrows([&] { flow.moveObject(w["o1"], 0); }, "NULL", "moveObject(object, NULL)");
    // displayOnMinimap on NULL.
    requireThrows([&] { flow.displayOnMinimap(0, true, true); }, "NULL", "displayOnMinimap(NULL)");
}

} // namespace

int main() {
    try {
        const auto sections = originalSections();
        const auto races = replayRaces(sections);
        const auto moves = replayMoves(sections);
        require(races + moves == sections.size(), "every oracle section replayed (" + std::to_string(races + moves) +
                                                      " of " + std::to_string(sections.size()) + ")");
        routing();
        conditionCalls();
        boundaries();
        std::cout << "world_host_script_flow: " << sizeof originalRows / sizeof originalRows[0] << " original rows, "
                  << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "world_host_script_flow: " << error.what() << "\n";
        return 1;
    }
}
