// OG-147 mission integration tests: the RetailMissionConditions per-slot adapter driven by the ported
// Mission::update/fail/clearConditions, the Script VM's condition registration as a world session runs it
// (world_host_script_host_rig.h), the DriveWell and DriveBad opcodes, and (with --assets) the intro animations and the
// Reward over the retail sprites.
#include "world_host_script_host_rig.h"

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
using namespace script_rig;

void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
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

// Mission::update state 4 evaluates every slot through the adapter: BeQuick::evaluate 0x336af9 shows the time that is left
// before it takes the elapsed time, and a failing slot fails the Mission (state 6) with its cause;
// Mission::clearConditions deletes the slots in order.
void testConditionSlots()
{
    RetailMissionConditions conditions;
    // OG-264: ProtectCar's ctor and dtor reach the CHudManager spy gauge.
    RigSpyGauge gauge;
    conditions.bindSpyGauge(&gauge);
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
    require(conditions.add(RetailBeQuick(1000)), "BeQuick not added");
    require(conditions.add(RetailProtectionTarget::vehicle, "aCar_00", 77), "ProtectCar not added");
    require(mission.registerCondition() && mission.registerCondition(), "Mission did not register two conditions");
    slots.setFrame({false, {0, 0, 0}, lookup});

    for (int frame = 0; frame < 5; ++frame) {
        mission.update(host, 100);
        slots.beginDraw();
        mission.draw(host);
        require(mission.getState() == 4, "a passing condition failed the Mission");
        require(slots.drawn().timerMs == 1000 - 100 * frame, "the adapter's presented BeQuick timer");
    }
    targetDead = true;
    mission.update(host, 100);
    require(mission.getState() == 6 && mission.failureCause() == 77 &&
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
    ScriptHostRig rig;
    SlotHost host(rig.missionCallees.slots);
    rig.missionHostOf = &host;
    RetailMission& mission = rig.missionObject;
    mission.load(records);
    CityScriptProgram program(2);
    for (int i = 0; i < 9; ++i) program[0].push_back({73, scriptPayload(1000 + i)});
    program[1] = program[0]; // the Mission is full: all nine are dropped
    program[1].push_back({68, {}});

    auto scripts = rig.run(program);
    scripts->vm().executeRunningScripts(16);
    require(mission.fields().conditionCount == 8 && rig.conditionList.size() == 8,
            "the ninth registration was not dropped from both the Mission and the list");

    host.deleted.clear();
    scripts->unlock(1, -1, 0);
    scripts->vm().executeRunningScripts(16);
    require(scripts->state(1) == RetailScriptState::locked && host.deleted == std::vector<int32_t>{0, 1, 2, 3, 4, 5, 6, 7} &&
                rig.conditionList.size() == 0 && mission.fields().conditionCount == 0,
            "MissionClearConditions did not run Mission::clearConditions over the slots");

    // Without a Mission (ScriptManager +0x3c NULL) missionRegisterCondition 0x33e869 deletes the condition.
    rig.missionLoaded = false;
    scripts->unlock(0, -1, 0);
    scripts->vm().executeRunningScripts(16);
    require(scripts->state(0) == RetailScriptState::locked && rig.conditionList.size() == 0,
            "a condition was kept without a Mission");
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
    require(!retailMissionRegisterCondition(mission, conditions, RetailBeQuick(5000), {}, -1),
            "the ninth registration took a Mission slot");
    require(mission.registeredConditions() == 8 && conditions.size() == 8,
            "the Mission count and the list differ after the cap");
    retailMissionClearConditions(mission, host, conditions);
    require(host.deleted == std::vector<int32_t>{0, 1, 2, 3, 4, 5, 6, 7} && conditions.size() == 0 &&
                mission.registeredConditions() == 0,
            "the clear did not run Mission::clearConditions over every slot");

    // A list entry the Mission never registered.
    RetailMissionConditions orphaned;
    RetailMissionConditionSlots orphanSlots(orphaned);
    SlotHost orphanHost(orphanSlots);
    RetailMission fresh(textState);
    orphaned.add(RetailBeQuick(10));
    bool threw = false;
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

// The world of a script (world_host_script_host_rig.h) with a running Mission and the Player in a car. The Vehicle reads
// of MissionConditionDriveWell are the ones of `car`, in the words of the oracle.
struct DriveWellSite : ScriptHostRig {
    Tokens tokens;
    DriveWellCar car{tokens};
    RetailWantedState& wanted = wantedLevelManager;
    RetailMissionConditions& conditions = conditionList;
    RetailMissionConditionSlots& slots = missionCallees.slots;
    DriveWellMissionHost host{slots, tokens};
    RetailMission& mission = missionObject;
    Highlighted<RetailVehicle>& driven = vehicle("aCar_DriveWell");

    DriveWellSite()
    {
        missionHostOf = &host;
        driveWellOf = &car;
        mission.load(records);
        require(mission.start(host, 0, 0), "Mission::start rejected the test record");
        for (int i = 0; i < 200 && mission.getState() != 4; ++i) mission.update(host, 100);
        require(mission.getState() == 4, "the DriveWell mission did not reach state 4");
        tokens.clear();
        seatPlayer(&driven);
        slots.setFrame({false, {0, 0, 0}, [](std::string_view) { return std::optional<RetailMissionTargetState>{}; }});
    }
    // One frame of a script with this command alone; whether it is done.
    bool command(const CityScriptCommand& record)
    {
        const auto scripts = run({{record}});
        scripts->vm().executeRunningScripts(16);
        return scripts->state(0) == RetailScriptState::locked;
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

// The og166_oracle.py scenarios replayed on the script host of a session: opcode 72, Mission::update/draw over
// RetailMissionConditionSlots, and MissionClearConditions (opcode 68). Each step's call stream (vehicle, Mission callees),
// the spy gauge, Mission state/count/cause/failures, the first DriveWell object's fields and Vehicle +511 match the
// original. The printf calls of evaluate (tokens 52) go to stdout here; tests/retail_side_mission.cpp compares them.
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
                require(site.command({72, {}}), "opcode 72 is done at once");
                if (!first && site.conditions.size()) first = *site.conditions.driveWell(0);
                break;
            case 11: site.mission.update(site.host, static_cast<int32_t>(op[1])); break;
            case 12:
                site.slots.beginDraw();
                site.mission.draw(site.host);
                drew = true;
                break;
            case 13: require(site.command({68, {}}), "opcode 68 is done at once"); break;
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
                else if (token[0] != 52) calls.push_back(token);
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

// On foot (PlayerTest::getVehicle NULL) opcode 72 constructs nothing.
void testDriveWellOnFoot()
{
    DriveWellSite site;
    site.seatPlayer(nullptr);
    require(site.command({72, {}}) && site.tokens.empty() && site.conditions.size() == 0 &&
                site.mission.registeredConditions() == 0,
            "opcode 72 on foot registered a condition");
}

// OG-175: Script opcode 86 DriveBad 0x0033a3a8 on the native Vehicle the Player drives: Vehicle::getHealth 0x00307b69,
// +511, +506..509, +648 and Vehicle::GetSpeed 0x00307ba5. A set +511 bit 2 (Vehicle::collision 0x00313820, a type-5/8
// contact) costs 20 points and +511 is stored back without that bit (ldrb 0x0033c31c, bics / strb 0x0033c322..0x0033c324);
// the other bits are kept. The first execution both arms the action (the source is the player's vehicle) and scores it
// (getHealth vt+0x50 at both, then GetSpeed vt+0x58 at 0x0033c346 after the +511 test), so the gauge shows
// (1000 - 20) / 1000 after a pedestrian.
void testDriveBadVehicle()
{
    size_t runs = 0;
    // `edit` sets the Vehicle up; the gauge after one frame of 16 ms.
    const auto points = [&](const std::function<void(DriveWellSite&)>& edit, const std::function<void(DriveWellSite&)>& after) {
        DriveWellSite site;
        site.driven.setHealth(100);
        site.driven.presetInitWordsForTest(false, {true, true, true, true}, 0, false, 0.0f);
        edit(site);
        require(!site.command({86, {}}), "opcode 86 keeps running while points are left");
        require(site.k38.spyGauge.has_value(), "opcode 86 sets the spy gauge");
        const auto calls = site.log.take();
        require(std::count(calls.begin(), calls.end(), "showSpyGauge 1") == 1, "opcode 86 shows the spy gauge once");
        if (after) after(site);
        ++runs;
        return *site.k38.spyGauge;
    };
    for (const uint8_t flags : {uint8_t(0), uint8_t(1), uint8_t(2), uint8_t(3), uint8_t(6)}) {
        const float shown = points([&](DriveWellSite& site) { site.driven.setStopFlags(flags); },
                                   [&](DriveWellSite& site) {
                                       require(site.driven.stopFlags() == static_cast<uint8_t>(flags & ~2),
                                               "opcode 86 did not store Vehicle +511 without bit 2 (flags " +
                                                   std::to_string(flags) + ")");
                                   });
        require(shown == ((flags & 2) != 0 ? 980.0f : 1000.0f) / 1000.0f,
                "opcode 86 DriveBad points after Vehicle +511 (flags " + std::to_string(flags) + ")");
    }
    // With elapsed 16: GetSpeed above 75 km/h costs 16 * 25 / 1000 (0x0033c34a..), no wheel on the ground (+506..509 all
    // 0) and a positive skid (+648) cost 16 * 50 / 1000 each. 75 km/h itself costs nothing.
    float limit = 75.0f / 3600.0f * 1000.0f; // +976 in m/s
    for (int i = 0; i < 8 && limit / 1000.0f * 3600.0f > 75.0f; ++i) limit = std::nextafter(limit, 0.0f);
    require(limit / 1000.0f * 3600.0f == 75.0f, "the speed of 75 km/h");
    struct Reads { float speed; std::array<bool, 4> contacts; float skid; float points; };
    for (const Reads& r : {Reads{76.0f / 3.6f, {true, true, true, true}, 0.0f, 1000.0f - 400 / 1000.0f},
                           Reads{limit, {true, true, true, true}, 0.0f, 1000.0f},
                           Reads{0.0f, {false, false, false, false}, 0.0f, 1000.0f - 800 / 1000.0f},
                           Reads{0.0f, {false, false, false, true}, 0.0f, 1000.0f},
                           Reads{0.0f, {true, true, true, true}, 0.5f, 1000.0f - 800 / 1000.0f}}) {
        const float shown = points(
            [&](DriveWellSite& site) {
                RetailVehicleControls controls;
                controls.speed = r.speed;
                site.driven.applyControls(controls);
                site.driven.presetInitWordsForTest(false, r.contacts, 0, false, 0.0f);
                site.k34.skid = r.skid;
            },
            {});
        require(shown == r.points / 1000.0f, "opcode 86 DriveBad points after the Vehicle speed / wheel contact / skid reads");
    }
    // getHealth 0x00307b69: the first execution keeps the health, each frame takes 5 points for a point of health lost and
    // keeps the new health. Health that comes back changes no points.
    {
        DriveWellSite site;
        site.driven.setHealth(100);
        site.driven.presetInitWordsForTest(false, {true, true, true, true}, 0, false, 0.0f);
        const auto scripts = site.run({{{86, {}}}});
        struct Frame { int32_t health; float points; };
        for (const Frame& f : {Frame{100, 1000}, Frame{90, 950}, Frame{90, 950}, Frame{95, 950}, Frame{88, 915}}) {
            site.driven.setHealth(f.health);
            scripts->vm().executeRunningScripts(16);
            require(scripts->state(0) != RetailScriptState::locked && site.k38.spyGauge == f.points / 1000.0f,
                    "opcode 86 DriveBad points at the health " + std::to_string(f.health));
            ++runs;
        }
    }
    std::cout << "retail_mission_production: opcode 86 DriveBad reads the Vehicle and stores its +511 (" << runs
              << " cases)\n";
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
            require(site.command(raw), "opcode 72 is done at once");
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

// With the retail assets: every Missions.gmap intro animation runs over its sprite as Mission::start's loadIntroSprite and
// SetAnim leave it (AnimObject::Reset, SetAnim 0x3493d9, Restart 0x3493cd): the AFrames of AnimObject::Draw 0x34950d stay
// inside the animation and it ends. CHudManager's Reward(huds.bsprite, 13) plays MISSION_END, shows the cash and counts
// 3000 ms down.
void testAssets(const std::string& path)
{
    ResourceFileSystem files(path.c_str());
    size_t checked = 0;
    for (const auto& record : loadCityMissions(files)) {
        if (record.field0 < 0 || record.sprite.empty()) continue;
        const auto sprite = readSprite(files, record.sprite);
        if (static_cast<size_t>(record.field0) >= sprite.animations.size()) continue;
        RetailAnimObject intro;
        require(intro.animation == -1, "AnimObject::Reset sets no animation");
        intro.setAnim(record.field0);
        intro.frame = 0.0f;
        const auto count = sprite.animations[static_cast<size_t>(record.field0)].count;
        int updates = 0;
        while (!intro.isAnimOver(sprite) && updates < 10000) {
            const auto frame = retailSpriteAnimationFrameAt(sprite, intro.animation, static_cast<int32_t>(intro.frame));
            require(frame >= 0 && static_cast<uint32_t>(frame) < count, "intro AFrame outside its animation");
            RetailHudDrawList draws;
            intro.draw(sprite, draws);
            require(draws.size() == 1, "AnimObject::Draw paints its AFrame");
            intro.update(sprite);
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
        testDriveWellMission();
        testDriveWellOnFoot();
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
