// OG-310: MissionConditionStayWithin (retail_mission.h RetailStayWithin) and the mission timer text
// (formatRetailMissionTimer) shared by BeQuick / PhotographQuickly / StayWithin.
//
// The traces (retail_mission_stay_within_original.inc) are the original libsanangeles.so code executed under
// unicorn by port/build/reviews/OG-310/work/og310_oracle.py: MissionConditionStayWithin ctor 0x3381a9 and
// evaluate 0x33820d, MissionConditionBeQuick ctor 0x336a75 / evaluate 0x336af9 and
// MissionConditionPhotographQuickly ctor 0x3374b5 / evaluate 0x3373d1, with MenuManager::setText,
// StringManager::getString and __stack_chk_fail as logged endpoints. The StayWithin scenarios are replayed on
// RetailStayWithin and through RetailMissionConditions (slot evaluate / draw presentation): the unclamped
// int32 subtraction at 0x338300 ("backwards", "wrap"), the timer-equals-limit hidden text at 0x33831a
// ("still"), the int32 `muls` radius ("radiuswrap"), f2iz saturation ("saturate") and the char[8] timer text
// overflow into the stack guard ("limit", "wrapmax", "format": __stack_chk_fail -> explicit throw).
#include "retail_mission.h"

#include <array>
#include <cstdio>
#include <functional>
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
#include "retail_mission_stay_within_original.inc"
};

int checks = 0;
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

template <typename Exception>
void requireThrows(const std::function<void()>& action, const std::string& needle, const std::string& where)
{
    try {
        action();
    } catch (const Exception& error) {
        require(std::string(error.what()).find(needle) != std::string::npos,
                where + ": message '" + error.what() + "' lacks '" + needle + "'");
        return;
    }
    throw std::runtime_error(where + ": no throw");
}

const std::string stackGuard = "__stack_chk_fail 0x001c42e0";

std::string shownText(const std::optional<int32_t>& timerMs)
{
    return timerMs ? formatRetailMissionTimer(*timerMs) : std::string();
}

// The original step's MenuManager effects: text 15 (always set by a StayWithin evaluate that returns),
// text 16 changes, and whether the guard check aborted.
struct Effect {
    std::optional<std::string> text15;
    std::optional<std::optional<std::string>> text16;
    bool abort = false;
};
Effect parseEvents(const std::string& events)
{
    Effect effect;
    size_t at = 0;
    while (at < events.size()) {
        auto end = events.find("; ", at);
        if (end == std::string::npos) end = events.size();
        const auto event = events.substr(at, end - at);
        at = end + 2;
        if (event == "__stack_chk_fail") {
            effect.abort = true;
        } else if (event.rfind("setText ", 0) == 0 && event.size() > 13 && event.substr(event.size() - 2) == " 0") {
            const auto id = event.substr(8, 3);
            const auto text = event.substr(11, event.size() - 13);
            if (id == "15 ")
                effect.text15 = text == "NULL" ? std::string() : text;
            else if (id == "16 ")
                effect.text16 = text == "NULL" ? std::nullopt : std::optional{text};
            else
                throw std::runtime_error("unknown original setText: " + event);
        } else {
            throw std::runtime_error("unknown original event: " + event);
        }
    }
    return effect;
}

struct Step {
    std::array<float, 3> position;
    int32_t elapsed;
    std::string result; // "0", "1" or "abort"
    int32_t timer;
    Effect effect;
};
struct Scenario {
    std::string name;
    int32_t distance = 0, text = 0;
    std::array<float, 3> target{};
    std::vector<Step> steps;
};
struct FormatRow {
    std::string guard, condition;
    int32_t duration;
    std::string result;
    Effect effect;
};

std::vector<Scenario> scenarios;
std::vector<FormatRow> formats;

void parse()
{
    for (const auto& row : originalRows) {
        const std::string section = row.section, line = row.line;
        int consumed = 0;
        if (section == "format") {
            char guard[16] = {}, condition[32] = {}, result[8] = {};
            int duration = 0;
            require(std::sscanf(row.line, "%15s %31s %d -> %7s | %n", guard, condition, &duration, result, &consumed) ==
                        4,
                    "format row: " + line);
            formats.push_back({guard, condition, duration, result, parseEvents(line.substr(consumed))});
            continue;
        }
        if (scenarios.empty() || scenarios.back().name != section) scenarios.push_back({section});
        auto& s = scenarios.back();
        int distance = 0, text = 0, squared = 0, timer = 0, limit = 0, text2 = 0, index = 0, elapsed = 0;
        float x = 0, y = 0, z = 0;
        char result[8] = {};
        if (std::sscanf(row.line,
                        "construct distance=%d text=%d target=%f,%f,%f -> distanceSquared=%d timer=%d limit=%d "
                        "text=%d | displayOnMinimap 1 1; showHighlight 1%n",
                        &distance, &text, &x, &y, &z, &squared, &timer, &limit, &text2, &consumed) == 9 &&
            consumed == static_cast<int>(line.size())) {
            require(timer == 10000 && limit == 10000 && text2 == text, s.name + ": ctor +0xc / +0x10 / +0x14");
            require(squared == static_cast<int32_t>(static_cast<uint32_t>(distance / 100) *
                                                    static_cast<uint32_t>(distance / 100)),
                    s.name + ": ctor +8 is the int32 `muls` of distance / 100");
            s.distance = distance;
            s.text = text;
            s.target = {x, y, z};
        } else if (std::sscanf(row.line, "step %d pos=%f,%f,%f elapsed=%d -> %7s timer=%d | %n", &index, &x, &y, &z,
                               &elapsed, result, &timer, &consumed) == 7) {
            require(index == static_cast<int>(s.steps.size()), "original step order");
            s.steps.push_back({{x, y, z}, elapsed, result, timer, parseEvents(line.substr(consumed))});
        } else {
            throw std::runtime_error("unparsed original row: " + line);
        }
    }
}

void replay(const Scenario& s)
{
    require(!s.steps.empty(), s.name + ": original rows");
    RetailStayWithin condition(s.distance, s.text);
    require(condition.remainingMs() == 10000 && !condition.warningText() && !condition.timerText(),
            s.name + ": ctor state");

    RetailMissionConditions list;
    require(list.add(RetailStayWithin(s.distance, s.text), "marker"), s.name + ": added");
    RetailMissionConditionSlots slots(list);
    std::optional<std::string> warning; // MenuManager text 16 as the original left it
    const auto expectedWarning = "warn" + std::to_string(s.text);
    for (size_t i = 0; i < s.steps.size(); ++i) {
        const auto& step = s.steps[i];
        const auto where = s.name + " step " + std::to_string(i);
        if (step.effect.text16) warning = *step.effect.text16;
        require(!warning || *warning == expectedWarning, where + ": original warning text");
        const auto target = s.target;
        slots.setFrame({false, step.position, [target](std::string_view name) -> std::optional<RetailMissionTargetState> {
                            if (name != "marker") throw std::logic_error("unexpected target " + std::string(name));
                            RetailMissionTargetState value{};
                            value.position = target;
                            return value;
                        }});
        if (step.result == "abort") {
            require(step.effect.abort && step.timer >= retailMissionTimerTextLimitMs, where + ": original abort");
            requireThrows<std::runtime_error>([&] { condition.evaluate(step.position, s.target, step.elapsed); },
                                              stackGuard, where + ": evaluate");
            require(condition.remainingMs() == step.timer, where + ": +0xc before the abort");
            requireThrows<std::runtime_error>([&] { slots.evaluate(0, step.elapsed); }, stackGuard,
                                              where + ": slot evaluate");
            break;
        }
        require(!step.effect.abort && step.effect.text15, where + ": original text 15 set");
        const bool passes = condition.evaluate(step.position, s.target, step.elapsed);
        require(passes == (step.result == "1"), where + ": evaluate result");
        require(condition.remainingMs() == step.timer, where + ": +0xc timer " +
                                                           std::to_string(condition.remainingMs()) + " vs " +
                                                           std::to_string(step.timer));
        require(shownText(condition.timerText()) == *step.effect.text15,
                where + ": timer text '" + shownText(condition.timerText()) + "' vs '" + *step.effect.text15 + "'");
        require(condition.warningText() == (warning ? std::optional{s.text} : std::nullopt), where + ": warning");

        require(slots.evaluate(0, step.elapsed) == passes, where + ": slot evaluate");
        slots.beginDraw();
        slots.draw(0);
        require(shownText(slots.drawn().timerMs) == *step.effect.text15, where + ": slot timer text");
        require(slots.drawn().warningText == condition.warningText(), where + ": slot warning");
    }
}

void replayFormat(const FormatRow& row)
{
    const auto where = row.guard + " " + row.condition + " " + std::to_string(row.duration);
    const bool overflows = row.duration >= retailMissionTimerTextLimitMs;
    if (row.guard == "guard") {
        // The oracle's guard word has a non-zero low byte: every text of 8+ characters aborts.
        require((row.result == "abort") == overflows, where + ": original abort exactly from the limit");
        require(row.effect.abort == overflows && row.effect.text15, where + ": original events");
    } else {
        // guard0 (zero low byte) shows the NUL of an 8-character text overwriting a matching byte: the original
        // survives below 60000000 only with such a guard. The native port aborts from the limit regardless.
        require(row.guard == "guard0", where + ": guard");
        require((row.result == "abort") == (row.duration >= 60000000), where + ": guard0 abort");
    }
    if (overflows) {
        requireThrows<std::runtime_error>([&] { formatRetailMissionTimer(row.duration); }, stackGuard,
                                          where + ": formatRetailMissionTimer");
    } else {
        require(formatRetailMissionTimer(row.duration) == *row.effect.text15, where + ": text");
    }
    if (row.condition == "StayWithin") {
        // Outside the marker, elapsed 10000 - d puts d in +0xc.
        RetailStayWithin condition(375, 7);
        const std::array<float, 3> target{10, 20, 30}, outside{10, 20, 347};
        const auto elapsed = static_cast<int32_t>(10000u - static_cast<uint32_t>(row.duration));
        if (overflows) {
            requireThrows<std::runtime_error>([&] { condition.evaluate(outside, target, elapsed); }, stackGuard,
                                              where + ": StayWithin evaluate");
        } else {
            require(condition.evaluate(outside, target, elapsed) &&
                        shownText(condition.timerText()) == *row.effect.text15,
                    where + ": StayWithin evaluate");
        }
    } else if (row.condition == "BeQuick") {
        // RetailBeQuick reports +4 for the presentation to format (formatRetailMissionTimer throws above).
        RetailBeQuick quick(row.duration);
        require(quick.evaluate(16, false).timerMs == row.duration, where + ": BeQuick timer");
    } else {
        require(row.condition == "PhotographQuickly", where + ": condition");
        RetailPhotographQuickly photo(row.duration);
        require(photo.evaluate(16, false).timerMs == row.duration, where + ": PhotographQuickly timer");
    }
}
} // namespace

int main()
{
    try {
        parse();
        std::vector<std::string> names;
        for (const auto& s : scenarios) names.push_back(s.name);
        require(names == std::vector<std::string>{"grace", "expire", "still", "backwards", "wrap", "wrapmax", "limit",
                                                  "radiuswrap", "saturate", "zero", "negative"},
                "original scenarios");
        require(formats.size() == 30, "original format rows");
        for (const auto& s : scenarios) replay(s);
        for (const auto& row : formats) replayFormat(row);
        // The original evaluates never format a negative timer (BeQuick / PhotographQuickly test > 0 first,
        // StayWithin stores max(0, +0xc)).
        requireThrows<std::logic_error>([] { formatRetailMissionTimer(-1); }, "format only a timer >= 0",
                                        "negative timer");
        require(formatRetailMissionTimer(0) == "00:00:0" && formatRetailMissionTimer(5999999) == "99:59:9",
                "timer text range");
        std::cout << "retail_mission_stay_within: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "retail_mission_stay_within: " << error.what() << '\n';
        return 1;
    }
}
