// OG-265: MissionConditionSetUsUpTheBomb (retail_mission.h RetailSetUsUpTheBomb) and the identity-kept
// condition targets of RetailMissionConditions::add (DriveWell / SetUsUpTheBomb, OG-224 review F1 / F2).
//
// The traces (retail_mission_bomb_original.inc) are the original libsanangeles.so code executed under unicorn
// by port/build/reviews/OG-265/work/og265_oracle.py: MissionConditionSetUsUpTheBomb ctor 0x337bc9, evaluate
// 0x337b65, draw 0x337b59, D1 0x337ba9 / D0 0x337b81 and its base MissionConditionBeQuick (ctor 0x336a75,
// evaluate 0x336af9, ~ 0x336d85) with MenuManager::setText / getText, ScriptManager::isInCinematic and
// Vehicle::explode 0x3130a1 as logged endpoints. Replayed on RetailSetUsUpTheBomb and through
// RetailMissionConditions (the slot's evaluate / cause / presentation).
// Script opcode 74 (SetUsUpTheBomb 0x33a6f0) through RetailScriptExecution: the named Vehicle explodes through
// RetailMissionHooks::explodeVehicle; unbound, a non-Vehicle target and a speculative wouldFail are checked.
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

    // wouldFail: the bomb copy fails (duration 0) without Vehicle::explode; the DriveWell slot then throws.
    RetailMissionConditions bombs;
    require(bombs.add(RetailSetUsUpTheBomb(0, [&] { ++explodes; })), "bomb added");
    require(bombs.wouldFail(false, {}, noLookup) == std::optional<int32_t>(-1) && explodes == 0,
            "wouldFail tests the BeQuick timer only: no Vehicle::explode");
    const auto update = bombs.update(16, false, {}, noLookup);
    require(update.failureCause == -1 && explodes == 1 && bombs.size() == 0,
            "update: the failing bomb explodes once and the list is cleared");
    list.clear();

    requireThrows([] { RetailSetUsUpTheBomb(10, {}); }, "unbound host: Vehicle::explode 0x003130a1",
                  "SetUsUpTheBomb without its Vehicle");
}

// ---------------------------------------------------------------- Script opcode 74 SetUsUpTheBomb 0x33a6f0
std::vector<uint8_t> word(int32_t value)
{
    const auto bits = static_cast<uint32_t>(value);
    return {static_cast<uint8_t>(bits >> 24), static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
            static_cast<uint8_t>(bits)};
}
std::vector<uint8_t> text(std::string_view value)
{
    auto bytes = word(static_cast<int32_t>(value.size()));
    bytes.insert(bytes.end(), value.begin(), value.end());
    return bytes;
}

void opcode74()
{
    for (const int mode : {0, 1, 2}) { // 0 bound, 1 explodeVehicle unbound, 2 the target is no Vehicle
        RetailScriptObjectIndex objects;
        objects.category.fill(-1);
        RetailScriptObjectRecord record;
        record.tag = mode == 2 ? 5 : 3;
        record.metatype = 0;
        objects.category[0] = record.tag;
        objects.objects.emplace("BombCar", record);
        RetailTravelHooks travel;
        travel.objects = &objects;
        RetailMissionTextState missionText;
        travel.missionText = &missionText;
        RetailMissionConditions conditions;
        RetailMissionHooks hooks;
        hooks.conditions = &conditions;
        std::vector<std::string> exploded;
        if (mode != 1) hooks.explodeVehicle = [&](std::string_view name) { exploded.emplace_back(name); };
        auto payload = word(1000);
        const auto name = text("BombCar");
        payload.insert(payload.end(), name.begin(), name.end());
        RetailScriptExecution script(CityScriptProgram{{CityScriptCommand{74, payload}}});
        script.reset(0, false, 0u);
        const auto ignore = [](const CityScriptCommand&, int32_t) -> bool { throw std::logic_error("dispatch"); };
        std::string error;
        try {
            script.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, {}, &hooks);
        } catch (const RetailScriptError& thrown) {
            error = thrown.what();
        }
        if (mode == 1) {
            require(error.find("unbound host: Vehicle::explode 0x003130a1") == 0 && conditions.size() == 0,
                    "opcode 74 without Vehicle::explode was not unbound: " + error);
            continue;
        }
        require(error.empty(), "opcode 74: " + error);
        if (mode == 2) {
            require(conditions.size() == 0 && exploded.empty(), "opcode 74 over a non-Vehicle (s_type != 3) registers nothing");
            continue;
        }
        require(conditions.size() == 1 && conditions.cause(0) == -1 && exploded.empty(),
                "opcode 74 registers MissionConditionSetUsUpTheBomb without exploding");
        auto update = conditions.update(999, false, {}, noLookup);
        require(!update.failureCause && update.timerMs == 1000 && exploded.empty(), "the bomb timer runs");
        update = conditions.update(16, false, {}, noLookup);
        require(!update.failureCause && update.timerMs == 1 && exploded.empty(), "one millisecond left");
        update = conditions.update(16, false, {}, noLookup);
        require(update.failureCause == -1 && exploded == std::vector<std::string>{"BombCar"} && conditions.size() == 0,
                "expired: Vehicle::explode on the opcode's Vehicle");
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
