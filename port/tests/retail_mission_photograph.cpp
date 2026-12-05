// OG-304: MissionConditionPhotographQuickly (retail_mission.h RetailPhotographQuickly).
//
// The traces (retail_mission_photograph_original.inc) are the original libsanangeles.so code executed under
// unicorn by port/build/reviews/OG-304/work/og304_oracle.py: MissionConditionPhotographQuickly ctor 0x3374b5
// and evaluate 0x3373d1 with PlayerTest::addPhotoTarget / clearPhotoTargets, MenuManager::setText and the
// target's LevelObject vt+0x68 isPhotographed as logged endpoints. Replayed on RetailPhotographQuickly and
// through RetailMissionConditions (the slot's evaluate / presentation). The "backwards", "wrap" and "wrapmin"
// scenarios pin the unclamped int32 subtraction at 0x337454 (`subs r3, r3, r2`) and the signed `ble` at
// 0x3373fa.
#include "retail_mission.h"

#include <cstdio>
#include <iostream>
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
#include "retail_mission_photograph_original.inc"
};

int checks = 0;
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

std::string shownText(const std::optional<int32_t>& timerMs)
{
    return timerMs ? formatRetailMissionTimer(*timerMs) : std::string();
}

struct Step {
    int32_t elapsed;
    bool target;
    bool result;
    int32_t duration;
    bool photographed;
    std::string events;
};
struct Scenario {
    std::string name;
    int32_t duration = 0;
    std::vector<Step> steps;
};

std::vector<Scenario> scenarios()
{
    std::vector<Scenario> result;
    for (const auto& row : originalRows) {
        const std::string section = row.section, line = row.line;
        if (result.empty() || result.back().name != section) result.push_back({section});
        auto& s = result.back();
        int index = 0, elapsed = 0, target = 0, value = 0, duration = 0, photographed = 0, consumed = 0;
        if (std::sscanf(row.line, "construct duration=%d photographed=0 | addPhotoTarget target%n", &duration,
                        &consumed) == 1 &&
            consumed == static_cast<int>(line.size())) {
            s.duration = duration;
        } else if (std::sscanf(row.line, "step %d elapsed=%d target=%d -> %d duration=%d photographed=%d | %n", &index,
                               &elapsed, &target, &value, &duration, &photographed, &consumed) == 6) {
            require(index == static_cast<int>(s.steps.size()), "original step order");
            s.steps.push_back({elapsed, target != 0, value != 0, duration, photographed != 0, line.substr(consumed)});
        } else {
            throw std::runtime_error("unparsed original row: " + line);
        }
    }
    return result;
}

// What the original step did: the timer text it showed (setText 15 <text> 0), whether it cleared the text
// (setText 15 NULL 0) and whether it called PlayerTest::clearPhotoTargets.
struct OriginalEffect {
    std::string text;
    bool clearPhotoTargets = false;
};
OriginalEffect replayEvents(const std::string& events, bool photographedBefore)
{
    OriginalEffect effect;
    size_t at = 0;
    bool asked = false;
    while (at < events.size()) {
        auto end = events.find("; ", at);
        if (end == std::string::npos) end = events.size();
        const auto event = events.substr(at, end - at);
        at = end + 2;
        if (event == "isPhotographed 0" || event == "isPhotographed 1") {
            asked = true;
        } else if (event == "clearPhotoTargets") {
            effect.clearPhotoTargets = true;
        } else if (event == "setText 15 NULL 0") {
            effect.text.clear();
        } else if (event.rfind("setText 15 ", 0) == 0 && event.size() > 13 && event.substr(event.size() - 2) == " 0") {
            effect.text = event.substr(11, event.size() - 13);
        } else {
            throw std::runtime_error("unknown original event: " + event);
        }
    }
    // 0x3373f0: the target is asked only while +8 is clear.
    require(asked == !photographedBefore, "original isPhotographed call only while not photographed");
    return effect;
}

void replay(const Scenario& s)
{
    require(!s.steps.empty(), s.name + ": original rows");
    RetailPhotographQuickly photo(s.duration);
    require(photo.remainingMs() == s.duration && !photo.wasPhotographed(), s.name + ": ctor +4 / +8");

    RetailMissionConditions list;
    require(list.add(RetailPhotographQuickly(s.duration), "camera"), s.name + ": added");
    RetailMissionConditionSlots slots(list);
    bool photographedBefore = false;
    for (size_t i = 0; i < s.steps.size(); ++i) {
        const auto& step = s.steps[i];
        const auto where = s.name + " step " + std::to_string(i);
        const auto effect = replayEvents(step.events, photographedBefore);
        const auto state = photo.evaluate(step.elapsed, step.target);
        require(state.passes == step.result, where + ": evaluate result");
        require(photo.remainingMs() == step.duration, where + ": +4 duration " + std::to_string(photo.remainingMs()) +
                                                          " vs " + std::to_string(step.duration));
        require(photo.wasPhotographed() == step.photographed, where + ": +8 photographed");
        require(state.clearPhotoTargets == effect.clearPhotoTargets, where + ": clearPhotoTargets");
        require(shownText(state.timerMs) == effect.text,
                where + ": timer text '" + shownText(state.timerMs) + "' vs '" + effect.text + "'");

        const bool target = step.target;
        slots.setFrame({false, {}, [target](std::string_view name) -> std::optional<RetailMissionTargetState> {
                            if (name != "camera") throw std::logic_error("unexpected target " + std::string(name));
                            RetailMissionTargetState value{};
                            value.photographed = target;
                            return value;
                        }});
        require(slots.evaluate(0, step.elapsed) == step.result, where + ": slot evaluate");
        slots.beginDraw();
        slots.draw(0);
        require(shownText(slots.drawn().timerMs) == effect.text, where + ": slot timer text");
        require(slots.drawn().clearPhotoTargets == effect.clearPhotoTargets, where + ": slot clearPhotoTargets");
        photographedBefore = step.photographed;
    }
}
} // namespace

int main()
{
    try {
        const auto all = scenarios();
        std::vector<std::string> names;
        for (const auto& s : all) names.push_back(s.name);
        require(names == std::vector<std::string>{"expire", "exact", "photographed", "late", "zero", "negative",
                                                  "backwards", "wrap", "wrapmin", "long"},
                "original scenarios");
        for (const auto& s : all) replay(s);
        std::cout << "retail_mission_photograph: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_photograph: " << error.what() << '\n';
        return 1;
    }
}
