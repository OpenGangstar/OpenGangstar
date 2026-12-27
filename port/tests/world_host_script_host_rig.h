#pragma once

// OG-746 step 7b-1: the interpreter that a world session runs, for tests: a RetailScriptVm whose owner is the
// RetailScriptHostFacade over the production parts K33..K37 (world_host_script_facade.h), over the native objects of the
// K33 rig (tests/world_host_script_rig.h). The tests of the opcodes used the hook host of the removed city game before.
//
// Each part here is the production part with a log in front of the calls that change something: the row is written in the
// words of the oracles ("showHighlight Loco_00 -1") and the production part then does its work. Three groups are recorded
// only, because their owners are whole subsystems with their own tests: the animations by name (K33), the AIManager (K35)
// and everything of the MenuManager, the CHudManager and the SoundManager (K38). What a test does not set is strict.

#include "world_host_script_rig.h"

#include "retail_audio.h"
#include "retail_achievements.h"
#include "retail_camera.h"
#include "retail_events.h"
#include "retail_hud.h"
#include "retail_mission.h"
#include "retail_mission_lifecycle.h"
#include "retail_random_position.h"
#include "retail_wanted.h"
#include "retail_wanted_test_host.h"
#include "retail_world_resources.h"
#include "world_host_script_facade.h"
#include "world_host_spawn.h"
#include "world_host_wanted.h"

#include <algorithm>
#include <map>
#include <optional>
#include <string_view>

namespace script_rig {

// ---------------------------------------------------------------- the payload of a script record
inline std::vector<std::uint8_t> scriptWord(std::int32_t value) {
    const auto bits = static_cast<std::uint32_t>(value);
    return {static_cast<std::uint8_t>(bits >> 24), static_cast<std::uint8_t>(bits >> 16),
            static_cast<std::uint8_t>(bits >> 8), static_cast<std::uint8_t>(bits)};
}
inline std::vector<std::uint8_t> scriptText(std::string_view value) {
    auto bytes = scriptWord(static_cast<std::int32_t>(value.size()));
    bytes.insert(bytes.end(), value.begin(), value.end());
    return bytes;
}
template <class... Parts> std::vector<std::uint8_t> scriptPayload(const Parts &...parts) {
    std::vector<std::uint8_t> bytes;
    const auto add = [&](const std::vector<std::uint8_t> &part) { bytes.insert(bytes.end(), part.begin(), part.end()); };
    const auto one = [&](const auto &value) {
        if constexpr (std::is_convertible_v<decltype(value), std::int32_t>)
            add(scriptWord(value));
        else
            add(scriptText(value));
    };
    (one(parts), ...);
    return bytes;
}

// ---------------------------------------------------------------- the log
inline RetailScriptObject objectHandle(const RetailLevelObject &object) { return RetailWorldScriptGame::handle(&object); }
inline std::string shortNumber(float value) {
    char text[32];
    std::snprintf(text, sizeof text, "%g", static_cast<double>(value));
    return text;
}
struct HostLog {
    std::vector<std::string> rows;
    const RetailLevelObject *player = nullptr;
    std::string name(RetailScriptObject object) const {
        if (!object)
            return "NULL";
        auto &level = RetailWorldScriptGame::levelObject(object, "the log of the script host rig");
        if (&level == player)
            return "Player";
        return level.name() ? level.name() : "unnamed";
    }
    void add(std::string row) { rows.push_back(std::move(row)); }
    std::vector<std::string> take() { return std::exchange(rows, {}); }
};

// ---------------------------------------------------------------- the parts
class TapObjects : public RetailWorldScriptObjects {
  public:
    TapObjects(RetailScriptObjectsOwners &owners, HostLog &l) : RetailWorldScriptObjects(owners), log(l) {}
    // Set by a test whose objects have no scene, or that only asks which highlight a command asks for
    // (LevelObject::showHighlight 0x316d86 has its own oracle in tests/world_host_script_objects.cpp).
    bool recordHighlights = false;
    void enable(RetailScriptObject o) {
        log.add("enable " + log.name(o));
        RetailWorldScriptObjects::enable(o);
    }
    void disable(RetailScriptObject o) {
        log.add("disable " + log.name(o));
        RetailWorldScriptObjects::disable(o);
    }
    void showHighlight(RetailScriptObject o, std::int32_t id) {
        log.add("showHighlight " + log.name(o) + " " + std::to_string(id));
        if (!recordHighlights)
            RetailWorldScriptObjects::showHighlight(o, id);
    }
    void stop(RetailScriptObject o) {
        log.add("stop " + log.name(o));
        RetailWorldScriptObjects::stop(o);
    }
    RetailScriptVec3 front(RetailScriptObject o) {
        log.add("front " + log.name(o));
        return RetailWorldScriptObjects::front(o);
    }
    void setAnimation(RetailScriptObject o, const std::string &name, std::int32_t speed, bool a, bool b, bool c) {
        log.add("setAnimation " + log.name(o) + " " + name + flags(speed, a, b, c));
    }
    void setNextAnimation(RetailScriptObject o, const std::string &name, std::int32_t speed, bool a, bool b, bool c) {
        log.add("setNextAnimation " + log.name(o) + " " + name + flags(speed, a, b, c));
    }
    void setNextAnimationIndex(RetailScriptObject o, std::int32_t id, std::int32_t speed, bool a, bool b, bool c) {
        log.add("setNextAnimation " + log.name(o) + " " + std::to_string(id) + flags(speed, a, b, c));
    }

  private:
    static std::string flags(std::int32_t speed, bool a, bool b, bool c) {
        return " " + std::to_string(speed) + " " + std::to_string(a) + std::to_string(b) + std::to_string(c);
    }
    HostLog &log;
};

class TapVehicles : public RetailWorldScriptVehicles {
  public:
    TapVehicles(const RetailScriptVehicleOwners &owners, HostLog &l) : RetailWorldScriptVehicles(owners), log(l) {}
    void vehicleExplode(RetailScriptObject o) {
        log.add("explode " + log.name(o));
        RetailWorldScriptVehicles::vehicleExplode(o);
    }
    void vehicleStartDriving(RetailScriptObject o) {
        log.add("startDriving " + log.name(o));
        RetailWorldScriptVehicles::vehicleStartDriving(o);
    }
    // Vehicle +648 is written by Vehicle::step 0x30c035 alone, which no rig runs: a test may give what a step left.
    std::optional<float> skid;
    float vehicleSkid(RetailScriptObject o) { return skid ? *skid : RetailWorldScriptVehicles::vehicleSkid(o); }

  private:
    HostLog &log;
};

class TapNpcs : public RetailWorldScriptNpcs {
  public:
    TapNpcs(RetailScriptNpcsOwners &owners, HostLog &l) : RetailWorldScriptNpcs(owners), log(l) {}
    void setTurnDirection(RetailScriptObject o, const RetailScriptVec3 &d) {
        log.add("direction " + log.name(o) + " " + shortNumber(d.x) + " " + shortNumber(d.y) + " " + shortNumber(d.z));
        RetailWorldScriptNpcs::setTurnDirection(o, d);
    }
    void startTurn(RetailScriptObject o, float speed) {
        log.add("turn " + log.name(o) + " " + shortNumber(speed));
        RetailWorldScriptNpcs::startTurn(o, speed);
    }
    void npcSetPath(RetailScriptObject o, RetailScriptObject path) {
        log.add("setPathToFollow " + log.name(o) + " " + log.name(path));
        RetailWorldScriptNpcs::npcSetPath(o, path);
    }
    void aiAddNpc(RetailScriptObject o, std::int32_t state) { log.add("addAI " + log.name(o) + " " + std::to_string(state)); }
    void aiRemoveNpc(RetailScriptObject o) { log.add("removeAI " + log.name(o)); }
    void aiAddVehicle(RetailScriptObject o, std::int32_t state) {
        log.add("addAI " + log.name(o) + " " + std::to_string(state));
    }
    void aiRemoveVehicle(RetailScriptObject o) { log.add("removeAI " + log.name(o)); }

  private:
    HostLog &log;
};

class TapPlayer : public RetailWorldScriptPlayer {
  public:
    TapPlayer(RetailScriptPlayerOwners &owners, HostLog &l) : RetailWorldScriptPlayer(owners), log(l) {}
    void cameraEnterMode(std::int32_t mode, RetailScriptObject target, float seconds, std::int32_t) {
        log.add("camera " + std::to_string(mode) + " " + log.name(target) + " " + shortNumber(seconds) +
                (scene ? " " + scene() : std::string()));
    }
    std::function<std::string()> scene; // set by a test that asks which scene camera the manager holds then
    void playerAttack(bool flag) { log.add("attack " + std::to_string(flag)); }
    void playerStopDriving(std::int32_t state, bool instant) {
        log.add("stopDriving " + std::to_string(state) + " " + std::to_string(instant));
    }
    void controlLock() { log.add("controlLock"); }
    void controlUnlock() { log.add("controlUnlock"); }

  private:
    HostLog &log;
};

class TapFlow : public RetailWorldScriptFlow {
  public:
    TapFlow(RetailScriptFlowOwners &owners, RetailScriptFlowWorld &world, HostLog &l)
        : RetailWorldScriptFlow(owners, world), log(l) {}
    // Set by a test that only asks whether the command moves the object (ScriptManager::moveObject has its own oracle in
    // tests/world_host_script_flow.cpp).
    bool recordMoves = false;
    int refreshes = 0, saves = 0;
    void refreshEvents() {
        ++refreshes;
        RetailWorldScriptFlow::refreshEvents();
    }
    void saveGame() {
        ++saves;
        RetailWorldScriptFlow::saveGame();
    }
    void moveObject(RetailScriptObject o, RetailScriptObject target) {
        log.add("moveObject " + log.name(o) + " " + log.name(target));
        if (!recordMoves)
            RetailWorldScriptFlow::moveObject(o, target);
    }
    void displayOnMinimap(RetailScriptObject o, bool visible, bool flag) {
        log.add("displayOnMinimap " + log.name(o) + " " + std::to_string(visible));
        RetailWorldScriptFlow::displayOnMinimap(o, visible, flag);
    }

  private:
    HostLog &log;
};

// K38: the MenuManager, the CHudManager's rows and the SoundManager, recorded.
class RecordingUi {
  public:
    explicit RecordingUi(HostLog &l) : log(l) {}
    std::int32_t depth = 0;
    void setTextId(std::int32_t slot, std::int32_t id, std::int32_t *) { row("setText", slot, id); }
    void setTextString(std::int32_t slot, const std::string &text) {
        log.add("setText " + std::to_string(slot) + " " + text);
    }
    std::int32_t textId(std::int32_t) { return -1; }
    void showDialogArrow() { log.add("showDialogArrow"); }
    void hideDialogArrow() { log.add("hideDialogArrow"); }
    std::int32_t dialogBottomLimit() { return 0; }
    void menuPopTo(const std::string &state, bool a, bool b) {
        log.add("popTo " + state + " " + std::to_string(a) + std::to_string(b));
    }
    void menuPopAll(bool) { log.add("popAll"); }
    void menuPush(const std::string &state, bool) { log.add("push " + state); }
    std::int32_t menuDepth() { return depth; }
    std::int32_t menuStateDepth(const std::string &) { return -1; }
    void pushBlockingTutorial() { log.add("pushBlockingTutorial"); }
    void hudLimitToWeapon(std::int32_t weapon) { row("limitToWeapon", weapon); }
    void hudSwitchWeapon(std::int32_t weapon) { row("switchWeapon", weapon); }
    void hudShowSpyGauge(bool show) { row("showSpyGauge", show); }
    void hudSetSpyGauge(float fraction) {
        log.add("setSpyGauge " + shortNumber(fraction));
        spyGauge = fraction;
    }
    std::optional<float> spyGauge; // the exact value of the last hudSetSpyGauge
    void hudBlink(std::int32_t element) { row("blink", element); }
    void hudShow() { log.add("showHud"); }
    void setIntroAnimation(std::int32_t animation) { row("introAnimation", animation); }
    void setDialogCharacterAnimation(std::int32_t animation) { row("characterAnimation", animation); }
    void soundStop(std::int32_t sound, std::int32_t, std::int32_t) { row("soundStop", sound); }
    void soundPlayEx(std::int32_t sound, bool, float, std::int32_t, bool, float) { row("playEx", sound); }
    void soundPlayPriority(std::int32_t sound, bool) { row("playPriority", sound); }

  private:
    template <class... Values> void row(const char *name, Values... values) {
        std::string text = name;
        ((text += " " + std::to_string(static_cast<int>(values))), ...);
        log.add(std::move(text));
    }
    HostLog &log;
};

// ---------------------------------------------------------------- the world behind the parts
// The K20 seat view of a Vehicle (Character +188, PlayerTest +188): its identity and its position.
struct RigSeat final : RetailNpcVehicle {
    RetailVehicle &vehicle;
    explicit RigSeat(RetailVehicle &v) : vehicle(v) {}
    [[noreturn]] static void no(const char *what) { throw std::logic_error(std::string("script host rig seat: ") + what); }
    void setDriver(RetailCharacter *) override { no("setDriver"); }
    bool isLowVehicle() override { no("isLowVehicle"); }
    std::int32_t seatedAnimation() override { no("seatedAnimation"); }
    RetailActorHeadingPoint getPosition() override { return vehicle.getPosition(); }
    RetailActorHeadingPoint getRight() override { no("getRight"); }
    RetailActorHeadingPoint getFront() override { no("getFront"); }
    RetailSceneMatrix absoluteTransformation() override { no("absoluteTransformation"); }
    RetailActorHeadingPoint leftDoorAbsolutePosition() override { no("leftDoorAbsolutePosition"); }
    RetailActorHeadingPoint rightDoorAbsolutePosition() override { no("rightDoorAbsolutePosition"); }
    RetailLevelObject *driver() override { no("driver"); }
    bool isEnabled() override { return vehicle.enabled(); }
    bool explosionFlag() override { no("explosionFlag"); }
    bool explosionFinished() override { no("explosionFinished"); }
    float getSpeed() override { no("getSpeed"); }
    const void *leftDoor() override { no("leftDoor"); }
    const void *rightDoor() override { no("rightDoor"); }
    Point doorAbsolutePosition(const void *) override { no("doorAbsolutePosition"); }
    const void *nearestDoorDummy(const Point &) override { no("nearestDoorDummy"); }
    std::array<Point, 4> collisionRect(float) override { no("collisionRect"); }
    Point wheelPosition(std::size_t) override { no("wheelPosition"); }
    void setWheelGroundHeight(std::size_t, float) override { no("setWheelGroundHeight"); }
    RetailLevelObject &levelObject() override { return vehicle; }
};

// The callees of an NPC outside itself that a placed NPC and its end reach.
struct RigNpcHost final : StrictNpcHost {
    explicit RigNpcHost(HostLog &l) : log(l) {}
    HostLog &log;
    void removeAI(RetailNpc &) override {}
    void setAlpha(RetailActorScene &, std::uint8_t, std::int32_t) override {}
    void setMaterialType(RetailActorScene &, std::int32_t) override {}
    void displayOnMinimap(RetailNpc &npc, bool visible, bool) override {
        log.add("npc displayOnMinimap " + log.name(objectHandle(npc)) + " " + std::to_string(visible));
    }
};

// The callees of a Vehicle outside itself, recorded (as tests/world_host_script_vehicles.cpp).
struct RigVehicleHost final : StrictVehicleHost {
    explicit RigVehicleHost(HostLog &l) : log(l) { trails.init(4, 60, 0, 600, 25, 0.15f); }
    HostLog &log;
    RetailTrailManager trails;
    RetailAchievementState *achievements = nullptr;
    void add(const std::string &row) { log.add("vehicle " + row); }
    const RetailLevelObject *playerObject = nullptr;
    const RetailLevelObject *player() override { return playerObject; }
    RetailVehicle *playerVehicle() override { return nullptr; }
    const RetailVehicle *playerMoveTarget() override { return nullptr; }
    bool hasNode(RetailVehicle &, RetailVehicleNode) override { return false; }
    void vehicleDestroyed(RetailVehicle &) override { add("raise EvVehicleDestroyed"); }
    void destroyCarSounds(RetailVehicle &) override {}
    void dropExplosionAnimator(RetailVehicle &) override {}
    void saveAndStopRadio(RetailVehicle &) override { add("saveAndStopRadio"); }
    void stopSound(std::int32_t id) override { add("stopSound " + std::to_string(id)); }
    void stopCarSounds(RetailVehicle &) override { add("stopCarSounds"); }
    void updateCarSounds(RetailVehicle &, float, std::uint32_t) override {}
    void startCarSounds(RetailVehicle &) override { add("startCarSounds"); }
    void setMaterialFlag(RetailVehicle &, RetailVehicleNode, std::int32_t, bool) override { add("setMaterialFlag"); }
    void setColor(RetailVehicle &, RetailVehicleNode, std::uint32_t, std::int32_t) override { add("setColor"); }
    std::int32_t playSound(std::int32_t id, bool, bool) override {
        add("playSound " + std::to_string(id));
        return -1;
    }
    void drawExplosion(const RetailVehiclePoint &, const RetailVehiclePoint &) override { add("drawExplosion"); }
    bool explosionDamageOwned(RetailVehicle &, float) override { return true; }
    void applyExplosionDamage(RetailVehicle &, const RetailVehiclePoint &, float radius, std::int32_t damage) override {
        add("applyExplosionDamage " + shortNumber(radius) + " " + std::to_string(damage));
    }
    void recordDestroyedVehicle(RetailVehicle &) override {
        add("recordDestroyedVehicle");
        if (achievements)
            achievements->recordDestroyedVehicle();
    }
    void displayOnMinimap(RetailVehicle &, bool visible, bool) override {
        add("displayOnMinimap " + std::to_string(visible));
    }
    void vehicleDeactivated(RetailVehicle &) override { add("raise EvVehicleDeactivated"); }
    RetailTrailManager &trailManager() override { return trails; }
};

// ScriptManager +0x18's K29 owner: the state of the cinematic, the Mission's state and the tutorials.
class RigScriptManager final : public RetailScriptManagerHost {
  public:
    explicit RigScriptManager(HostLog &l) : log(l) {}
    HostLog &log;
    std::int32_t state = 0; // ScriptManager +16
    std::function<std::int32_t()> missionStateOf;
    std::function<void(std::int32_t)> updateMission;
    bool tutorials = false;
    [[noreturn]] static void no() { throw std::logic_error("script host rig: a K29 call that no Script VM row makes"); }
    std::int32_t cinematicState() override { return state; }
    void setManagerState(std::int32_t value) override {
        log.add("setState " + std::to_string(value));
        state = value;
    }
    std::int32_t missionState() override { return missionStateOf(); }
    void missionUpdate(std::int32_t elapsed) override { updateMission(elapsed); }
    bool tutorialsEnabled() override { return tutorials; }
    std::int32_t vehicleNameAnimation() override { no(); }
    bool vehicleNameAnimationOver() override { no(); }
    void updateVehicleNameAnimation(std::int32_t) override { no(); }
    void setVehicleNameAnimation(std::int32_t) override { no(); }
    void setText(std::int32_t, std::int32_t) override { no(); }
    std::int32_t textId(std::int32_t) override { no(); }
    std::optional<std::int32_t> playerVehicleNameText() override { no(); }
    void setInCutscene() override { no(); }
    void updateSkipButton() override { no(); }
    bool skipButtonTouched() override { no(); }
    void checkScreenPress() override { no(); }
    void setBarsAnimation(std::int32_t) override { no(); }
    std::int32_t barsAnimation() override { no(); }
    bool barsAnimationOver() override { no(); }
    void updateBars(std::int32_t) override { no(); }
    std::uint32_t playerFlags() override { no(); }
    bool playerUnknown424() override { no(); }
    void enterFailure() override { no(); }
    bool hasNewCompletedAchievements() override { no(); }
    void showNextAchievement() override { no(); }
    void hideAchievement() override { no(); }
    std::int32_t menuDepth() override { no(); }
    bool hudMessageDisplayed() override { no(); }
    bool playerFlag383() override { no(); }
    bool hudWeaponVisible() override { no(); }
    void showWeaponTutorial() override { no(); }
    std::int32_t introAnimation() override { no(); }
    bool introAnimationOver() override { no(); }
    void updateIntroAnimation(std::int32_t) override { no(); }
    bool updateRevive(std::int32_t) override { no(); }
};

// Mission.cpp's callees: recorded. The conditions are the slots of the one list (as RetailWorldMissionHost).
class RigMissionHost final : public RetailMissionHost {
  public:
    RigMissionHost(HostLog &l, RetailMissionConditions &list) : log(l), slots(list) {}
    HostLog &log;
    RetailMissionConditionSlots slots;
    std::function<RetailMissionConditionSlots::Frame()> frame;
    void clearInCutscene() override { log.add("clearInCutscene"); }
    void sampleAndSave() override {}
    void setText(std::int32_t slot, std::int32_t text) override {
        log.add("setText " + std::to_string(slot) + " " + std::to_string(text));
    }
    void setTouchScreenInputs(bool enabled) override { log.add("touchScreenInputs " + std::to_string(enabled)); }
    void loadIntroSprite(const std::string &name) override { log.add("introSprite " + name); }
    void setIntroAnimation(std::int32_t animation) override { log.add("introAnimation " + std::to_string(animation)); }
    void restartIntroAnimation() override { log.add("restartIntroAnimation"); }
    std::int32_t introAnimation() override { return -1; }
    bool introAnimationOver() override { return true; }
    void updateIntroAnimation(std::int32_t) override {}
    void drawIntroAnimation() override {}
    void soundStop(std::int32_t sound) override { log.add("soundStop " + std::to_string(sound)); }
    void playPriorityAudio(std::int32_t sound) override { log.add("playPriority " + std::to_string(sound)); }
    void playSound(std::int32_t sound, bool) override { log.add("sound " + std::to_string(sound)); }
    bool hudVisible() override { return true; }
    void hideHud() override { log.add("hideHud"); }
    void showHud() override { log.add("showHud"); }
    void resetWantedLevel() override { log.add("resetWantedLevel"); }
    bool screenPressed() override { return false; }
    bool blockingCommandsSkipped() override { return false; }
    bool inCinematic() override { return false; }
    void unloadAllSounds() override { log.add("unloadAllSounds"); }
    void clearPhotoTargets() override { log.add("clearPhotoTargets"); }
    void addCash(std::int32_t amount, std::int32_t) override { log.add("addCash " + std::to_string(amount)); }
    void recordMissionCash(std::int32_t) override {}
    void recordMissionEnded() override {}
    std::int32_t ambientSound() override { return 0; }
    bool evaluateCondition(std::int32_t index, std::int32_t elapsed) override {
        slots.setFrame(frame ? frame() : RetailMissionConditionSlots::Frame{});
        return slots.evaluate(index, elapsed);
    }
    std::int32_t conditionCause(std::int32_t index) override { return slots.cause(index); }
    void drawCondition(std::int32_t index) override { slots.draw(index); }
    void deleteCondition(std::int32_t index) override { slots.remove(index); }
    std::array<std::int32_t, 2> screenDimensions() override { return {480, 320}; }
    void drawRectangle(std::uint8_t, std::int32_t, std::int32_t) override {}
};

// CHudManager +152 (retail_hud.h), the real component. Frame 140 of huds.bsprite has a first module 171 wide, the only
// thing that its constructor reads.
struct RigSpyGauge final : RetailSpyGaugeHud {
    RetailSprite sprite = [] {
        RetailSprite value;
        value.modules.push_back({0, 0, 0, 171, 16});
        value.parts.push_back({0, 0, 0, 0, 0});
        value.frames.resize(144);
        return value;
    }();
    RetailHudSpyGauge gauge{sprite, 140, 141, 143, 109, 177};
    void showSpyGauge(bool show) override { show ? gauge.show() : gauge.hide(); }
    void useSpyBGInSpyGauge() override { gauge.useSpyBG(); }
    void useDriveBadBGInSpyGauge() override { gauge.useDriveBadBG(); }
    void useDriveWellBGInSpyGauge() override { gauge.useDriveWellBG(); }
    void setSpyGaugePercentage(float value) override {
        gauge.setPercentage(value);
        lastPercentage = value;
    }
    const RetailHudSpyGauge &spyGaugeComponent() const override { return gauge; }
    std::optional<float> lastPercentage; // of the last Gauge::setPercentage call: the gauge keeps only fillRight
};
struct RigMedia final : RetailMediaBackend {
    void playBig(unsigned, float, bool) override { throw std::logic_error("script host rig: playBig"); }
    void setVolumeBig(unsigned, float) override {}
    void stopBig(unsigned) override {}
    void stopAll() override {}
    void setPitch(unsigned, float) override {}
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0.f; }
    void pump() override {}
};
struct RigTutorial final : RetailWorldWantedTutorial {
    HostLog &log;
    explicit RigTutorial(HostLog &l) : log(l) {}
    void setTutorialIds(std::int32_t first, std::int32_t second) override {
        log.add("tutorialIds " + std::to_string(first) + " " + std::to_string(second));
    }
    void pushBlockingTutorial() override { log.add("pushBlockingTutorial"); }
};
// The scenes of the highlight pool: LevelObject::showHighlight 0x316d86 needs the first animator's timeline.
struct RigHighlightFactory final : RetailScenePoolFactory {
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        auto scene = std::make_shared<RetailActorScene>(sceneFixture());
        auto library = std::make_shared<CityAnimationLibrary>();
        library->path = "./highlight_anim.bdae";
        library->animationCount = 1;
        library->tracks.push_back({0, "source", "body-node", CityAnimationTransform::translation, 1, 0, 1,
                                   {{0, {0, 0, 0, 0}}, {300, {1, 2, 3, 0}}}});
        library->clips.push_back({"turn", 300, {}, CityAnimationSource{0, 0, 300}});
        scene->root().addAnimator(RetailColladaAnimator::create(library));
        return scene;
    }
};
// An object whose +0x14 node a test can give (what an earlier showHighlight left).
template <class Object> struct Highlighted final : Object {
    using Object::Object;
    void giveHighlight(RetailActorScene &node) { this->attachHighlight(RetailLevelObjectTables::noPool, node); }
};

// ---------------------------------------------------------------- the rig
struct ScriptHostRig : ScriptRigBase,
                       RetailScriptHostOwners,
                       RetailScriptObjectsOwners,
                       RetailScriptNpcsOwners,
                       RetailScriptPlayerOwners,
                       RetailScriptFlowOwners,
                       RetailSpawnVehicleCallees,
                       RetailSpawnPhysicCallees {
    using Host = RetailScriptHostFacade<TapObjects, TapVehicles, TapNpcs, TapPlayer, TapFlow, RecordingUi>;

    HostLog log;
    RigVehicleHost vehicles{log};
    RigNpcHost people{log};
    RetailNpcWorld peopleWorld{characterWorld, npcGlobals, people};
    RigHighlightFactory highlightFactory;
    RetailLevelObjectHighlights highlightTables;
    RetailMissionTextState text;
    RetailMission missionObject{text};
    bool missionLoaded = true; // ScriptManager +0x3c
    RetailMissionHost *missionHostOf = nullptr;     // a test's own callees of the Mission instead of missionCallees
    RetailDriveWellVehicle *driveWellOf = nullptr;  // a test's own Vehicle reads of MissionConditionDriveWell
    RetailMissionConditions conditionList;
    RigMissionHost missionCallees{log, conditionList};
    RigScriptManager manager{log};
    RigSpyGauge spyGauge;
    RetailWantedTestHost wantedCallees;
    RetailWantedState wantedLevelManager;
    RetailAchievementState achievementState{[] {
        RetailAchievements catalog;
        catalog.stats.resize(50);
        return catalog;
    }()};
    std::unique_ptr<RetailEventManager> eventManager = std::make_unique<RetailEventManager>();
    RetailAudio audio{std::vector<std::string>(8, "sound_wav"), std::make_unique<RigMedia>()};
    RetailCameraManager cameraManager;
    RigTutorial tutorialOwner{log};
    std::map<const RetailLevelObject *, std::shared_ptr<RigSeat>> seats;
    std::int32_t nextMetatype = 0;

    // RetailScriptFlowFacadeWorld without its RetailWorldSession: every row of the facade goes through the facade, the
    // others are the same native reads and calls.
    struct FlowWorld;
    std::unique_ptr<FlowWorld> flowWorld;

    TapObjects k33{*this, log};
    TapVehicles k34{RetailScriptVehicleOwners{[this] { return &gom; }, *this, *this}, log};
    TapNpcs k35{*this, log};
    TapPlayer k36{*this, log};
    RecordingUi k38{log};
    std::unique_ptr<TapFlow> k37;
    Host facade{*this, k33, k34, k35, k36, k38};
    RetailScriptHost &host = facade;

    inline ScriptHostRig();
    inline ~ScriptHostRig() override;

    // ---- objects. `name` is a record of the metatype catalogue of its own, so that GetMetatypeFromName finds it.
    CityGameObjectBasic record(const std::string &name, std::int32_t category, const std::array<float, 3> &position,
                               std::uint32_t flags, std::int32_t metatype) {
        if (metatype < 0)
            metatype = nextMetatype++;
        if (metatype >= static_cast<std::int32_t>(metatypes.records.size()))
            throw std::logic_error("script host rig: no metatype is left.");
        auto &type = metatypes.records[static_cast<std::size_t>(metatype)];
        type.name = name;
        type.sourceNameLength = static_cast<std::uint32_t>(name.size());
        CityGameObjectBasic b = basic(0, flags, -1, position);
        b.name = name;
        b.objectType = category;
        b.model = "kind.bdae";
        return b;
    }
    template <class Object> Object &placed(Object &object, CityGameObjectBasic basic) {
        static_cast<RetailLevelObject &>(object).load(std::move(basic), factory);
        listed(object);
        return object;
    }
    // GameObjectManager::Add, unless Load already did it.
    void listed(RetailLevelObject &object) {
        if (!object.linked())
            gom.add(object, 0);
    }
    Highlighted<RetailNpc> &npc(const std::string &name, const std::array<float, 3> &position = {}, std::uint32_t flags = 1) {
        return placed(make<Highlighted<RetailNpc>>(peopleWorld), record(name, 5, position, flags, -1));
    }
    Highlighted<RetailVehicle> &vehicle(const std::string &name, const std::array<float, 3> &position = {},
                                        std::uint32_t flags = 1) {
        auto &car = placed(make<Highlighted<RetailVehicle>>(level, box2d, vehicles), record(name, 3, position, flags, -1));
        seats[&car] = std::make_shared<RigSeat>(car);
        return car;
    }
    Highlighted<RetailTransformation> &marker(const std::string &name, const std::array<float, 3> &position = {},
                                              std::uint32_t flags = 1) {
        RetailMarkerRecord r;
        r.basic = record(name, 10, position, flags, -1);
        r.basic.model.clear();
        auto &object = make<Highlighted<RetailTransformation>>(kinds);
        object.load(std::move(r));
        listed(object);
        return object;
    }
    RetailCheckpointObject &checkpoint(const std::string &name, const std::array<float, 3> &position, std::int32_t radius,
                                       bool stopsPlayer, std::int32_t metatype = -1, std::int32_t minimumWanted = -1,
                                       std::int32_t maximumWanted = -1) {
        RetailCheckpointRecord r;
        r.marker.basic = record(name, 6, position, 0, metatype);
        r.marker.basic.model.clear();
        r.unknown88 = radius;
        r.unknown84 = minimumWanted;
        r.unknown80 = maximumWanted;
        r.unknown92 = stopsPlayer;
        auto &object = make<RetailCheckpointObject>(kinds);
        object.load(std::move(r));
        listed(object);
        return object;
    }
    RetailPath &path(const std::string &name) {
        RetailPathRecord r;
        r.basic = record(name, 1, {}, 0, -1);
        r.basic.model.clear();
        r.values = {100, 0, 0, 200, 0, 0};
        auto &object = make<RetailPath>(kinds);
        object.load(std::move(r));
        listed(object);
        return object;
    }
    RetailSceneCameraObject &sceneCamera(const std::string &name, const std::array<float, 3> &position = {}) {
        RetailSceneCameraRecord r;
        r.basic = record(name, 12, position, 0, -1);
        r.basic.model.clear();
        auto &object = make<RetailSceneCameraObject>(kinds);
        object.load(std::move(r));
        listed(object);
        return object;
    }
    // Character +188 / PlayerTest +188 with +0xec / +0xf0 bit 0x400 (seated), as the end of the way into a car leaves them.
    void seat(RetailNpc &character, RetailVehicle &car, bool inVehicle = true) {
        character.setVehicle(seats.at(&car));
        if (inVehicle)
            character.movementState().movementFlags |= 0x400u;
    }
    void seatPlayer(RetailVehicle *car) {
        ScriptRigBase::player->carState().vehicle = ScriptRigBase::player->objectWords().word(car);
        auto &flags = ScriptRigBase::player->movementState().movementFlags;
        flags = car ? flags | 0x400u : flags & ~0x400u;
    }
    void placePlayer(const std::array<float, 3> &position) { ScriptRigBase::player->setPosition(position); }
    // A pool node as a highlight that showHighlight left, visible or hidden.
    std::vector<std::shared_ptr<RetailActorScene>> givenHighlights;
    template <class Object> void giveHighlight(Object &object, bool visible) {
        givenHighlights.push_back(std::make_shared<RetailActorScene>(sceneFixture()));
        givenHighlights.back()->root().setVisible(visible);
        object.giveHighlight(*givenHighlights.back());
    }
    // A program that the VM of this host runs. Its first script is unlocked, as UnlockScript does it.
    std::unique_ptr<RetailScriptExecution> run(CityScriptProgram program, std::optional<std::uint32_t> unlocked = 0u) {
        auto scripts = std::make_unique<RetailScriptExecution>(std::move(program));
        scripts->vm().setOwner(host);
        playerHost.blockingCommandsSkipped = [vm = &scripts->vm()] { return vm->areBlockingCommandsSkipped(); };
        if (unlocked)
            scripts->unlock(*unlocked, -1, 0);
        return scripts;
    }

    // ---- RetailScriptHostOwners
    RetailPlayerObject *scriptPlayer() override { return ScriptRigBase::player.get(); }
    RetailPlayerObject *player() override { return ScriptRigBase::player.get(); }
    RetailGameObjectManagerLists *gameObjectLists() override { return &gom; }
    RetailLevelObjectTables &levelTables() override { return tables; }
    RetailAudio &soundManager() override { return audio; }
    RetailWantedLevelManager &wantedManager() override { return wantedLevelManager.manager(); }
    RetailWantedHost &wantedHost() override { return wantedCallees; }
    RetailMission *mission() override { return missionLoaded ? &missionObject : nullptr; }
    RetailMissionHost &missionHost() override {
        return missionHostOf ? *missionHostOf : static_cast<RetailMissionHost &>(missionCallees);
    }
    RetailCameraManager &camera() override { return cameraManager; }
    RetailWorldWantedTutorial &tutorial() override { return tutorialOwner; }
    // ---- K33
    RetailActorAnimationGlobals &animation() override { return ScriptRigBase::animation; }
    std::array<float, 3> cameraPosition() override { return {}; }
    RetailMiniMap *minimap() override { return &kindHost.map; }
    RetailLock &lock() override { throw std::logic_error("script host rig: Lock::getInstance"); }
    std::int32_t lrand48() override { return 0; }
    RetailLevelObjectKindsGlobals &kindGlobals() override { return ScriptRigBase::kindGlobals; }
    // ---- K09
    void clean(RetailVehicle &) override { throw std::logic_error("script host rig: Vehicle::clean"); }
    void setSpeed(RetailVehicle &car) override { log.add("setSpeed " + log.name(objectHandle(car))); }
    void init(RetailLevelObject &object, std::uint16_t material, std::uint16_t triangle, const RetailSpawnVector &) override {
        log.add("PhysicAttributes::Init " + log.name(objectHandle(object)) + " " + std::to_string(material) + " " +
                std::to_string(triangle));
    }
    float height(RetailLevelObject &, const RetailSpawnVector &) override {
        throw std::logic_error("script host rig: GetHeight");
    }
    // ---- K35
    RetailAiManager &aiManager() override { throw std::logic_error("script host rig: AIManager"); }
    RetailAiNpcBinding &npcAi(RetailNpc &) override { throw std::logic_error("script host rig: npcAi"); }
    RetailAiVehicle &vehicleAi(RetailVehicle &) override { throw std::logic_error("script host rig: vehicleAi"); }
    RetailLevelObject *objectVehicle(RetailCharacter &character) override {
        const auto held = character.getVehicle(); // vt+0xbc
        return held ? &dynamic_cast<RigSeat &>(*held).vehicle : nullptr;
    }
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &car) override { return seats.at(&car); }
    void getOutOfVehicle(RetailNpc &, bool, bool) override { throw std::logic_error("script host rig: getOutOfVehicle"); }
    // ---- K36
    RetailControlManager &controls() override { throw std::logic_error("script host rig: CControlManager"); }
    RetailControlHost &controlHost() override { throw std::logic_error("script host rig: RetailControlHost"); }
    RetailPlayerCameraHost &cameraHost() override { throw std::logic_error("script host rig: camera host"); }
    RetailWeaponManager *weapons() override { return &(ScriptRigBase::weapons); }
    RetailFactions &factions() override { return ScriptRigBase::factions; }
    std::array<std::int32_t, 2> screenDimensions() override { return {480, 320}; }
    // ---- K37
    RetailAchievementState &achievements() override { return achievementState; }
    RetailEventManager &events() override { return *eventManager; }
    const RetailWantedState &wantedState() override { return wantedLevelManager; }
    bool raceCreated() override { return true; }
    RetailMissionConditions &conditions() override { return conditionList; }
    bool screenPressResult() override { return false; }
    RetailScriptManagerHost &scriptManager() override { return manager; }
    RetailSpyGaugeHud &spyGaugeHud() override { return spyGauge; }
};

struct ScriptHostRig::FlowWorld final : RetailScriptFlowWorld {
    ScriptHostRig &rig;
    RetailScriptHost &h;
    RetailWorldDriveWellVehicles<RetailVehicle> driveWell;
    FlowWorld(ScriptHostRig &r, RetailScriptHost &facade) : rig(r), h(facade) {}
    static RetailVehicle &car(RetailScriptObject o) {
        return dynamic_cast<RetailVehicle &>(RetailWorldScriptGame::levelObject(o, "script host rig: a Vehicle"));
    }
    RetailScriptObject player() override { return h.player(); }
    RetailScriptObject gameObjectByName(const std::string &n, bool dead) override { return h.gameObjectByName(n, dead); }
    std::int32_t objectCategory(RetailScriptObject o) override { return h.objectCategory(o); }
    std::optional<std::string> objectName(RetailScriptObject o) override { return h.objectName(o); }
    bool isEnabled(RetailScriptObject o) override { return h.isEnabled(o); }
    void enable(RetailScriptObject o) override { h.enable(o); }
    void disable(RetailScriptObject o) override { h.disable(o); }
    void showHighlight(RetailScriptObject o, std::int32_t id) override { h.showHighlight(o, id); }
    RetailScriptVec3 position(RetailScriptObject o) override { return h.position(o); }
    RetailScriptQuaternion rotation(RetailScriptObject o) override { return h.rotation(o); }
    void setPosition(RetailScriptObject o, const RetailScriptVec3 &v) override { h.setPosition(o, v); }
    void setRotation(RetailScriptObject o, const RetailScriptQuaternion &q) override { h.setRotation(o, q); }
    std::uint16_t materialId(RetailScriptObject o) override { return h.materialId(o); }
    std::uint16_t triangleId(RetailScriptObject o) override { return h.triangleId(o); }
    void initPhysics(RetailScriptObject o, std::uint16_t m, std::uint16_t t, const RetailScriptVec3 &p) override {
        h.initPhysics(o, m, t, p);
    }
    RetailScriptObject vehicle(RetailScriptObject o) override { return h.vehicle(o); }
    void setVehicleTargetSpeed(RetailScriptObject o, float speed) override { h.setVehicleTargetSpeed(o, speed); }
    RetailScriptObject vehiclePath(RetailScriptObject o) override { return h.vehiclePath(o); }
    std::int32_t vehicleWaypoint(RetailScriptObject o) override { return h.vehicleWaypoint(o); }
    void vehicleSetPath(RetailScriptObject o, RetailScriptObject p) override { h.vehicleSetPath(o, p); }
    void vehicleSetSpeed(RetailScriptObject o) override { h.vehicleSetSpeed(o); }
    std::int32_t pathSize(RetailScriptObject p) override { return h.pathSize(p); }
    std::int32_t checkpointRadius(RetailScriptObject c) override { return h.checkpointRadius(c); }
    std::uint32_t playerFlags() override { return h.playerFlags(); }
    void setPlayerPendingVehicle(RetailScriptObject o) override { h.setPlayerPendingVehicle(o); }
    std::int32_t playerCarState() override { return h.playerCarState(); }
    void setPlayerCarState(std::int32_t s) override { h.setPlayerCarState(s); }
    void playerStopDriving(std::int32_t s, bool instant) override { h.playerStopDriving(s, instant); }
    void playerFinishedStopDriving() override { h.playerFinishedStopDriving(); }
    void aiAddVehicle(RetailScriptObject o, std::int32_t s) override { h.aiAddVehicle(o, s); }
    void aiRemoveVehicle(RetailScriptObject o) override { h.aiRemoveVehicle(o); }
    void setSoundUnknown140(bool v) override { h.setSoundUnknown140(v); }
    void soundPlayEx(std::int32_t s, bool loop, float volume, std::int32_t fade, bool flag, float pitch) override {
        h.soundPlayEx(s, loop, volume, fade, flag, pitch);
    }
    void displayOnMinimap(RetailScriptObject o, bool visible, bool flag) override { h.displayOnMinimap(o, visible, flag); }
    bool pathWaypoint(RetailScriptObject, std::int32_t, RetailScriptVec3 &) override {
        throw std::logic_error("script host rig: Path::getWaypoint");
    }
    std::uint32_t vehicleFlags344(RetailScriptObject o) override { return car(o).aiFlags(); }
    void setVehicleFlags344(RetailScriptObject o, std::uint32_t flags) override { car(o).aiFlags() = flags; }
    void playerSetVehicle(RetailScriptObject o) override {
        rig.ScriptRigBase::player->setVehicleWord(rig.ScriptRigBase::player->objectWords().word(car(o)));
    }
    void playerTeleportTo(RetailScriptObject target) override {
        retailScriptTeleportPlayer(h, *rig.ScriptRigBase::player, target);
    }
    RetailDriveWellVehicle &driveWellVehicle(RetailScriptObject o) override {
        return rig.driveWellOf ? *rig.driveWellOf : driveWell.of(car(o));
    }
    void vehicleExplode(RetailScriptObject o) override { h.vehicleExplode(o); }
    void playerAddPhotoTarget(RetailScriptObject o) override { h.playerAddPhotoTarget(o); }
    RetailKeptScriptObject keepObject(RetailScriptObject o) override {
        const auto kept = RetailWorldScriptGame::levelObject(o, "IMissionCondition target").weak_from_this();
        return [kept] { return RetailWorldScriptGame::handle(kept.lock().get()); };
    }
};

inline ScriptHostRig::ScriptHostRig() {
    auto &who = *ScriptRigBase::player;
    log.player = &who;
    vehicles.playerObject = &who;
    vehicles.achievements = &achievementState;
    targets.graph = &graph;
    targets.highlights = &highlightTables;
    const int pool = pools.findOrCreatePool("highlight.bdae", 0, &highlightFactory);
    highlightTables.pools = {pool, pool};
    highlightTables.icons = {11, 22};
    highlightTables.loaded = true;
    playerHost.cinematic = [this] { return manager.state >= 1 && manager.state <= 6; };
    playerHost.seatOf = [this](RetailPlayerObjectWord word) -> std::shared_ptr<RetailCharacterVehicle> {
        return seats.at(ScriptRigBase::player->objectWords().object(word, "the +188 word"));
    };
    playerHost.stopVehicle = [this](RetailPlayerObjectWord word) {
        auto *car = dynamic_cast<RetailVehicle *>(ScriptRigBase::player->objectWords().object(word, "the +188 word"));
        log.add("stop his " + log.name(objectHandle(*car)));
        car->stop();
    };
    wantedLevelManager.bindHost(&wantedCallees);
    conditionList.bindSpyGauge(&spyGauge);
    manager.missionStateOf = [this] { return missionObject.getState(); };
    manager.updateMission = [this](std::int32_t elapsed) { missionObject.update(missionHost(), elapsed); };
    missionCallees.frame = [this] {
        RetailMissionConditionSlots::Frame frame;
        const auto at = ScriptRigBase::player->getPosition();
        frame.playerPosition = {at[0], at[1], at[2]};
        frame.findTarget = [this](std::string_view name) -> std::optional<RetailMissionTargetState> {
            const auto object = host.gameObjectByName(std::string(name), false);
            if (!object)
                return std::nullopt;
            RetailMissionTargetState state{};
            const auto p = host.position(object);
            state.position = {p.x, p.y, p.z};
            state.dead = host.isDead(object);
            return state;
        };
        return frame;
    };
    flowWorld = std::make_unique<FlowWorld>(*this, facade);
    k37 = std::make_unique<TapFlow>(*this, *flowWorld, log);
    facade.bindFlow(*k37);
}
inline ScriptHostRig::~ScriptHostRig() {
    conditionList.clear();
    // Vehicle(int) flags344 again: ~Vehicle's siren and highlight branches (other clusters') stay off.
    for (auto &object : lifetime.owned)
        if (auto *car = dynamic_cast<RetailVehicle *>(object.get()))
            car->aiFlags() = 8388608u;
    seatPlayer(nullptr);
    destroyObjects();
}

} // namespace script_rig
