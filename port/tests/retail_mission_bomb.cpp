// OG-265: MissionConditionSetUsUpTheBomb (retail_mission.h RetailSetUsUpTheBomb) and the identity-kept
// condition targets of RetailMissionConditions::add (DriveWell / SetUsUpTheBomb, OG-224 review F1 / F2).
//
// The traces (retail_mission_bomb_original.inc) are the original libsanangeles.so code executed under unicorn
// by port/build/reviews/OG-265/work/og265_oracle.py: MissionConditionSetUsUpTheBomb ctor 0x337bc9, evaluate
// 0x337b65, draw 0x337b59, D1 0x337ba9 / D0 0x337b81 and its base MissionConditionBeQuick (ctor 0x336a75,
// evaluate 0x336af9, ~ 0x336d85) with MenuManager::setText / getText, ScriptManager::isInCinematic and
// Vehicle::explode 0x3130a1 as logged endpoints. Replayed on RetailSetUsUpTheBomb and through
// RetailMissionConditions (the slot's evaluate / cause / presentation).
// Script opcode 74 (SetUsUpTheBomb 0x33a6f0) as a world session runs it (world_host_script_host_rig.h): the named native
// Vehicle explodes once when the timer ends; a target that is no Vehicle registers nothing.
#include "world_host_script_host_rig.h"

#include "retail_hud.h"
#include "retail_mission.h"
#include "retail_script_vm.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
struct OriginalRow {
    const char* section;
    const char* line;
};
const OriginalRow originalRows[] = {
#include "retail_mission_bomb_original.inc"
};

int checks = 0;
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}
template <class Fn> void requireThrows(Fn&& fn, const std::string& needle, const std::string& what)
{
    try {
        fn();
    } catch (const std::exception& error) {
        require(std::string(error.what()).find(needle) != std::string::npos,
                what + ": unexpected message: " + error.what());
        return;
    }
    throw std::runtime_error(what + ": did not throw");
}

const RetailMissionTargetLookup noLookup = [](std::string_view name) -> std::optional<RetailMissionTargetState> {
    throw std::logic_error("SetUsUpTheBomb looked up a target by name: " + std::string(name));
};

std::string shownText(const std::optional<int32_t>& timerMs)
{
    return timerMs ? formatRetailMissionTimer(*timerMs) : std::string();
}

// ---------------------------------------------------------------- the original rows
struct Step {
    int32_t elapsed;
    bool cinematic;
    bool result;
    int32_t duration;
    std::string events;
};
struct Scenario {
    std::string name;
    int32_t duration = 0;
    std::vector<Step> steps;
    std::vector<std::string> dtors;
};

std::vector<Scenario> scenarios()
{
    std::vector<Scenario> result;
    for (const auto& row : originalRows) {
        const std::string section = row.section, line = row.line;
        if (section == "layout") continue;
        if (result.empty() || result.back().name != section) result.push_back({section});
        auto& s = result.back();
        int index = 0, elapsed = 0, cinematic = 0, value = 0, duration = 0, consumed = 0;
        if (std::sscanf(row.line, "construct duration=%d log=0%n", &duration, &consumed) == 1 &&
            consumed == static_cast<int>(line.size())) {
            s.duration = duration;
        } else if (std::sscanf(row.line, "step %d elapsed=%d cinematic=%d -> %d duration=%d | %n", &index, &elapsed,
                               &cinematic, &value, &duration, &consumed) == 5) {
            require(index == static_cast<int>(s.steps.size()), "original step order");
            s.steps.push_back({elapsed, cinematic != 0, value != 0, duration, line.substr(consumed)});
        } else if (line.rfind("dtor ", 0) == 0) {
            s.dtors.push_back(line);
        } else {
            throw std::runtime_error("unparsed original row: " + line);
        }
    }
    return result;
}

// The text MenuManager shows after each original step (setText 15 <text> / NULL) and its explode count.
struct OriginalEffect {
    std::string text;
    int explodes = 0;
};
OriginalEffect replayEvents(const std::string& events, std::string shown)
{
    OriginalEffect effect{std::move(shown)};
    size_t at = 0;
    while (at < events.size()) {
        auto end = events.find("; ", at);
        if (end == std::string::npos) end = events.size();
        const auto event = events.substr(at, end - at);
        at = end + 2;
        if (event == "explode vehicle") {
            ++effect.explodes;
        } else if (event == "setText 15 NULL 0") {
            effect.text.clear();
        } else if (event.rfind("setText 15 ", 0) == 0 && event.size() > 13 && event.substr(event.size() - 2) == " 0") {
            effect.text = event.substr(11, event.size() - 13);
        } else {
            throw std::runtime_error("unknown original event: " + event);
        }
    }
    return effect;
}

void layout()
{
    std::vector<std::string> rows;
    for (const auto& row : originalRows)
        if (std::string(row.section) == "layout") rows.push_back(row.line);
    require(rows == std::vector<std::string>{
                        "vtable=+8 duration=1234 vehicle=vehicle log=0",
                        "slots D1=0x337ba9 D0=0x337b81 evaluate=0x337b65 draw=0x337b59 cause=0x336a6d",
                        "cause=-1", "draw log=0"},
            "original layout rows");
    // ctor: duration at +4, Vehicle* at +8, no call; cause -1; draw calls nothing.
    int explodes = 0;
    RetailSetUsUpTheBomb bomb(1234, [&] { ++explodes; });
    require(bomb.beQuick().remainingMs() == 1234 && explodes == 0, "ctor stores the duration and calls nothing");
    RetailMissionConditions list;
    require(list.add(RetailSetUsUpTheBomb(1234, [&] { ++explodes; })) && list.cause(0) == -1 && explodes == 0,
            "IMissionCondition::cause 0x336a6d = -1; no target name needed");
    RetailMissionConditionSlots slots(list);
    slots.beginDraw();
    slots.draw(0); // not evaluated yet: draw 0x337b59 -> BeQuick::draw 0x336a8d presents nothing
    require(!slots.drawn().timerMs && explodes == 0, "draw presents nothing and explodes nothing");
}

void replay(const Scenario& s)
{
    require(!s.steps.empty() && s.dtors.size() == 2, s.name + ": original rows");
    // The condition object alone.
    int explodes = 0;
    RetailSetUsUpTheBomb bomb(s.duration, [&] { ++explodes; });
    // The same condition as Mission slot 0 (evaluate / draw through RetailMissionConditionSlots).
    int listExplodes = 0;
    RetailMissionConditions list;
    require(list.add(RetailSetUsUpTheBomb(s.duration, [&] { ++listExplodes; }), "bomb car"), s.name + ": added");
    RetailMissionConditionSlots slots(list);
    std::string shown;
    for (size_t i = 0; i < s.steps.size(); ++i) {
        const auto& step = s.steps[i];
        const auto where = s.name + " step " + std::to_string(i);
        const auto effect = replayEvents(step.events, shown);
        const int before = explodes;
        const auto state = bomb.evaluate(step.elapsed, step.cinematic);
        require(state.passes == step.result, where + ": evaluate result");
        require(bomb.beQuick().remainingMs() == step.duration, where + ": +4 duration");
        require(explodes - before == effect.explodes, where + ": Vehicle::explode calls");
        require(shownText(state.timerMs) == effect.text, where + ": timer text '" + shownText(state.timerMs) +
                                                              "' vs '" + effect.text + "'");

        slots.setFrame({step.cinematic, {}, noLookup});
        const int listBefore = listExplodes;
        require(slots.evaluate(0, step.elapsed) == step.result, where + ": slot evaluate");
        slots.beginDraw();
        slots.draw(0);
        require(listExplodes - listBefore == effect.explodes, where + ": slot Vehicle::explode calls");
        require(shownText(slots.drawn().timerMs) == effect.text, where + ": slot timer text");
        shown = effect.text;
    }
    // D1 / D0: ~MissionConditionBeQuick 0x336d85 only (setText(15, NULL)); D0 then deletes. No explode.
    require(s.dtors[0] == "dtor D1 -> this | setText 15 NULL 0" &&
                s.dtors[1] == "dtor D0 -> this | setText 15 NULL 0; delete this",
            s.name + ": original dtors");
    const int before = listExplodes;
    slots.remove(0);
    require(listExplodes == before && list.size() == 0, s.name + ": delete explodes nothing");
}

// OG-224 review F2 / OG-265: RetailMissionConditions::add needs a name only for the kinds found by name.
class Hud final : public RetailSpyGaugeHud {
public:
    RetailSprite sprite = [] {
        RetailSprite value;
        value.modules.push_back({0, 0, 0, 100, 16});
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
    const RetailHudSpyGauge& spyGaugeComponent() const override { return gauge; }
};
struct Car final : RetailDriveWellVehicle {
    int32_t health() override { return 100; }
    uint8_t flags511() override { return 0; }
    void setFlags511(uint8_t) override {}
    float speedKmh() override { return 0; }
    std::array<bool, 4> wheelContacts() override { return {true, true, true, true}; }
    float skid() override { return 0; }
};

void identityTargets()
{
    Hud hud;
    Car car;
    RetailWantedState wanted;
    RetailMissionConditions list;
    list.bindSpyGauge(&hud);
    require(list.add(RetailDriveWellSlot(car, wanted, hud)) && list.driveWell(0) != nullptr,
            "DriveWell (ctor 0x337151 keeps its Vehicle*) needs no target name");
    int explodes = 0;
    require(list.add(RetailSetUsUpTheBomb(0, [&] { ++explodes; })), "SetUsUpTheBomb needs no target name");
    requireThrows([&] { list.add(RetailProtectionTarget::vehicle); }, "requires a target", "ProtectCar without a name");
    requireThrows([&] { list.add(RetailStayWithin(1000, -1)); }, "requires a target", "StayWithin without a name");
    requireThrows([&] { list.add(RetailPhotographQuickly(1000)); }, "requires a target",
                  "PhotographQuickly without a name");
    require(list.size() == 2, "the name-keyed kinds without a name add nothing");

    // The slot of a failing bomb (duration 0) explodes its Vehicle once, and its deletion explodes nothing.
    RetailMissionConditions bombs;
    require(bombs.add(RetailSetUsUpTheBomb(0, [&] { ++explodes; })), "bomb added");
    RetailMissionConditionSlots slots(bombs);
    slots.setFrame({false, {}, noLookup});
    require(!slots.evaluate(0, 16) && slots.cause(0) == -1 && explodes == 1, "the failing bomb explodes once, cause -1");
    slots.remove(0);
    require(explodes == 1 && bombs.size() == 0, "Mission::clearConditions: the bomb is deleted without another explode");
    list.clear();

    requireThrows([] { RetailSetUsUpTheBomb(10, {}); }, "unbound host: Vehicle::explode 0x003130a1",
                  "SetUsUpTheBomb without its Vehicle");
}

// ---------------------------------------------------------------- Script opcode 74 SetUsUpTheBomb 0x33a6f0
void opcode74()
{
    using namespace script_rig;
    for (const bool isVehicle : {true, false}) {
        ScriptHostRig rig;
        RetailVehicle* car = nullptr;
        // Not enabled: the rig's Vehicle has no bodies, which Vehicle::Stop 0x31326c writes for an enabled one.
        if (isVehicle) car = &rig.vehicle("BombCar", {}, 0);
        else rig.npc("BombCar");
        auto script = rig.run({{{74, scriptPayload(1000, "BombCar")}}});
        script->vm().executeRunningScripts(16);
        require(script->state(0) == RetailScriptState::locked, "opcode 74 is done at once");
        if (!isVehicle) {
            require(rig.conditionList.size() == 0, "opcode 74 over a non-Vehicle (s_type != 3) registers nothing");
            continue;
        }
        require(rig.conditionList.size() == 1 && rig.conditionList.cause(0) == -1 && !car->state().exploding,
                "opcode 74 registers MissionConditionSetUsUpTheBomb without exploding");
        // The Mission's own way to the condition (RetailMissionHost::evaluateCondition / drawCondition).
        auto& mission = rig.missionCallees;
        const auto shown = [&] {
            mission.slots.beginDraw();
            mission.drawCondition(0);
            return mission.slots.drawn().timerMs;
        };
        rig.log.take();
        require(mission.evaluateCondition(0, 999) && shown() == 1000 && !car->state().exploding, "the bomb timer runs");
        require(mission.evaluateCondition(0, 16) && shown() == 1 && !car->state().exploding, "one millisecond left");
        require(rig.log.take().empty(), "no call before the end of the timer");
        require(!mission.evaluateCondition(0, 16) && mission.conditionCause(0) == -1 && car->state().exploding,
                "expired: Vehicle::explode on the opcode's Vehicle");
        const auto rows = rig.log.take();
        require(std::count(rows.begin(), rows.end(), "explode BombCar") == 1 &&
                    std::count(rows.begin(), rows.end(), "vehicle recordDestroyedVehicle") == 1,
                "the Vehicle explodes once");
        mission.deleteCondition(0);
        require(rig.conditionList.size() == 0 && rig.log.take().empty(), "the deleted condition explodes nothing");
    }
}
} // namespace

int main()
{
    try {
        layout();
        const auto all = scenarios();
        require(all.size() == 7, "seven original scenarios");
        for (const auto& s : all) replay(s);
        identityTargets();
        opcode74();
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_bomb: " << error.what() << '\n';
        return 1;
    }
    std::cout << "retail_mission_bomb: " << std::size(originalRows) << " original rows, " << checks
              << " checks passed\n";
    return 0;
}
