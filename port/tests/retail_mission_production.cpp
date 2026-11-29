// OG-147 production mission integration tests: the RetailMissionConditions per-slot adapter driven
// by the ported Mission::update/fail/clearConditions, the Script VM's condition registration with
// the Mission bound, the retail game-update clock, the ScriptManager::update mission statements,
// GSFailure's mission call, and (with --assets) the intro animation and Reward over the retail
// sprites production loads.
#include "retail_mission_production.h"
#include "retail_mission.h"
#include "retail_mission_lifecycle.h"
#include "retail_script_vm.h"
#include "filesystem.h"
#include "IFileStream.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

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

const std::vector<CityMissionDefinition> records{{3, 250, 0x4001, "c", 0, 0, "sprite7", 0x4002, 0}};

// Mission::update state 4 evaluates every slot through the adapter, which gives the same pass/fail,
// cause and presented timer as RetailMissionConditions::update over the same conditions; a failing
// slot fails the Mission (state 6) and Mission::clearConditions deletes the slots in order.
void testConditionSlots()
{
    RetailMissionConditions conditions, reference;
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
} // namespace

int main(int argc, char** argv)
{
    try {
        testConditionSlots();
        testScriptConditions();
        testConditionOwnership();
        testClock();
        testManager();
        for (int i = 1; i + 1 < argc; ++i)
            if (std::string(argv[i]) == "--assets") testAssets(argv[i + 1]);
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_production: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
