// OG-147 production mission integration tests: the RetailMissionConditions per-slot adapter driven
// by the ported Mission::update/fail/clearConditions, the Script VM's condition registration with
// the Mission bound, the retail game-update clock, the ScriptManager::update mission statements,
// GSFailure's mission call, and (with --assets) the intro animation and Reward over the retail
// sprites production loads.
#include "retail_mission_production.h"
#include "retail_hud.h"
#include "retail_mission.h"
#include "retail_mission_lifecycle.h"
#include "retail_script_vm.h"
#include "retail_vehicle.h"
#include "filesystem.h"
#include "IFileStream.h"

#include <cmath>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// OG-166: RetailDriveWellSlot's Vehicle adapter compiles over the genuine RetailVehicle accessors.
template class RetailDriveWellVehicleOf<RetailVehicle>;

#include "retail_mission_drivewell_cases.h"

namespace {
void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

std::vector<uint8_t> word(int32_t value)
{
    const auto bits = static_cast<uint32_t>(value);
    return {static_cast<uint8_t>(bits >> 24), static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
            static_cast<uint8_t>(bits)};
}

// A Mission host whose condition calls are the adapter; every other callee records its name.
class SlotHost final : public RetailMissionHost {
public:
    explicit SlotHost(RetailMissionConditionSlots& slots) : slots(slots) {}
    std::vector<std::string> calls;
    std::vector<int32_t> deleted;

    void clearInCutscene() override { calls.push_back("clearInCutscene"); }
    void sampleAndSave() override { calls.push_back("sampleAndSave"); }
    void setText(int32_t, int32_t) override { calls.push_back("setText"); }
    void setTouchScreenInputs(bool) override { calls.push_back("setTouchScreenInputs"); }
    void loadIntroSprite(const std::string&) override { calls.push_back("loadIntroSprite"); }
    void setIntroAnimation(int32_t) override { calls.push_back("setIntroAnimation"); }
    void restartIntroAnimation() override { calls.push_back("restartIntroAnimation"); }
    int32_t introAnimation() override { return -1; }
    bool introAnimationOver() override { return true; }
    void updateIntroAnimation(int32_t) override { calls.push_back("updateIntroAnimation"); }
    void drawIntroAnimation() override { calls.push_back("drawIntroAnimation"); }
    void soundStop(int32_t) override { calls.push_back("soundStop"); }
    void playPriorityAudio(int32_t) override { calls.push_back("playPriorityAudio"); }
    void playSound(int32_t, bool) override { calls.push_back("playSound"); }
    bool hudVisible() override { return false; }
    void hideHud() override { calls.push_back("hideHud"); }
    void showHud() override { calls.push_back("showHud"); }
    void resetWantedLevel() override { calls.push_back("resetWantedLevel"); }
    bool screenPressed() override { return false; }
    bool blockingCommandsSkipped() override { return false; }
    bool inCinematic() override { return false; }
    void unloadAllSounds() override { calls.push_back("unloadAllSounds"); }
    void clearPhotoTargets() override { calls.push_back("clearPhotoTargets"); }
    void addCash(int32_t, int32_t) override { calls.push_back("addCash"); }
    void recordMissionCash(int32_t) override { calls.push_back("recordMissionCash"); }
    void recordMissionEnded() override { calls.push_back("recordMissionEnded"); }
    int32_t ambientSound() override { return 101; }
    bool evaluateCondition(int32_t index, int32_t elapsed) override { return slots.evaluate(index, elapsed); }
    int32_t conditionCause(int32_t index) override { return slots.cause(index); }
    void drawCondition(int32_t index) override { slots.draw(index); }
    void deleteCondition(int32_t index) override
    {
        deleted.push_back(index);
        slots.remove(index);
    }
    std::array<int32_t, 2> screenDimensions() override { return {480, 320}; }
    void drawRectangle(uint8_t, int32_t, int32_t) override { calls.push_back("drawRectangle"); }

private:
    RetailMissionConditionSlots& slots;
};

// OG-242: the one CHudManager +152 SpyGauge a site's condition list is bound to: the native
// RetailHudSpyGauge(140, 141, 143, 109, 177) over a sprite whose frame 140 has huds.bsprite's 171-wide
// first module (Gauge::Gauge reads only that width).
struct SiteSpyGauge final : RetailSpyGaugeHud {
    RetailSprite tables = [] {
        RetailSprite sprite;
        sprite.modules.push_back({0, 0, 0, 171, 16});
        sprite.parts.push_back({0, 0, 0, 0, 0});
        sprite.frames.resize(141);
        return sprite;
    }();
    RetailHudSpyGauge gauge{tables, 140, 141, 143, 109, 177};
    void showSpyGauge(bool show) override { show ? gauge.show() : gauge.hide(); }
    void useSpyBGInSpyGauge() override { gauge.useSpyBG(); }
    void useDriveBadBGInSpyGauge() override { gauge.useDriveBadBG(); }
    void useDriveWellBGInSpyGauge() override { gauge.useDriveWellBG(); }
    void setSpyGaugePercentage(float value) override
    {
        gauge.setPercentage(value);
        lastPercentage = value; // the test's record of the call (OG-264: the gauge keeps only fillRight)
    }
    const RetailHudSpyGauge& spyGaugeComponent() const override { return gauge; }
    std::optional<float> lastPercentage;
};

const std::vector<CityMissionDefinition> records{{3, 250, 0x4001, "c", 0, 0, "sprite7", 0x4002, 0}};

// Mission::update state 4 evaluates every slot through the adapter, which gives the same pass/fail,
// cause and presented timer as RetailMissionConditions::update over the same conditions; a failing
// slot fails the Mission (state 6) and Mission::clearConditions deletes the slots in order.
void testConditionSlots()
{
    RetailMissionConditions conditions, reference;
    // OG-264: ProtectCar's ctor and dtor reach the CHudManager spy gauge.
    SiteSpyGauge conditionsGauge, referenceGauge;
    conditions.bindSpyGauge(&conditionsGauge);
    reference.bindSpyGauge(&referenceGauge);
    RetailMissionConditionSlots slots(conditions);
    SlotHost host(slots);
    RetailMissionTextState textState;
    RetailMission mission(textState);
    mission.load(records);
    require(mission.start(host, 0, 0), "Mission::start rejected the test record");
    mission.update(host, 0); // state 1 with timers 0 -> 2
    mission.update(host, 0); // state 2 with timers 3000 -> 3000: wait
    for (int i = 0; i < 30 && mission.getState() == 2; ++i) mission.update(host, 100);
    for (int i = 0; i < 10 && mission.getState() == 3; ++i) mission.update(host, 100);
    require(mission.getState() == 4, "the test mission did not reach state 4");

    bool targetDead = false;
    const RetailMissionTargetLookup lookup = [&](std::string_view name) -> std::optional<RetailMissionTargetState> {
        if (name != "aCar_00") return std::nullopt;
        return RetailMissionTargetState{{100, 0, 0}, targetDead, targetDead};
    };
    for (auto* list : {&conditions, &reference}) {
        require(list->add(RetailBeQuick(1000)), "BeQuick not added");
        require(list->add(RetailProtectionTarget::vehicle, "aCar_00", 77), "ProtectCar not added");
    }
    require(mission.registerCondition() && mission.registerCondition(), "Mission did not register two conditions");
    slots.setFrame({false, {0, 0, 0}, lookup});

    for (int frame = 0; frame < 5; ++frame) {
        const auto expected = reference.update(100, false, {0, 0, 0}, lookup);
        mission.update(host, 100);
        slots.beginDraw();
        mission.draw(host);
        require(mission.getState() == 4 && !expected.failureCause, "a passing condition failed the Mission");
        require(slots.drawn().timerMs == expected.timerMs,
                "the adapter's presented BeQuick timer differs from RetailMissionConditions::update");
    }
    targetDead = true;
    const auto expected = reference.update(100, false, {0, 0, 0}, lookup);
    mission.update(host, 100);
    require(expected.failureCause == 77 && mission.getState() == 6 && mission.failureCause() == 77 &&
                mission.failureCount() == 1,
            "the failing slot did not fail the Mission with its cause");
    require(host.deleted == std::vector<int32_t>{0, 1} && conditions.size() == 0 &&
                mission.fields().conditionCount == 0,
            "Mission::fail did not delete the condition slots in order");

    // Out-of-order deletes and unregistered slots are refused.
    conditions.add(RetailBeQuick(10));
    conditions.add(RetailBeQuick(20));
    bool threw = false;
    try {
        slots.remove(1);
    } catch (const std::logic_error&) {
        threw = true;
    }
    require(threw, "an out-of-order delete was accepted");
    threw = false;
    try {
        slots.evaluate(2, 0);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    require(threw, "an unregistered slot was evaluated");
    std::cout << "retail_mission_production: Mission::update evaluates RetailMissionConditions per slot\n";
}

// ScriptManager::missionRegisterCondition/missionClearConditions with the Mission bound fill the
// next Mission slot and the list together (a ninth condition is dropped from both), and clearing
// runs Mission::clearConditions, whose deletes empty the list.
void testScriptConditions()
{
    RetailMissionConditions conditions;
    RetailMissionConditionSlots slots(conditions);
    SlotHost host(slots);
    RetailMissionTextState textState;
    RetailMission mission(textState);
    mission.load(records);
    std::vector<CityScriptCommand> commands;
    for (int i = 0; i < 9; ++i) commands.push_back({73, word(1000 + i)});
    std::vector<CityScriptCommand> withClear = commands; // the Mission is full: all nine are dropped
    withClear.push_back({68, {}});
    RetailMissionHooks hooks;
    hooks.mission = &mission;
    hooks.missionHost = &host;
    hooks.conditions = &conditions;
    hooks.menuDepth = [] { return 0; };
    RetailTravelHooks travel;
    travel.missionText = &textState;
    const auto ignore = [](const CityScriptCommand&, int32_t) -> bool { throw std::logic_error("dispatch"); };

    RetailScriptExecution registering({commands});
    registering.reset(0, false, 0u);
    registering.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, {}, &hooks);
    require(mission.fields().conditionCount == 8 && conditions.size() == 8,
            "the ninth registration was not dropped from both the Mission and the list");

    host.deleted.clear();
    RetailScriptExecution clearing({withClear});
    clearing.reset(0, false, 0u);
    clearing.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, {}, &hooks);
    require(host.deleted == std::vector<int32_t>{0, 1, 2, 3, 4, 5, 6, 7} && conditions.size() == 0 &&
                mission.fields().conditionCount == 0,
            "MissionClearConditions did not run Mission::clearConditions over the slots");
    std::cout << "retail_mission_production: the Script VM registers and clears conditions through Mission\n";
}

// OG-149: retailMissionRegisterCondition/retailMissionClearConditions are production's one path to
// the Mission's conditions. A registration fills the next Mission slot and the list together (a
// ninth is dropped from both); a list changed behind the Mission's back is refused; the clear runs
// Mission::clearConditions, whose in-order deletes empty the list.
void testConditionOwnership()
{
    RetailMissionConditions conditions;
    RetailMissionConditionSlots slots(conditions);
    SlotHost host(slots);
    RetailMissionTextState textState;
    RetailMission mission(textState);
    mission.load(records);
    for (int i = 0; i < 8; ++i)
        require(retailMissionRegisterCondition(mission, conditions, RetailBeQuick(1000 + i), {}, i),
                "a registration below the cap was refused");
    require(!retailMissionRegisterCondition(mission, conditions, {73, word(5000)}),
            "the ninth registration took a Mission slot");
    require(mission.registeredConditions() == 8 && conditions.size() == 8,
            "the Mission count and the list differ after the cap");
    retailMissionClearConditions(mission, host, conditions);
    require(host.deleted == std::vector<int32_t>{0, 1, 2, 3, 4, 5, 6, 7} && conditions.size() == 0 &&
                mission.registeredConditions() == 0,
            "the clear did not run Mission::clearConditions over every slot");

    bool threw = false;
    try {
        retailMissionRegisterCondition(mission, conditions, {70, {}});
    } catch (const RetailMissionError&) {
        threw = true;
    } catch (const std::exception&) {
        threw = true; // the ProtectCar payload decode refuses the empty payload
    }
    require(threw && mission.registeredConditions() <= 1, "an undecodable registration was accepted");
    // A list entry the Mission never registered.
    RetailMissionConditions orphaned;
    RetailMissionConditionSlots orphanSlots(orphaned);
    SlotHost orphanHost(orphanSlots);
    RetailMission fresh(textState);
    orphaned.add(RetailBeQuick(10));
    threw = false;
    try {
        retailMissionClearConditions(fresh, orphanHost, orphaned);
    } catch (const RetailMissionError&) {
        threw = true;
    }
    require(threw, "a condition outside Mission +0xc4 was accepted");
    threw = false;
    try {
        retailMissionRegisterCondition(fresh, orphaned, RetailBeQuick(20), {}, -1);
    } catch (const RetailMissionError&) {
        threw = true;
    }
    require(threw && fresh.registeredConditions() == 0, "a registration over a stray condition was accepted");
    std::cout << "retail_mission_production: conditions enter and leave only through the Mission\n";
}

// The retail game update: elapsed values are whole milliseconds whose sum is the time consumed.
void testClock()
{
    RetailMissionClock clock(30);
    int64_t sum = 0;
    size_t updates = 0;
    for (int frame = 0; frame < 12; ++frame) {
        for (const auto elapsed : clock.advance(250)) {
            require(elapsed == 33 || elapsed == 34, "an update's elapsed is not 33 or 34 ms");
            sum += elapsed;
            ++updates;
        }
    }
    const double consumed = updates * (1000.0 / 30);
    require(std::abs(consumed + clock.pendingMs() - 3000) < 1e-6, "the clock lost time");
    require(sum == static_cast<int64_t>(std::floor(consumed + 1e-9)), "the elapsed values do not sum to the time");
    require(clock.advance(0).empty() && clock.advance(-5).empty(), "a non-positive delta produced an update");
    std::cout << "retail_mission_production: " << updates << " game updates in 3000 ms, " << sum << " ms\n";
}

class ManagerWorld final : public RetailMissionManagerHost {
public:
    explicit ManagerWorld(RetailMission& mission, RetailMissionHost& host) : mission(mission), host(host) {}
    uint32_t flags = 0;
    bool busted = false;
    int32_t intro = -1;
    bool introOver = false;
    std::vector<std::string> calls;
    uint32_t playerFlags() override { return flags; }
    bool playerUnknown424() override { return busted; }
    void enterFailure() override
    {
        calls.push_back("enterFailure");
        mission.idle(host);
    }
    void rewindRunningScripts() override { calls.push_back("rewind"); }
    int32_t introAnimation() override { return intro; }
    bool introAnimationOver() override { return introOver; }
    void updateIntroAnimation(int32_t) override { calls.push_back("intro"); }
    bool updateRevive(int32_t) override
    {
        calls.push_back("revive");
        return false;
    }

private:
    RetailMission& mission;
    RetailMissionHost& host;
};

// ScriptManager::update 0x33f511's failure detection (flags240 0x4000 without 0x2000 -> 5, Mission
// state 6 -> 1, +424 -> 2), the rewind on the next update, Mission::update only without a failure,
// and the intro animation and Revive updates; GSFailure::ctor's idle-or-fail.
void testManager()
{
    RetailMissionConditions conditions;
    RetailMissionConditionSlots slots(conditions);
    SlotHost host(slots);
    RetailMissionTextState textState;
    RetailMission mission(textState);
    mission.load(records);
    ManagerWorld world(mission, host);
    RetailMissionManager manager;

    world.flags = 0x4000;
    manager.update(mission, host, world, 33);
    require(manager.failure() == 5 && world.calls == std::vector<std::string>{"enterFailure", "revive"},
            "a dead player did not enter the failure without Mission::update");
    world.flags = 0;
    world.calls.clear();
    manager.update(mission, host, world, 33);
    require(manager.failure() == 0 && world.calls == std::vector<std::string>{"rewind", "revive"},
            "the next update did not rewind the scripts");

    world.flags = 0x6000; // 0x2000 exempts the dead flag
    world.calls.clear();
    manager.update(mission, host, world, 33);
    require(manager.failure() == 0, "flags240 0x2000 did not exempt the dead flag");

    world.flags = 0;
    mission.start(host, 0, 0);
    mission.setFields([&] {
        auto f = mission.fields();
        f.state = 6;
        return f;
    }());
    world.calls.clear();
    manager.update(mission, host, world, 33);
    require(manager.failure() == 1 && mission.getState() == 0, "Mission state 6 did not enter the failure");
    manager.update(mission, host, world, 33);
    world.busted = true;
    world.calls.clear();
    manager.update(mission, host, world, 33);
    require(manager.failure() == 2, "a busted player did not enter the failure");
    world.busted = false;
    manager.update(mission, host, world, 33);

    world.intro = 4;
    world.calls.clear();
    manager.update(mission, host, world, 33);
    require(world.calls == std::vector<std::string>{"intro", "revive"}, "the intro animation was not updated");
    world.introOver = true;
    world.calls.clear();
    manager.update(mission, host, world, 33);
    require(world.calls == std::vector<std::string>{"revive"}, "a finished intro animation was updated");

    manager.pause();
    world.calls.clear();
    manager.update(mission, host, world, 33);
    require(world.calls.empty(), "a paused ScriptManager updated");
    manager.resume();

    mission.setFields([&] {
        auto f = mission.fields();
        f.state = 5;
        f.currentMissionId = 0;
        return f;
    }());
    retailFailureEnterMission(mission, host);
    require(mission.getState() == 0, "GSFailure::ctor did not idle a completed mission");
    mission.start(host, 0, 0);
    mission.setFields([&] {
        auto f = mission.fields();
        f.state = 4;
        return f;
    }());
    const auto failures = mission.failureCount();
    retailFailureEnterMission(mission, host);
    require(mission.getState() == 6 && mission.failureCount() == failures + 1,
            "GSFailure::ctor did not fail a running mission");
    std::cout << "retail_mission_production: ScriptManager::update mission statements and GSFailure::ctor\n";
}

RetailSprite readSprite(ResourceFileSystem& files, const std::string& name)
{
    const std::unique_ptr<IFileStream> stream(files.openResource(name.c_str()));
    require(stream != nullptr, "missing retail sprite " + name);
    return readRetailSprite(*stream);
}

class RewardOver final : public RetailRewardHost {
public:
    RewardOver(const RetailSprite& sprite, RetailAnimObject& animation) : sprite(sprite), animation(animation) {}
    bool cinematic = false, cashShown = false;
    int32_t cash = 0;
    bool inCinematic() override { return cinematic; }
    void setAnimation(int32_t id) override { animation.setAnim(id); }
    void updateAnimation(int32_t) override { animation.update(sprite); }
    bool animationOver() override { return animation.isAnimOver(sprite); }
    void setCash(int32_t amount) override { cash = amount; }
    void showCash() override { cashShown = true; }
    void hideCash() override { cashShown = false; }

private:
    const RetailSprite& sprite;
    RetailAnimObject& animation;
};

// ---- OG-166: Script opcode 72 DriveWell in the Mission condition slots ----

using Token = std::vector<int64_t>;
using Tokens = std::vector<Token>;

int64_t floatBits(float value)
{
    int32_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}
float bitsFloat(int64_t value)
{
    const auto bits = static_cast<int32_t>(value);
    float result = 0;
    std::memcpy(&result, &bits, sizeof result);
    return result;
}
std::string show(const Tokens& tokens)
{
    std::string out;
    for (const auto& token : tokens) {
        out += "[";
        for (size_t i = 0; i < token.size(); ++i) out += (i ? "," : "") + std::to_string(token[i]);
        out += "]";
    }
    return out;
}

// The Vehicle the oracle's vehicle double models (id 200): getHealth (vt+0x50) and GetSpeed (vt+0x58)
// are calls (tokens 50/51); +511, +506..509 and +648 are field reads.
class DriveWellCar final : public RetailDriveWellVehicle {
public:
    explicit DriveWellCar(Tokens& stream) : tokens(stream) {}
    int32_t healthValue = 0;
    uint8_t flags = 0;
    float speed = 0, skidAmount = 0;
    std::array<bool, 4> contacts{};
    int32_t health() override
    {
        tokens.push_back({50, 200});
        return healthValue;
    }
    uint8_t flags511() override { return flags; }
    void setFlags511(uint8_t value) override { flags = value; }
    float speedKmh() override
    {
        tokens.push_back({51, 200});
        return speed;
    }
    std::array<bool, 4> wheelContacts() override { return contacts; }
    float skid() override { return skidAmount; }

private:
    Tokens& tokens;
};

// The Mission host of the oracle (codes 17, 21, 22, 31, 35); the condition calls are the slots.
class DriveWellMissionHost final : public RetailMissionHost {
public:
    DriveWellMissionHost(RetailMissionConditionSlots& slots, Tokens& stream) : slots(slots), tokens(stream) {}
    void clearInCutscene() override { tokens.push_back({35}); }
    void sampleAndSave() override {}
    void setText(int32_t, int32_t) override {}
    void setTouchScreenInputs(bool) override {}
    void loadIntroSprite(const std::string&) override {}
    void setIntroAnimation(int32_t) override {}
    void restartIntroAnimation() override {}
    int32_t introAnimation() override { return -1; }
    bool introAnimationOver() override { return true; }
    void updateIntroAnimation(int32_t) override {}
    void drawIntroAnimation() override {}
    void soundStop(int32_t) override {}
    void playPriorityAudio(int32_t) override {}
    void playSound(int32_t, bool) override {}
    bool hudVisible() override { return false; }
    void hideHud() override {}
    void showHud() override {}
    void resetWantedLevel() override { tokens.push_back({17}); }
    bool screenPressed() override { return false; }
    bool blockingCommandsSkipped() override { return false; }
    bool inCinematic() override { return false; }
    void unloadAllSounds() override { tokens.push_back({21}); }
    void clearPhotoTargets() override { tokens.push_back({22}); }
    void addCash(int32_t, int32_t) override { throw std::logic_error("addCash"); }
    void recordMissionCash(int32_t) override { throw std::logic_error("recordMissionCash"); }
    void recordMissionEnded() override { throw std::logic_error("recordMissionEnded"); }
    int32_t ambientSound() override { return 101; }
    bool evaluateCondition(int32_t index, int32_t elapsed) override { return slots.evaluate(index, elapsed); }
    int32_t conditionCause(int32_t index) override { return slots.cause(index); }
    void drawCondition(int32_t index) override { slots.draw(index); }
    void deleteCondition(int32_t index) override { slots.remove(index); }
    std::array<int32_t, 2> screenDimensions() override
    {
        tokens.push_back({31});
        return {480, 320};
    }
    void drawRectangle(uint8_t, int32_t, int32_t) override {}

private:
    RetailMissionConditionSlots& slots;
    Tokens& tokens;
};

// One production Script VM site with the Mission bound: RetailMissionHooks::mission/missionHost/
// conditions/wanted and RetailTravelHooks::occupiedVehicle/driveWellVehicle.
struct DriveWellSite {
    static constexpr const char* carName = "aCar_DriveWell";
    Tokens tokens;
    DriveWellCar car{tokens};
    RetailWantedState wanted;
    SiteSpyGauge spyGauge;
    RetailMissionConditions conditions;
    RetailMissionConditionSlots slots{conditions};
    DriveWellMissionHost host{slots, tokens};
    RetailMissionTextState textState;
    RetailMission mission{textState};
    RetailMissionHooks hooks;
    RetailTravelHooks travel;
    bool driveWellVehicleBound = true;

    DriveWellSite()
    {
        mission.load(records);
        require(mission.start(host, 0, 0), "Mission::start rejected the test record");
        for (int i = 0; i < 200 && mission.getState() != 4; ++i) mission.update(host, 100);
        require(mission.getState() == 4, "the DriveWell mission did not reach state 4");
        tokens.clear();
        conditions.bindSpyGauge(&spyGauge);
        hooks.mission = &mission;
        hooks.missionHost = &host;
        hooks.conditions = &conditions;
        hooks.wanted = &wanted;
        hooks.menuDepth = [] { return 0; };
        hooks.driveWellLog = [this](int32_t kind, double value) {
            tokens.push_back({52, kind, floatBits(static_cast<float>(value))});
        };
        travel.missionText = &textState;
        travel.occupiedVehicle = [] { return std::string_view(carName); };
        travel.driveWellVehicle = [this](std::string_view name) -> RetailDriveWellVehicle* {
            return driveWellVehicleBound && name == carName ? &car : nullptr;
        };
        slots.setFrame({false, {0, 0, 0}, [](std::string_view) { return std::optional<RetailMissionTargetState>{}; }});
    }
    void run(const CityScriptCommand& command)
    {
        const auto ignore = [](const CityScriptCommand&, int32_t) -> bool { throw std::logic_error("dispatch"); };
        RetailScriptExecution script(CityScriptProgram{{command}});
        script.reset(0, false, 0u);
        script.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, {}, &hooks);
    }
};

// The original's spy gauge (one CHudManager) after the HUD tokens of a step.
struct OriginalGauge {
    bool shown = false, driveWellBackground = false;
    std::optional<int64_t> percentageBits;
    void apply(const Token& token)
    {
        if (token[0] == 53) shown = token.at(1) != 0;
        if (token[0] == 54) driveWellBackground = true;
        if (token[0] == 55) driveWellBackground = false;
        if (token[0] == 56) percentageBits = token.at(1);
    }
};

// The og166_oracle.py scenarios replayed on production: opcode 72 through RetailScriptExecution with
// the Mission bound, Mission::update/draw over RetailMissionConditionSlots, and MissionClearConditions
// (opcode 68). Each step's call stream (vehicle, printf, Mission callees), the spy gauge, Mission
// state/count/cause/failures, the first DriveWell object's fields and Vehicle +511 match the original.
void testDriveWellMission()
{
    size_t steps = 0, tokenCount = 0;
    for (const auto& c : driveWellMissionCases()) {
        DriveWellSite site;
        site.wanted.manager().level = static_cast<int32_t>(c.config.at(0)); // WantedLevelManager +8
        std::optional<RetailDriveWellSlot> first; // Mission +0xc4[0]; copies share the object
        OriginalGauge gauge;
        size_t o = 0, e = 0, f = 0;
        const int64_t width = c.fields.at(f++);
        while (o < c.ops.size()) {
            const int64_t length = c.ops[o++];
            const std::vector<int64_t> op(c.ops.begin() + static_cast<ptrdiff_t>(o),
                                          c.ops.begin() + static_cast<ptrdiff_t>(o + static_cast<size_t>(length)));
            o += static_cast<size_t>(length);
            site.tokens.clear();
            bool drew = false;
            switch (op[0]) {
            case 3:
                site.car.healthValue = static_cast<int32_t>(op[1]);
                site.car.flags = static_cast<uint8_t>(op[2]);
                site.car.speed = bitsFloat(op[3]);
                for (int i = 0; i < 4; ++i) site.car.contacts[i] = ((op[4] >> i) & 1) != 0;
                site.car.skidAmount = bitsFloat(op[5]);
                break;
            case 4: site.wanted.manager().level = static_cast<int32_t>(op[1]); break;
            case 10:
                site.run({72, {}});
                if (!first && site.conditions.size()) first = *site.conditions.driveWell(0);
                break;
            case 11: site.mission.update(site.host, static_cast<int32_t>(op[1])); break;
            case 12:
                site.slots.beginDraw();
                site.mission.draw(site.host);
                drew = true;
                break;
            case 13: site.run({68, {}}); break;
            default: throw std::runtime_error("unknown DriveWell mission op");
            }
            const std::string where = std::string(c.name) + " step " + std::to_string(steps);
            Tokens expected, calls;
            const int64_t count = c.events.at(e++);
            for (int64_t i = 0; i < count; ++i) {
                const int64_t size = c.events.at(e++);
                Token token(c.events.begin() + static_cast<ptrdiff_t>(e),
                            c.events.begin() + static_cast<ptrdiff_t>(e + static_cast<size_t>(size)));
                e += static_cast<size_t>(size);
                if (token[0] >= 53 && token[0] <= 56) gauge.apply(token);
                else calls.push_back(token);
                expected.push_back(std::move(token));
            }
            tokenCount += expected.size();
            require(site.tokens == calls, where + " calls\n  native   " + show(site.tokens) + "\n  original " + show(calls));
            // The spy gauge: every live DriveWell slot (and the first object, also after its delete) shows
            // what the original's one CHudManager shows.
            std::vector<const RetailDriveWellSlot*> shown;
            for (size_t i = 0; i < site.conditions.size(); ++i) shown.push_back(site.conditions.driveWell(i));
            if (first) shown.push_back(&*first);
            for (const auto* slot : shown) {
                require(slot != nullptr, where + " a slot is not a DriveWell");
                const auto& hud = slot->hud();
                require(hud.shown == gauge.shown && hud.driveWellBackground == gauge.driveWellBackground &&
                            hud.fillRight == site.spyGauge.gauge.fillRight,
                        where + " spy gauge differs from the original CHudManager");
            }
            // The last Gauge::setPercentage argument the one gauge received is the original's.
            const auto& last = site.spyGauge.lastPercentage;
            require((last ? std::optional<int64_t>(floatBits(*last)) : std::nullopt) == gauge.percentageBits,
                    where + " Gauge::setPercentage argument differs from the original CHudManager");
            // OG-264: Mission::draw presents no gauge value; the HUD draws its gauge while it is shown.
            if (drew)
                require(site.spyGauge.gauge.isVisible() == gauge.shown,
                        where + " the drawn spy gauge's visibility differs from the original");
            std::vector<int64_t> actual{site.mission.getState(), site.mission.registeredConditions(),
                                        site.mission.failureCause(), site.mission.failureCount()};
            require(static_cast<size_t>(site.mission.registeredConditions()) == site.conditions.size(),
                    where + " Mission count and list differ");
            if (first) {
                const auto d = first->fields();
                actual.insert(actual.end(), {d.vehicleHealth, d.wantedLevel, floatBits(d.remainingScore),
                                             floatBits(d.speedPenalty), floatBits(d.jumpPenalty),
                                             floatBits(d.driftPenalty), floatBits(d.wantedOvertimePenalty)});
            } else {
                actual.insert(actual.end(), 7, 0);
            }
            actual.push_back(site.car.flags);
            const std::vector<int64_t> want(c.fields.begin() + static_cast<ptrdiff_t>(f),
                                            c.fields.begin() + static_cast<ptrdiff_t>(f + static_cast<size_t>(width)));
            f += static_cast<size_t>(width);
            require(actual == want, where + " fields\n  native   " + show({actual}) + "\n  original " + show({want}));
            ++steps;
        }
        require(e == c.events.size() && f == c.fields.size(), std::string(c.name) + " fixture tail");
    }
    std::cout << "retail_mission_production: " << driveWellMissionCases().size() << " opcode-72 DriveWell Mission cases, "
              << steps << " steps, " << tokenCount << " original tokens matched\n";
}

// Opcode 72 needs the genuine Vehicle and the wanted owner: without them it is explicitly unbound,
// never a fabricated condition, and neither the Mission nor the list takes a slot.
void testDriveWellUnbound()
{
    for (int variant = 0; variant < 3; ++variant) {
        DriveWellSite site;
        if (variant == 0) site.travel.driveWellVehicle = {};
        if (variant == 1) site.driveWellVehicleBound = false;
        if (variant == 2) site.hooks.wanted = nullptr;
        bool threw = false;
        try {
            site.run({72, {}});
        } catch (const RetailScriptError& error) {
            threw = std::string(error.what()).find("unbound host: ") == 0;
        }
        require(threw && site.mission.registeredConditions() == 0 && site.conditions.size() == 0,
                "opcode 72 without its production owner was not reported unbound (variant " + std::to_string(variant) + ")");
    }
    // On foot (PlayerTest::getVehicle null) opcode 72 constructs nothing.
    DriveWellSite site;
    site.travel.occupiedVehicle = [] { return std::string_view{}; };
    site.run({72, {}});
    require(site.tokens.empty() && site.conditions.size() == 0 && site.mission.registeredConditions() == 0,
            "opcode 72 on foot registered a condition");
    // Without a Mission (no lifecycle) the condition list still takes the object (the pre-OG-147 path).
    DriveWellSite listOnly;
    listOnly.hooks.mission = nullptr;
    listOnly.hooks.missionHost = nullptr;
    listOnly.car.healthValue = 100;
    listOnly.run({72, {}});
    require(listOnly.conditions.size() == 1 && listOnly.conditions.driveWell(0) &&
                listOnly.conditions.driveWell(0)->hud().shown && listOnly.conditions.cause(0) == -1,
            "opcode 72 without a Mission did not reach the condition list");
    listOnly.conditions.clear();
    std::cout << "retail_mission_production: opcode 72 without a RetailVehicle or wanted owner is unbound\n";
}

// OG-175: Script opcode 86 DriveBad 0x0033a3a8 through the production RetailMissionScriptHost. Its Vehicle reads
// (Vehicle::getHealth 0x00307b69, +511, +506..509, +648) reach the RetailDriveWellVehicle that
// RetailTravelHooks::driveWellVehicle adapts (production: the CityPlayback car's RetailVehicle). A set +511 bit 2
// (Vehicle::collision 0x00313820, a type-5/8 contact) costs 20 points and +511 is stored back without that bit
// (ldrb 0x0033c31c, bics / strb 0x0033c322..0x0033c324); the other bits are kept. The first execution both arms the
// action (the source is the player's vehicle) and scores it, so the gauge shows (1000 - 20) / 1000 after a pedestrian.
void testDriveBadVehicle()
{
    size_t runs = 0;
    for (const uint8_t flags : {uint8_t(0), uint8_t(1), uint8_t(2), uint8_t(3), uint8_t(6)}) {
        auto site = std::make_unique<DriveWellSite>();
        site->car.healthValue = 100;
        site->car.flags = flags;
        site->car.contacts = {true, true, true, true};
        site->hooks.objectMotion = [](std::string_view) { return RetailScriptObjectMotion{3, 0, 0.0f, false}; };
        site->run({86, {}});
        const bool pedestrian = (flags & 2) != 0;
        require(site->car.flags == static_cast<uint8_t>(flags & ~2),
                "opcode 86 did not store Vehicle +511 without bit 2 (flags " + std::to_string(flags) + ")");
        const float expected = (pedestrian ? 980.0f : 1000.0f) / 1000.0f;
        require(site->spyGauge.lastPercentage && *site->spyGauge.lastPercentage == expected,
                "opcode 86 DriveBad points after Vehicle +511 (flags " + std::to_string(flags) + ")");
        // OG-175 review: getHealth (vt+0x50) at arming and scoring, then GetSpeed (vt+0x58 = Vehicle::GetSpeed
        // 0x00307ba5, 0x0033c346) after the +511 test, never the objectMotion stand-in.
        require(site->tokens == Tokens{{50, 200}, {50, 200}, {51, 200}},
                "opcode 86 reads Vehicle::getHealth at arming and scoring, then Vehicle::GetSpeed");
        ++runs;
    }
    // OG-175 review: the other Vehicle reads reach the adapter. With elapsed 16: GetSpeed above 75 km/h costs
    // 16 * 25 / 1000 (0x0033c34a..), no wheel on the ground (+506..509 all 0) and a positive skid (+648) cost
    // 16 * 50 / 1000 each.
    struct Reads { float speed; std::array<bool, 4> contacts; float skid; float points; };
    for (const Reads& r : {Reads{76.0f, {true, true, true, true}, 0.0f, 1000.0f - 400 / 1000.0f},
                           Reads{75.0f, {true, true, true, true}, 0.0f, 1000.0f},
                           Reads{0.0f, {false, false, false, false}, 0.0f, 1000.0f - 800 / 1000.0f},
                           Reads{0.0f, {false, false, false, true}, 0.0f, 1000.0f},
                           Reads{0.0f, {true, true, true, true}, 0.5f, 1000.0f - 800 / 1000.0f}}) {
        auto site = std::make_unique<DriveWellSite>();
        site->car.healthValue = 100;
        site->car.speed = r.speed;
        site->car.contacts = r.contacts;
        site->car.skidAmount = r.skid;
        site->hooks.objectMotion = [](std::string_view) -> RetailScriptObjectMotion {
            throw std::logic_error("opcode 86 read the player car's speed through objectMotion");
        };
        site->run({86, {}});
        require(site->spyGauge.lastPercentage && *site->spyGauge.lastPercentage == r.points / 1000.0f,
                "opcode 86 DriveBad points after the Vehicle speed / wheel contact / skid reads");
        ++runs;
    }
    // Without the production owner the Vehicle reads are unbound, never a fabricated value.
    for (int variant = 0; variant < 2; ++variant) {
        auto site = std::make_unique<DriveWellSite>();
        site->hooks.objectMotion = [](std::string_view) { return RetailScriptObjectMotion{3, 0, 0.0f, false}; };
        if (variant == 0) site->travel.driveWellVehicle = {};
        if (variant == 1) site->driveWellVehicleBound = false;
        std::string message;
        try {
            site->run({86, {}});
        } catch (const RetailScriptError& error) {
            message = error.what();
        }
        const std::string want = variant == 0
            ? "unbound host: Vehicle::getHealth 0x00307b69 (RetailTravelHooks::driveWellVehicle)"
            : std::string("unbound host: Vehicle::getHealth 0x00307b69: ") + DriveWellSite::carName + " is not a RetailVehicle";
        require(message.rfind(want, 0) == 0, "opcode 86 without its RetailVehicle: " + message);
    }
    std::cout << "retail_mission_production: opcode 86 DriveBad reads and stores Vehicle +511 through the RetailVehicle "
                 "adapter (" << runs << " cases; GetSpeed, +506..509 and +648 too; unbound without it)\n";
}

// With the retail assets: the three opcode-72 commands of the retail scripts decode and each one
// registers a DriveWell slot through the Mission.
void testDriveWellAssets(const std::string& path)
{
    ResourceFileSystem files(path.c_str());
    const auto program = loadCityScriptProgram(files);
    RetailScriptDecodeReport report;
    const auto scripts = decodeRetailScriptProgram(program, &report);
    require(report.opcodeCounts.count(72) && report.opcodeCounts.at(72) == 3, "the retail scripts do not hold 3 opcode-72 commands");
    size_t registered = 0;
    std::string where;
    for (size_t s = 0; s < scripts.size(); ++s) {
        for (const auto& command : scripts[s]) {
            if (command.opcode != 72) continue;
            const auto& raw = program.at(s).at(command.sourceIndex);
            require(raw.opcode == 72, "decoded opcode 72 is not its record");
            DriveWellSite site;
            site.car.healthValue = 100;
            site.run(raw);
            const auto* slot = site.conditions.size() == 1 ? site.conditions.driveWell(0) : nullptr;
            require(slot && site.mission.registeredConditions() == 1 && slot->hud().shown &&
                        slot->hud().driveWellBackground && slot->fields().vehicleHealth == 100 &&
                        site.slots.cause(0) == -1 && site.tokens == Tokens{{50, 200}},
                    "retail opcode-72 command of script " + std::to_string(s) + " did not register a DriveWell slot");
            require(site.slots.evaluate(0, 16), "a fresh DriveWell slot failed");
            where += " " + std::to_string(s) + "/" + std::to_string(command.sourceIndex);
            ++registered;
        }
    }
    require(registered == 3, "registered " + std::to_string(registered) + " retail opcode-72 commands");
    std::cout << "retail_mission_production: retail opcode-72 commands (script/record)" << where
              << " register MissionConditionDriveWell through Mission\n";
    // OG-472: opcode 86 DriveBad (0x33a3a8) reads the Vehicle of vehicle(player) too; neither opcode has a vehicle
    // operand (72: PlayerTest::getVehicle 0x33a776; the VM's case 72 / driveBadly), so the only car a script makes
    // them read is the one the player drives.
    std::string badly;
    for (size_t s = 0; s < scripts.size(); ++s)
        for (const auto& command : scripts[s])
            if (command.opcode == 86) badly += " " + std::to_string(s) + "/" + std::to_string(command.sourceIndex);
    std::cout << "retail_mission_production: retail opcode-86 commands (script/record)" << (badly.empty() ? " none" : badly)
              << "\n";
    // OG-475: what each opcode-72 script does to a car while its condition can hold the player's: the object commands
    // that disable, release, destroy or stop an object (Disable 22 0x33b250, Release 23 0x33b322, DestroyCar 106
    // 0x339f54, StopObject 99 0x33a280; Enable 21 0x33b490 for the re-Enable deviation) from the opcode-72 command to
    // the script's next MissionClearConditions (68 0x33a864), MissionOver (67) or end. OG-475 review: the one command
    // on the held car is script 2's 206 Release(aLimo_00) (+4 |= 0x400, in checkForDespawn's 0x490 mask), so the
    // original may despawn (Vehicle::disable, repair) the limo the condition holds; script 45 has none (VEHICLE.md
    // "OG-475").
    for (size_t s = 0; s < scripts.size(); ++s)
        for (size_t i = 0; i < scripts[s].size(); ++i) {
            if (scripts[s][i].opcode != 72) continue;
            std::string seen;
            size_t j = i + 1;
            for (; j < scripts[s].size(); ++j) {
                const auto& c = scripts[s][j];
                if (c.opcode == 68 || c.opcode == 67) break;
                if (c.opcode == 21 || c.opcode == 22 || c.opcode == 23 || c.opcode == 99 || c.opcode == 106)
                    seen += " " + std::to_string(c.sourceIndex) + ":" + std::to_string(c.opcode) + "(" + c.text(1) + ")";
            }
            const std::string end = j < scripts[s].size()
                ? std::to_string(scripts[s][j].sourceIndex) + ":" + std::to_string(scripts[s][j].opcode) : "end";
            std::cout << "retail_mission_production: OG-475 script " << s << " opcode 72 at " << scripts[s][i].sourceIndex
                      << " until " << end << ":" << (seen.empty() ? " no object command" : seen) << "\n";
        }
}

// With the retail assets: every Missions.gmap intro animation runs through RetailMissionIntro over
// the sprite production loads (AFrames stay inside the animation and it ends), and CHudManager's
// Reward(huds.bsprite, 13) plays MISSION_END, shows the cash and counts 3000 ms down.
void testAssets(const std::string& path)
{
    ResourceFileSystem files(path.c_str());
    const auto missions = loadCityMissions(files);
    RetailMissionIntro intro;
    size_t checked = 0;
    for (const auto& record : missions) {
        if (record.field0 < 0 || record.sprite.empty()) continue;
        if (!intro.sprites.count(record.sprite)) intro.sprites.emplace(record.sprite, readSprite(files, record.sprite));
        const auto& sprite = intro.sprites.at(record.sprite);
        if (static_cast<size_t>(record.field0) >= sprite.animations.size()) continue;
        intro.load(record.sprite);
        require(intro.current() == -1 && !intro.drawnFrame(), "loadIntroSprite did not Reset the animation");
        intro.setAnim(record.field0);
        intro.restart();
        const auto count = sprite.animations[static_cast<size_t>(record.field0)].count;
        int updates = 0;
        while (!intro.over() && updates < 10000) {
            const auto frame = intro.drawnFrame();
            require(frame && *frame >= 0 && static_cast<uint32_t>(*frame) < count, "intro AFrame outside its animation");
            intro.update();
            ++updates;
        }
        require(updates < 10000, "an intro animation never ends");
        ++checked;
    }
    require(checked > 0, "no Missions.gmap intro animation was checked");

    const auto hud = readSprite(files, "huds.bsprite");
    require(hud.animations.at(13).name == "MISSION_END", "huds.bsprite animation 13 is not MISSION_END");
    RetailAnimObject animation;
    RewardOver host(hud, animation);
    RetailReward reward(13);
    reward.setMessage(host, 250, 3000);
    require(reward.active && host.cash == 250 && animation.animation == 13, "Reward::setMessage did not start MISSION_END");
    int updates = 0;
    while (!host.cashShown && updates < 1000) {
        reward.update(host, 1000.0 / 30);
        ++updates;
    }
    require(host.cashShown && reward.countingDown, "MISSION_END did not end and show the cash");
    int countdown = 0;
    while (reward.active && countdown < 1000) {
        reward.update(host, 1000.0 / 30);
        ++countdown;
    }
    // timer = (int)((double)timer - elapsed) truncates every update.
    int expected = 0;
    for (int32_t timer = 3000; timer > 0; ++expected) timer = static_cast<int32_t>(timer - 1000.0 / 30);
    require(!reward.active && !host.cashShown && animation.animation == -1 && countdown == expected,
            "the reward count-down is not 3000 ms (" + std::to_string(countdown) + " updates)");
    std::cout << "retail_mission_production: " << checked << " intro animations; MISSION_END in " << updates
              << " updates, cash for " << countdown << " updates\n";
}
// OG-720: a death in the arrest scene and an arrest in the death scene (OG-711) on CityRender: its RetailMissionManager and its
// scripts 90..92 (RetailScriptExecution) with the hooks of runCityFailureCutsceneScripts, where the rewind is the execution's
// rewindRunningScripts.
std::vector<int32_t> cityFailureInScene(uint32_t first, uint32_t next, int32_t cause, bool early = false)
{
    using State = RetailScriptVm::State;
    // CinematicStart (15), Dialog (56: time, portrait, text), CinematicEnd (16), and Wait (57) 0 in 90.
    CityScriptProgram program(93);
    for (const uint32_t id : {90u, 91u}) {
        std::vector<uint8_t> dialog;
        for (const int32_t value : {0, 2, id == 90 ? 12384 : 12380})
            for (const auto byte : word(value)) dialog.push_back(byte);
        program[id] = {{15, {}}, {56, dialog}, {16, {}}};
        if (id == 90) program[id].push_back({57, word(0)});
    }
    RetailScriptExecution scripts(program);
    RetailMissionTextState missionText;
    RetailMission mission(missionText);
    RetailMissionConditions conditions;
    RetailMissionConditionSlots slots(conditions);
    SlotHost missionHost(slots);
    int32_t cinematic = 0, text = -1, cameras = 0, idles = 0, rewound = -1; // rewound: the cinematic state the rewind leaves
    bool pressed = false;
    std::vector<int32_t> shown;
    RetailTravelHooks travel;
    travel.occupiedVehicle = [] { return std::string_view(); }; // on foot
    RetailMissionHooks hooks;
    hooks.mission = &mission;
    hooks.missionHost = &missionHost;
    hooks.cinematicPhase = [&] { return static_cast<RetailCinematicPhase>(cinematic); };
    hooks.setCinematicPhase = [&](RetailCinematicPhase phase, bool) { cinematic = static_cast<int32_t>(phase); };
    hooks.selectCamera = [&](const CityScriptCamera& camera) {
        require(!camera.scene && camera.transitionMs == 0, "OG-720: the rewind enters the player camera at once");
        ++cameras;
    };
    hooks.menuDepth = [] { return 0; };
    hooks.hideTutorial = [] {};
    hooks.menuTextId = [&](int32_t) { return text; };
    hooks.menuText = [&](int32_t, int32_t id, int32_t* layout) {
        if (layout) *layout = 0;
        if (id != -1) shown.push_back(id);
        text = id;
    };
    hooks.dialogArrow = [](bool) {};
    hooks.dialogBottomLimit = [] { return 0; };
    hooks.screenDimensions = [] { return std::array<int32_t, 2>{480, 320}; };
    hooks.dialogCharacterAnimation = [](int32_t) {};
    hooks.screenPressed = [&] { return pressed; };

    struct World final : RetailMissionManagerHost {
        std::function<void()> rewind, run;
        uint32_t flags = 0;
        bool arrested = false;
        int32_t failures = 0;
        uint32_t playerFlags() override { return flags; }
        bool playerUnknown424() override { return arrested; }
        void enterFailure() override { ++failures; }
        void rewindRunningScripts() override { rewind(); }
        int32_t introAnimation() override { return -1; }
        bool introAnimationOver() override { return true; }
        void updateIntroAnimation(int32_t) override {}
        bool updateRevive(int32_t) override
        {
            run();
            return false;
        }
    } world;
    RetailMissionManager manager;
    world.rewind = [&] {
        scripts.rewindRunningScripts(manager.failure(), 0, &travel, &hooks);
        ++idles;
        rewound = cinematic;
        require(mission.getState() == 0, "OG-720: the rewind ends with Mission::idle");
    };
    world.run = [&] {
        if (manager.failure()) return;
        if (cinematic == 1) cinematic = 2; // the bar switch, with the bars' animation over
        else if (cinematic == 3) cinematic = 0;
        scripts.tick(16, 0, {}, [] {}, [] {}, false, &travel, {}, &hooks);
    };
    const auto update = [&] { manager.update(mission, missionHost, world, 16); };
    const auto index = [&](uint32_t id) { return scripts.vm().commandIndex(id); };
    const auto state = [&](uint32_t id) { return scripts.vm().state(id); };
    scripts.unlock(first, RetailScriptVm::anyContext, 0);
    if (!early) {
        for (int32_t i = 0; i < 6; ++i) update();
        require(index(first) == 1 && text != -1 && cinematic == 2, "OG-720: the first scene's Dialog is open");
    }
    if (cause == 5) world.flags = 0x4000;
    else world.arrested = true;
    update();
    require(world.failures == 1 && manager.failure() == cause, "OG-720: GSFailure is pushed");
    if (next) scripts.unlock(next, RetailScriptVm::anyContext, 0);
    world.flags = 0, world.arrested = false;
    cinematic = 0; // enterFailure's setState(0)
    shown.clear();
    update();
    require(idles == 1 && index(first) == 0 && (state(first) == State::running) == !next && cameras == (early ? 0 : 1) &&
                rewound == (early ? 0 : 3) && !manager.failure(),
            "OG-720: the first scene is rewound with its cinematic, and ends when another scene follows it");
    for (int32_t i = 0; i < 40; ++i) {
        pressed = i % 10 == 9;
        update();
    }
    require(cinematic == 0 && state(90) == State::locked && state(91) == State::locked && text == -1,
            "OG-720: the scenes end after the taps (" + std::to_string(first) + ", " + std::to_string(next) + ")");
    return shown;
}

void testCityFailureInAFailureScene()
{
    using Texts = std::vector<int32_t>;
    for (const bool early : {false, true}) {
        require(cityFailureInScene(90, 91, 5, early) == Texts{12380}, "OG-720: a death in the arrest scene on CityRender");
        require(cityFailureInScene(91, 90, 2, early) == Texts{12384}, "OG-720: an arrest in the death scene on CityRender");
    }
    // A failure whose own scene was seen before starts the running one over, as in the session.
    cityFailureInScene(90, 0, 5);
    cityFailureInScene(91, 0, 2);
}

} // namespace

int main(int argc, char** argv)
{
    try {
        testConditionSlots();
        testScriptConditions();
        testConditionOwnership();
        testClock();
        testManager();
        testCityFailureInAFailureScene();
        testDriveWellMission();
        testDriveWellUnbound();
        testDriveBadVehicle();
        for (int i = 1; i + 1 < argc; ++i)
            if (std::string(argv[i]) == "--assets") {
                testAssets(argv[i + 1]);
                testDriveWellAssets(argv[i + 1]);
            }
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_production: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
