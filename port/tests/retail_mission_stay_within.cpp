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
//
// OG-321 (port/build/reviews/OG-321/work/og321_oracle.py regenerates the .inc; the OG-310 rows are unchanged):
//   - "vehicle": MissionConditionStayWithin::evaluate 0x338232..0x338294 reads PlayerTest +0xf0 and, with bit 10
//     set, (+4) vt+0xbc getVehicle; a Vehicle -> vt+0x1c getVehicle and its vt+0x30 position, else the Player's
//     (+4) vt+0x30. Replayed on retailStayWithinPlayerPosition / RetailMissionConditions::bindPlayer (the reads
//     in order, the position used) with the frame's playerPosition a far point the bound list must not use.
//   - "timer <kind> <scenario>": MissionConditionBeQuick::evaluate 0x336af9, PhotographQuickly 0x3373d1 and
//     SetUsUpTheBomb 0x337b65 (+ ctor 0x337bc9, Vehicle::explode): +4 is formatted before the subtraction
//     (sprintf 0x336b6e / 0x33743c), stored, then the guard aborts; RetailBeQuick / RetailPhotographQuickly /
//     RetailSetUsUpTheBomb throw there with +4 already stored.
#include "retail_hud.h"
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
    int explodes = 0; // OG-321: Vehicle::explode (SetUsUpTheBomb)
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
        } else if (event == "explode") {
            ++effect.explodes;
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

// OG-321: one "vehicle" step (the StayWithin position source).
struct VehicleStep {
    uint32_t flags;
    bool vehicle;
    std::array<float, 3> position, vehiclePosition;
    int32_t elapsed;
    std::string result;
    int32_t timer;
    std::string reads;
    Effect effect;
};
// OG-321: one "timer <kind> <scenario>" step.
struct TimerStep {
    int32_t elapsed;
    std::string result;
    int32_t remaining;
    Effect effect;
};
struct TimerScenario {
    std::string kind, name;
    int32_t duration = 0;
    std::vector<TimerStep> steps;
};

std::vector<Scenario> scenarios;
std::vector<FormatRow> formats;
std::vector<VehicleStep> vehicleSteps;
std::vector<TimerScenario> timers;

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
        if (section == "vehicle") {
            unsigned flags = 0;
            int index = 0, vehicle = 0, elapsed = 0, timer = 0;
            float x = 0, y = 0, z = 0, vx = 0, vy = 0, vz = 0;
            char result[8] = {}, reads[96] = {};
            if (line.rfind("construct ", 0) == 0) {
                require(line == "construct distance=375 text=7 target=10.0,20.0,30.0 -> distanceSquared=9 timer=10000 "
                                "limit=10000 text=7 | displayOnMinimap 1 1; showHighlight 1",
                        "vehicle construct row");
                continue;
            }
            require(std::sscanf(row.line,
                                "step %d flags=%x vehicle=%d pos=%f,%f,%f vehiclepos=%f,%f,%f elapsed=%d -> %7s "
                                "timer=%d reads=%95[^|]| %n",
                                &index, &flags, &vehicle, &x, &y, &z, &vx, &vy, &vz, &elapsed, result, &timer, reads,
                                &consumed) == 13,
                    "vehicle row: " + line);
            std::string readList = reads;
            while (!readList.empty() && readList.back() == ' ') readList.pop_back();
            require(index == static_cast<int>(vehicleSteps.size()), "vehicle step order");
            vehicleSteps.push_back({flags, vehicle != 0, {x, y, z}, {vx, vy, vz}, elapsed, result, timer, readList,
                                    parseEvents(line.substr(consumed))});
            continue;
        }
        if (section.rfind("timer ", 0) == 0) {
            char kind[32] = {}, name[16] = {};
            require(std::sscanf(row.section, "timer %31s %15s", kind, name) == 2, "timer section: " + section);
            if (timers.empty() || timers.back().kind != kind || timers.back().name != name)
                timers.push_back({kind, name});
            auto& t = timers.back();
            int duration = 0, remaining = 0, index = 0, elapsed = 0;
            char result[8] = {};
            if (std::sscanf(row.line, "construct duration=%d -> remaining=%d%n", &duration, &remaining, &consumed) ==
                    2 &&
                consumed == static_cast<int>(line.size())) {
                require(remaining == duration, section + ": ctor +4");
                t.duration = duration;
            } else {
                require(std::sscanf(row.line, "step %d elapsed=%d -> %7s remaining=%d |%n", &index, &elapsed, result,
                                    &remaining, &consumed) == 4,
                        "timer row: " + line);
                require(index == static_cast<int>(t.steps.size()), section + ": step order");
                const auto events =
                    consumed < static_cast<int>(line.size()) ? line.substr(consumed + 1) : std::string();
                t.steps.push_back({elapsed, result, remaining, parseEvents(events)});
            }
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
        // OG-321: RetailBeQuick::evaluate formats +4 at 0x336b6e and aborts from the limit itself.
        RetailBeQuick quick(row.duration);
        if (overflows) {
            requireThrows<std::runtime_error>([&] { quick.evaluate(16, false); }, stackGuard,
                                              where + ": BeQuick evaluate");
        } else {
            require(quick.evaluate(16, false).timerMs == row.duration, where + ": BeQuick timer");
        }
    } else {
        require(row.condition == "PhotographQuickly", where + ": condition");
        RetailPhotographQuickly photo(row.duration);
        if (overflows) {
            requireThrows<std::runtime_error>([&] { photo.evaluate(16, false); }, stackGuard,
                                              where + ": PhotographQuickly evaluate");
        } else {
            require(photo.evaluate(16, false).timerMs == row.duration, where + ": PhotographQuickly timer");
        }
    }
}
// OG-321: PlayerTest as the original StayWithin::evaluate reads it, logging each read in the oracle's words.
struct Player final : RetailMissionPlayer {
    uint32_t flags = 0;
    bool vehicle = false;
    std::array<float, 3> position{}, vehiclePosition{};
    std::vector<std::string> reads;
    uint32_t playerFlags240() override { return reads.push_back("+0xf0"), flags; }
    bool playerHasVehicle() override { return reads.push_back("vt+0xbc"), vehicle; }
    std::array<float, 3> playerVehiclePosition() override
    {
        reads.push_back("vt+0x1c");
        if (!vehicle) throw std::logic_error("getVehicle NULL dereferenced");
        reads.push_back("vehicle vt+0x30");
        return vehiclePosition;
    }
    std::array<float, 3> playerPosition() override { return reads.push_back("player vt+0x30"), position; }
    std::string take()
    {
        std::string joined;
        for (const auto& read : reads) joined += (joined.empty() ? "" : ",") + read;
        reads.clear();
        return joined;
    }
};

RetailMissionTargetLookup markerAt(std::array<float, 3> target)
{
    return [target](std::string_view name) -> std::optional<RetailMissionTargetState> {
        if (name != "marker") throw std::logic_error("unexpected target " + std::string(name));
        RetailMissionTargetState value{};
        value.position = target;
        return value;
    };
}

void replayVehicle()
{
    require(vehicleSteps.size() == 6, "original vehicle steps");
    const std::array<float, 3> target{10, 20, 30};
    // The frame's position (the caller's) is far outside: a bound list must read the Player itself.
    const std::array<float, 3> far{1e6f, 0, 0};
    Player direct, listed;
    RetailStayWithin condition(375, 7);
    RetailMissionConditions list;
    list.bindPlayer(&listed);
    require(list.boundPlayer() == &listed, "bound player");
    require(list.add(RetailStayWithin(375, 7), "marker"), "vehicle: added");
    RetailMissionConditionSlots slots(list);
    slots.setFrame({false, far, markerAt(target)});
    for (size_t i = 0; i < vehicleSteps.size(); ++i) {
        const auto& step = vehicleSteps[i];
        const auto where = "vehicle step " + std::to_string(i);
        require(!step.effect.abort && step.effect.text15, where + ": original text 15 set");
        for (Player* player : {&direct, &listed}) {
            player->flags = step.flags;
            player->vehicle = step.vehicle;
            player->position = step.position;
            player->vehiclePosition = step.vehiclePosition;
        }
        const auto position = retailStayWithinPlayerPosition(direct);
        const auto reads = direct.take();
        require(reads == step.reads, where + ": reads '" + reads + "' vs '" + step.reads + "'");
        require(position == (step.reads.find("vehicle") != std::string::npos ? step.vehiclePosition : step.position),
                where + ": the position the original read");
        const bool passes = condition.evaluate(position, target, step.elapsed);
        require(passes == (step.result == "1"), where + ": evaluate result");
        require(condition.remainingMs() == step.timer, where + ": +0xc timer");
        require(shownText(condition.timerText()) == *step.effect.text15, where + ": timer text");

        require(slots.evaluate(0, step.elapsed) == passes, where + ": bound slot evaluate");
        require(listed.take() == step.reads, where + ": bound list reads");
        slots.beginDraw();
        slots.draw(0);
        require(shownText(slots.drawn().timerMs) == *step.effect.text15, where + ": bound slot timer text");
    }
    // Unbound, the list evaluates the caller's position (the city playback's frame): far is outside.
    RetailMissionConditions unbound;
    require(unbound.add(RetailStayWithin(375, 7), "marker"), "unbound: added");
    RetailMissionConditionUpdate shown;
    require(unbound.evaluate(0, 1000, false, far, markerAt(target), shown) && shown.timerMs == 9000 &&
                shown.warningText == 7,
            "unbound: the caller's position");
}

// OG-646: MissionConditionStayBetween::evaluate's Player reads (0x337dda..0x337e04): getVehicle (vt+0x1c) without a +0xf0
// test, then the Vehicle's GetPosition or the Player's. The Player above logs getVehicle's NULL test as vt+0xbc.
void verifyStayBetweenPlayer()
{
    struct Gauge final : RetailSpyGaugeHud {
        void showSpyGauge(bool) override {}
        void useSpyBGInSpyGauge() override {}
        void useDriveBadBGInSpyGauge() override {}
        void useDriveWellBGInSpyGauge() override {}
        void setSpyGaugePercentage(float value) override { shown = value; }
        const RetailHudSpyGauge& spyGaugeComponent() const override { throw std::logic_error("no SpyGauge is drawn"); }
        float shown = -1;
    } hud;
    Player listed;
    listed.position = {600, 0, 0};
    listed.vehiclePosition = {0, 1100, 0};
    RetailMissionConditions list;
    list.bindSpyGauge(&hud);
    list.bindPlayer(&listed);
    require(list.add(RetailStayBetween{2100, 100}, "marker"), "StayBetween: added");
    RetailMissionConditionSlots slots(list);
    slots.setFrame({false, {1e6f, 0, 0}, markerAt({0, 0, 0})}); // the caller's position is far outside
    const auto shows = [&](uint32_t flags, bool vehicle, float percentage, const char* reads) {
        listed.flags = flags;
        listed.vehicle = vehicle;
        require(slots.evaluate(0, 16) && hud.shown == percentage, std::string("StayBetween: the gauge after ") + reads);
        const auto made = listed.take();
        require(made == reads, "StayBetween: reads '" + made + "'");
    };
    shows(0x400, true, 0.5f, "vt+0xbc,vt+0x1c,vehicle vt+0x30");
    shows(0, true, 0.5f, "vt+0xbc,vt+0x1c,vehicle vt+0x30"); // no +0xf0 test, unlike StayWithin
    shows(0x400, false, 0.25f, "vt+0xbc,player vt+0x30");
}

void replayTimer(const TimerScenario& t)
{
    const auto where = "timer " + t.kind + " " + t.name;
    require(!t.steps.empty(), where + ": original rows");
    int explodes = 0, listExplodes = 0;
    std::optional<RetailBeQuick> quick;
    std::optional<RetailPhotographQuickly> photo;
    std::optional<RetailSetUsUpTheBomb> bomb;
    RetailMissionConditions list;
    if (t.kind == "BeQuick") {
        quick.emplace(t.duration);
        require(list.add(RetailBeQuick(t.duration)), where + ": added");
    } else if (t.kind == "PhotographQuickly") {
        photo.emplace(t.duration);
        require(list.add(RetailPhotographQuickly(t.duration), "marker"), where + ": added");
    } else {
        require(t.kind == "SetUsUpTheBomb", where + ": kind");
        bomb.emplace(t.duration, [&explodes] { ++explodes; });
        require(list.add(RetailSetUsUpTheBomb(t.duration, [&listExplodes] { ++listExplodes; })), where + ": added");
    }
    RetailMissionConditionSlots slots(list);
    // The target is not photographed (the oracle's target vt+0x68 answers 0).
    slots.setFrame({false, {}, markerAt({})});
    const auto evaluate = [&](int32_t elapsed) {
        if (quick) return quick->evaluate(elapsed, false);
        if (photo) return photo->evaluate(elapsed, false);
        return bomb->evaluate(elapsed, false);
    };
    const auto remaining = [&] {
        return quick ? quick->remainingMs() : photo ? photo->remainingMs() : bomb->beQuick().remainingMs();
    };
    for (size_t i = 0; i < t.steps.size(); ++i) {
        const auto& step = t.steps[i];
        const auto stepWhere = where + " step " + std::to_string(i);
        if (step.result == "abort") {
            require(step.effect.abort && step.effect.text15 && step.effect.text15->size() >= 8,
                    stepWhere + ": original abort on an 8-character text");
            requireThrows<std::runtime_error>([&] { evaluate(step.elapsed); }, stackGuard, stepWhere + ": evaluate");
            require(remaining() == step.remaining, stepWhere + ": +4 stored before the abort");
            requireThrows<std::runtime_error>([&] { slots.evaluate(0, step.elapsed); }, stackGuard,
                                              stepWhere + ": slot evaluate");
            require(explodes == 0 && listExplodes == 0, stepWhere + ": no Vehicle::explode");
            require(i + 1 == t.steps.size(), stepWhere + ": the abort ends the trace");
            break;
        }
        require(!step.effect.abort, stepWhere + ": original events");
        const int explodesBefore = explodes, listBefore = listExplodes;
        const auto state = evaluate(step.elapsed);
        require(state.passes == (step.result == "1"), stepWhere + ": result");
        require(remaining() == step.remaining,
                stepWhere + ": +4 " + std::to_string(remaining()) + " vs " + std::to_string(step.remaining));
        // text 15: the formatted timer, or NULL / untouched (PhotographQuickly's +4 <= 0 path sets nothing).
        const auto text = step.effect.text15.value_or(std::string());
        require(shownText(state.timerMs) == text, stepWhere + ": timer text");
        require(explodes - explodesBefore == step.effect.explodes, stepWhere + ": Vehicle::explode");
        require(slots.evaluate(0, step.elapsed) == state.passes, stepWhere + ": slot evaluate");
        require(listExplodes - listBefore == step.effect.explodes, stepWhere + ": slot Vehicle::explode");
        slots.beginDraw();
        slots.draw(0);
        require(shownText(slots.drawn().timerMs) == text, stepWhere + ": slot timer text");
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
        replayVehicle();
        verifyStayBetweenPlayer();
        std::vector<std::string> timerNames;
        for (const auto& t : timers) timerNames.push_back(t.kind + " " + t.name);
        require(timerNames == std::vector<std::string>{"BeQuick limit", "BeQuick before", "BeQuick expire",
                                                       "PhotographQuickly limit", "PhotographQuickly before",
                                                       "PhotographQuickly expire", "SetUsUpTheBomb limit",
                                                       "SetUsUpTheBomb before", "SetUsUpTheBomb expire"},
                "original timer scenarios");
        for (const auto& t : timers) replayTimer(t);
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
