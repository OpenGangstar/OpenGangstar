// OG-242: CHudManager +152 SpyGauge (retail_hud.h RetailHudSpyGauge, RetailHud's RetailSpyGaugeHud) and the
// mission conditions that drive it (retail_mission.h: MissionConditionDriveWell slots and StayBetween bound
// through RetailMissionConditions::bindSpyGauge).
//
// The traces (world_host_spy_gauge_original.inc) are the original libsanangeles.so code executed under
// unicorn by port/build/reviews/OG-242/work/og242_oracle.py:
//   gauge    SpyGauge ctor 0x32ba30 / Gauge ctor, Gauge::setPercentage 0x327f90, useDriveWellBG 0x32b904,
//            useDriveBadBG 0x32b90c, useSpyBG 0x32b914 and SpyGauge::draw2d 0x32b960 (with / without a
//            PlayerTest, visible, blinking): replayed on a RetailHudSpyGauge (without assets: its Gauge
//            ctor reads only frame 140's first module width, which the trace records);
//   session  the real CHudManager: showSpyGauge 0x323840 (both IHud flag words, bit 25), the three
//            background calls, show / hide / walking / driving and +152 setPercentage / draw2d: replayed
//            on RetailHud over the retail huds.bsprite (--assets);
//   stay     MissionConditionStayBetween ctor 0x337eb4 / evaluate 0x337db8 / onEvent 0x337d5c / dtor
//            0x338110 against that CHudManager: the spy-gauge calls, evaluate results and the gauge state,
//            replayed through RetailMissionConditions bound to RetailHud (--assets) and to a recorder.
// OG-264: MissionConditionProtectCar ctor 0x337718 (useDriveBadBGInSpyGauge 0x323820) and dtors 0x3378dc /
// 0x3378a0 (useSpyBGInSpyGauge 0x323810), from the disassembly (no oracle trace): the calls and their order
// against the ninth-condition capacity test; RetailMissionConditions::wouldFail makes no CHudManager call.
// Explicit boundaries: opcode 72 (MissionConditionDriveWell), a StayBetween or a ProtectCar without a bound
// CHudManager is unbound and registers nothing; wouldFail rejects a DriveWell slot.
#include "retail_hud.h"
#include "retail_mission.h"
#include "retail_script_vm.h"

#include "IFileStream.h"
#include "filesystem.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OriginalPaint {
    int32_t frame, x, y, flags;
    bool tinted;
    uint32_t color;
};
struct OriginalSpyGaugeCtor {
    int32_t frame, width, left, right, hide, fill, overlay, driveWell, driveBad, spy;
    uint32_t flags;
};
struct OriginalSpyGaugeStep {
    const char* op;
    uint32_t arg;
    int32_t right, fill;
    uint32_t flags;
    std::vector<OriginalPaint> paints;
};
struct OriginalSpySessionStep {
    const char* op;
    uint32_t arg, walkFlags, driveFlags;
    bool driving;
    uint32_t flags;
    int32_t right, fill;
    std::vector<OriginalPaint> paints;
};
struct OriginalStayCall {
    const char* name;
    int64_t arg;
};
struct OriginalStayStep {
    const char* op;
    std::array<uint32_t, 3> player, target;
    int32_t dead;
    std::array<int32_t, 3> event; // type, kind, the object is the target
    int32_t ret;                  // -1: not an evaluate
    std::vector<OriginalStayCall> calls;
    int32_t removed;
    uint32_t spyFlags;
    int32_t right, fill;
    uint32_t walkFlags, driveFlags;
};
struct OriginalStayRun {
    uint32_t maximum, minimum;
    std::vector<OriginalStayStep> steps;
};
#include "world_host_spy_gauge_original.inc"

// OG-141: Radio::show 0x32a661 (the driving show's bit 24 shows CHudManager +0x6c) reads the SoundManager +0x38 /
// +0x34 words through the RetailHud's bound RetailHudInput; this session touches nothing else of it.
struct SoundOnlyInput final : RetailHudInput {
    [[noreturn]] static void unreached(const char* call) { throw std::logic_error(std::string(call) + " is not scripted"); }
    int32_t touchInitiatedIn(const std::array<float, 4>&) override { unreached("getTouchIDInitiatedInRegion"); }
    int32_t touchIn(const std::array<float, 4>&) override { unreached("getTouchIDInRegion"); }
    int32_t swipeDirection(int32_t) override { unreached("getSwipeDirection"); }
    void clearTouchPoint(int32_t) override { unreached("clearTouchPoint"); }
    void raiseVirtualButton(int32_t, int32_t) override { unreached("EventManager::raise"); }
    uint32_t soundFlags() override { return 0; }
    int32_t radioStation() override { return 0; }
    void lastRadioStation() override { unreached("lastRadioStation"); }
    void nextRadioStation() override { unreached("nextRadioStation"); }
};

int checks = 0;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

float bitsFloat(uint32_t bits)
{
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

uint32_t floatBits(float value)
{
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

std::string show(const RetailHudDrawList& draws)
{
    std::string out;
    for (const auto& c : draws)
        out += " [" + std::to_string(c.frame) + " " + std::to_string(c.x) + " " + std::to_string(c.y) +
               (c.tinted ? " tinted" : "") + "]";
    return out;
}

void expectPaints(const std::string& where, const RetailHudDrawList& draws, const std::vector<OriginalPaint>& want)
{
    bool same = draws.size() == want.size();
    for (size_t i = 0; same && i < draws.size(); ++i) {
        const auto& c = draws[i];
        const auto& w = want[i];
        same = c.op == RetailHudCommand::Op::paintFrame && c.frame == w.frame && c.x == w.x && c.y == w.y &&
               c.flags == w.flags && c.tinted == w.tinted && !c.transformed &&
               c.clip == std::array<int32_t, 4>{0, 0, -1, -1} &&
               (!w.tinted || c.color == std::array<uint32_t, 4>{w.color, w.color, w.color, w.color});
    }
    require(same, where + ": SpyGauge::draw2d differs (native" + show(draws) + ", original " +
                      std::to_string(want.size()) + " paints)");
}

void expectCtor(const std::string& where, const RetailHudSpyGauge& gauge, const OriginalSpyGaugeCtor& c)
{
    require(gauge.frame == c.frame && gauge.fillWidth == c.width && gauge.fillLeft == c.left &&
                gauge.fillRight == c.right && gauge.hideFill == (c.hide != 0) && gauge.fillFrame == c.fill &&
                gauge.overlayFrame == c.overlay && gauge.driveWellFrame == c.driveWell &&
                gauge.driveBadFrame == c.driveBad && gauge.spyFrame == c.spy && gauge.flags == c.flags,
            where + ": SpyGauge ctor 0x32ba30 fields differ");
    ++checks;
}

// A sprite whose frame 140 has huds.bsprite's first-module width: all the Gauge ctor reads.
RetailSprite gaugeSprite(int32_t width)
{
    RetailSprite sprite;
    sprite.modules.push_back({0, 0, 0, static_cast<uint16_t>(width), 16});
    sprite.parts.push_back({0, 0, 0, 0, 0});
    sprite.frames.resize(141);
    return sprite;
}

// ---------------------------------------------------------------- gauge trace (no assets)
void replayGauge(RetailHudSpyGauge& gauge)
{
    expectCtor("gauge", gauge, originalSpyGaugeCtor);
    bool player = true;
    for (size_t i = 0; i < originalSpyGaugeSteps.size(); ++i) {
        const auto& s = originalSpyGaugeSteps[i];
        const std::string op = s.op, where = "gauge step " + std::to_string(i) + " " + op;
        RetailHudDrawList draws;
        if (op == "percent") gauge.setPercentage(bitsFloat(s.arg));
        else if (op == "visible") s.arg ? gauge.show() : gauge.hide();
        else if (op == "blink") {
            gauge.flags |= 16;
            gauge.blinkTimer = 0x100;
        } else if (op == "player") player = s.arg != 0;
        else if (op == "driveWell") gauge.useDriveWellBG();
        else if (op == "driveBad") gauge.useDriveBadBG();
        else if (op == "spy") gauge.useSpyBG();
        else if (op == "draw") gauge.draw2d(player, draws);
        else throw std::logic_error("unknown gauge op " + op);
        require(gauge.fillRight == s.right && gauge.fillFrame == s.fill && gauge.flags == s.flags,
                where + ": fillRight " + std::to_string(gauge.fillRight) + " / " + std::to_string(s.right) +
                    ", fillFrame " + std::to_string(gauge.fillFrame) + " / " + std::to_string(s.fill));
        expectPaints(where, draws, s.paints);
        ++checks;
    }
}

void gaugeTrace()
{
    const auto sprite = gaugeSprite(originalSpyGaugeCtor.width);
    RetailHudSpyGauge gauge(sprite, 140, 141, 143, 109, 177);
    replayGauge(gauge);
    // SpyGauge::update 0x32b901 is empty.
    const auto before = gauge.fillRight;
    gauge.update(1000.0);
    require(gauge.fillRight == before && gauge.flags == 25u, "SpyGauge::update changed the gauge");
    std::cout << "world_host_spy_gauge: SpyGauge trace (" << originalSpyGaugeSteps.size() << " steps) matches\n";
}

// ---------------------------------------------------------------- StayBetween
// A CHudManager spy-gauge surface that records the calls the condition objects make and forwards them to
// `target` (the RetailHud with assets, else the gauge-only Fake below).
struct Recorder final : RetailSpyGaugeHud {
    explicit Recorder(RetailSpyGaugeHud& hud) : target(hud) {}
    RetailSpyGaugeHud& target;
    std::vector<std::pair<std::string, int64_t>> calls;
    void showSpyGauge(bool show) override
    {
        calls.emplace_back("showSpyGauge", show ? 1 : 0);
        target.showSpyGauge(show);
    }
    void useSpyBGInSpyGauge() override
    {
        calls.emplace_back("useSpyBG", 0);
        target.useSpyBGInSpyGauge();
    }
    void useDriveBadBGInSpyGauge() override
    {
        calls.emplace_back("useDriveBadBG", 0);
        target.useDriveBadBGInSpyGauge();
    }
    void useDriveWellBGInSpyGauge() override
    {
        calls.emplace_back("useDriveWellBG", 0);
        target.useDriveWellBGInSpyGauge();
    }
    void setSpyGaugePercentage(float value) override
    {
        calls.emplace_back("setPercentage", floatBits(value));
        target.setSpyGaugePercentage(value);
    }
    const RetailHudSpyGauge& spyGaugeComponent() const override { return target.spyGaugeComponent(); }
};

// The gauge-only CHudManager without assets: the RetailHudSpyGauge and no IHud flag words.
struct Fake final : RetailSpyGaugeHud {
    RetailSprite sprite = gaugeSprite(originalSpyGaugeCtor.width);
    RetailHudSpyGauge gauge{sprite, 140, 141, 143, 109, 177};
    void showSpyGauge(bool show) override { show ? gauge.show() : gauge.hide(); }
    void useSpyBGInSpyGauge() override { gauge.useSpyBG(); }
    void useDriveBadBGInSpyGauge() override { gauge.useDriveBadBG(); }
    void useDriveWellBGInSpyGauge() override { gauge.useDriveWellBG(); }
    void setSpyGaugePercentage(float value) override { gauge.setPercentage(value); }
    const RetailHudSpyGauge& spyGaugeComponent() const override { return gauge; }
};

// The original runs: one MissionConditionStayBetween object per run, through RetailMissionConditions
// (add = ctor, evaluate, targetRemoved = onEvent(16, 9, target), destroy = dtor). The event dispatch to
// targetRemoved is the caller's (CityPlayback); only a type-16 kind-9 event naming the target sets +0x14.
void replayStay(const char* label, RetailSpyGaugeHud& hud, const RetailHud* flags)
{
    Recorder recorder(hud);
    RetailMissionConditions conditions;
    conditions.bindSpyGauge(&recorder);
    size_t steps = 0;
    for (const auto& run : originalStayRuns) {
        std::array<float, 3> player{}, target{};
        bool dead = false;
        const RetailMissionTargetLookup lookup = [&](std::string_view name) -> std::optional<RetailMissionTargetState> {
            if (name != "target") return std::nullopt;
            return RetailMissionTargetState{target, dead};
        };
        for (const auto& s : run.steps) {
            const std::string op = s.op, where = std::string(label) + " stay step " + std::to_string(steps) + " " + op;
            recorder.calls.clear();
            for (size_t i = 0; i < 3; ++i) {
                player[i] = bitsFloat(s.player[i]);
                target[i] = bitsFloat(s.target[i]);
            }
            dead = s.dead != 0;
            std::optional<bool> passed;
            RetailMissionConditionUpdate presentation;
            if (op == "ctor") {
                const auto maximum = bitsFloat(run.maximum), minimum = bitsFloat(run.minimum);
                require(float(int32_t(maximum)) == maximum && float(int32_t(minimum)) == minimum,
                        where + ": the trace distances are whole centimetres");
                require(conditions.add(RetailStayBetween{int32_t(maximum), int32_t(minimum)}, "target"),
                        where + ": add");
            } else if (op == "eval") {
                passed = conditions.evaluate(0, 16, false, player, lookup, presentation);
            } else if (op == "event") {
                if (s.event[0] == 16 && s.event[1] == 9 && s.event[2]) conditions.targetRemoved("target");
            } else if (op == "dtor") {
                conditions.destroy(0);
                conditions.clear(); // the list drops the deleted entry; no second destructor call
            } else {
                throw std::logic_error("unknown stay op " + op);
            }
            std::vector<std::pair<std::string, int64_t>> want;
            for (const auto& call : s.calls) {
                const std::string name = call.name;
                if (name == "useSpyBG" || name == "showSpyGauge" || name == "setPercentage")
                    want.emplace_back(name, call.arg);
            }
            require(recorder.calls == want, where + ": CHudManager spy-gauge calls differ");
            if (s.ret >= 0) require(passed && *passed == (s.ret != 0), where + ": evaluate result");
            const auto& gauge = hud.spyGaugeComponent();
            require(gauge.flags == s.spyFlags && gauge.fillRight == s.right && gauge.fillFrame == s.fill,
                    where + ": SpyGauge state");
            if (flags)
                require(flags->walkingFlags() == s.walkFlags && flags->drivingFlags() == s.driveFlags,
                        where + ": IHud flag words");
            ++steps;
            ++checks;
        }
    }
    std::cout << "world_host_spy_gauge: " << label << " MissionConditionStayBetween trace (" << steps
              << " steps) matches\n";
}

// A Vehicle the DriveWell slots read: full health, standing, all wheels down.
class Car final : public RetailDriveWellVehicle {
public:
    int32_t health() override { return 1000; }
    uint8_t flags511() override { return 0; }
    void setFlags511(uint8_t) override {}
    float speedKmh() override { return 0; }
    std::array<bool, 4> wheelContacts() override { return {true, true, true, true}; }
    float skid() override { return 0; }
};

std::string unboundError(const std::function<void()>& call)
{
    try {
        call();
    } catch (const RetailScriptError& error) {
        return error.what();
    }
    return {};
}

// Unbound (OG-264: no presentation-only path): the StayBetween and ProtectCar ctors, a StayBetween evaluate
// and the destructors need the CHudManager and throw "unbound host"; nothing is registered.
void stayUnbound()
{
    RetailMissionConditions conditions;
    const auto stay = unboundError([&] { conditions.add(RetailStayBetween{2000, 200}, "target"); });
    require(stay.find("unbound host: CHudManager +152 SpyGauge (MissionConditionStayBetween ctor 0x00337eb5)") == 0 &&
                conditions.size() == 0,
            "an unbound StayBetween was not rejected: " + stay);
    const auto car = unboundError([&] { conditions.add(RetailProtectionTarget::vehicle, "car", 9); });
    require(car.find("unbound host: CHudManager::useDriveBadBGInSpyGauge 0x00323821") == 0 && conditions.size() == 0,
            "an unbound ProtectCar was not rejected: " + car);
    // ProtectNPC 0x337914 makes no CHudManager call.
    require(conditions.add(RetailProtectionTarget::character, "npc", 7) && conditions.size() == 1,
            "ProtectNPC needs no CHudManager");
    conditions.clear();
    // A list unbound after its StayBetween was added: evaluate's setPercentage and the dtor are unbound.
    Fake hud;
    conditions.bindSpyGauge(&hud);
    require(conditions.add(RetailStayBetween{2000, 200}, "target"), "add");
    conditions.bindSpyGauge(nullptr);
    const auto before = hud.gauge.fillRight;
    const RetailMissionTargetLookup lookup = [](std::string_view) {
        return std::optional<RetailMissionTargetState>{RetailMissionTargetState{{1100, 0, 0}}};
    };
    RetailMissionConditionUpdate presentation;
    require(unboundError([&] { conditions.evaluate(0, 16, false, {0, 0, 0}, lookup, presentation); })
                    .find("unbound host: CHudManager +152 Gauge::setPercentage 0x00327f91") == 0,
            "an unbound StayBetween evaluate was not rejected");
    require(unboundError([&] { conditions.destroy(0); }).find("unbound host: CHudManager::showSpyGauge 0x00323841") == 0,
            "an unbound ~MissionConditionStayBetween was not rejected");
    require(hud.gauge.isVisible() && hud.gauge.fillRight == before, "the unbound calls reached no gauge");
    checks += 5;
}

// OG-264: MissionConditionProtectCar(Vehicle*, int) 0x337718 stores +4 / +8, then
// Application::GetInstance()->GetHudManager()->useDriveBadBGInSpyGauge() 0x323820; ~MissionConditionProtectCar
// 0x3378dc (D0 0x3378a0) calls useSpyBGInSpyGauge 0x323810. evaluate 0x3376b8 and draw 0x3376e0 make no HUD
// call; MissionConditionProtectNPC (ctor 0x337914, dtor 0x337b04) makes none. A ninth ProtectCar is
// constructed (its ctor runs) and dropped without its destructor.
void protectCar()
{
    Fake hud;
    Recorder recorder(hud);
    RetailMissionConditions conditions;
    conditions.bindSpyGauge(&recorder);
    using Calls = std::vector<std::pair<std::string, int64_t>>;
    require(conditions.add(RetailProtectionTarget::vehicle, "car", 9), "add ProtectCar");
    require(recorder.calls == Calls{{"useDriveBadBG", 0}} && hud.gauge.fillFrame == 177 && !hud.gauge.isVisible(),
            "MissionConditionProtectCar ctor 0x337718: useDriveBadBGInSpyGauge only (the gauge stays hidden)");
    recorder.calls.clear();
    const RetailMissionTargetLookup lookup = [](std::string_view name) -> std::optional<RetailMissionTargetState> {
        if (name != "car") return std::nullopt;
        return RetailMissionTargetState{{}, true, false};
    };
    RetailMissionConditionUpdate presentation;
    require(conditions.evaluate(0, 16, false, {}, lookup, presentation) && recorder.calls.empty(),
            "MissionConditionProtectCar::evaluate 0x3376b8 makes no CHudManager call");
    require(conditions.add(RetailProtectionTarget::character, "npc", 7) && recorder.calls.empty(),
            "MissionConditionProtectNPC ctor 0x337914 makes no CHudManager call");
    for (int i = 0; i < 6; ++i) require(conditions.add(RetailBeQuick(1000)), "fill the Mission slots");
    hud.gauge.useSpyBG();
    require(!conditions.add(RetailProtectionTarget::vehicle, "car", 10) && conditions.size() == 8 &&
                recorder.calls == Calls{{"useDriveBadBG", 0}} && hud.gauge.fillFrame == 177,
            "a ninth ProtectCar runs its ctor and is dropped");
    recorder.calls.clear();
    conditions.destroy(1); // ProtectNPC
    require(recorder.calls.empty(), "~MissionConditionProtectNPC 0x337b04 makes no CHudManager call");
    conditions.destroy(0);
    require(recorder.calls == Calls{{"useSpyBG", 0}} && hud.gauge.fillFrame == 141,
            "~MissionConditionProtectCar 0x3378dc: useSpyBGInSpyGauge");
    recorder.calls.clear();
    conditions.clear();
    require(recorder.calls.empty() && conditions.size() == 0, "clear runs no second destructor");
    checks += 7;
}

// OG-264: wouldFail evaluates copies (no elapsed time) and calls no CHudManager: production's speculative
// checks read the live list instead of updating a copy that shares the binding.
void wouldFail()
{
    Fake hud;
    Recorder recorder(hud);
    RetailMissionConditions conditions;
    conditions.bindSpyGauge(&recorder);
    require(conditions.add(RetailBeQuick(500)) && conditions.add(RetailStayBetween{2000, 200}, "target") &&
                conditions.add(RetailProtectionTarget::vehicle, "car", 9) &&
                conditions.add(RetailStayWithin(5000, 77), "target", 4),
            "add");
    recorder.calls.clear();
    std::array<float, 3> target{1100, 0, 0};
    bool exploded = false;
    const RetailMissionTargetLookup lookup = [&](std::string_view name) -> std::optional<RetailMissionTargetState> {
        if (name == "target") return RetailMissionTargetState{target};
        if (name == "car") return RetailMissionTargetState{{}, true, exploded};
        return std::nullopt;
    };
    const auto before = hud.gauge.fillRight;
    require(!conditions.wouldFail(false, {0, 0, 0}, lookup) && recorder.calls.empty() && hud.gauge.fillRight == before,
            "wouldFail: every condition passes, no Gauge::setPercentage");
    exploded = true;
    require(conditions.wouldFail(false, {0, 0, 0}, lookup) == 9 && recorder.calls.empty() && conditions.size() == 4,
            "wouldFail: the exploded ProtectCar's cause, the list kept");
    exploded = false;
    target = {0, 0, 2001};
    require(conditions.wouldFail(false, {0, 0, 0}, lookup) == -1 && recorder.calls.empty() && hud.gauge.isVisible(),
            "wouldFail: the StayBetween beyond its maximum, no destructor");
    Car car;
    RetailWantedState wanted;
    conditions.clear();
    conditions.add(RetailDriveWellSlot(car, wanted, recorder, [](int32_t, double) {}), "car");
    recorder.calls.clear();
    bool rejected = false;
    try {
        conditions.wouldFail(false, {0, 0, 0}, lookup);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    require(rejected && recorder.calls.empty(), "wouldFail rejects a MissionConditionDriveWell slot");
    conditions.clear();
    checks += 4;
}

// ---------------------------------------------------------------- DriveWell
// Two MissionConditionDriveWell objects over one CHudManager read and write its one gauge: no slot
// keeps a gauge of its own.
void driveWellOneOwner()
{
    Fake hud;
    Recorder recorder(hud);
    Car car;
    RetailWantedState wanted;
    RetailDriveWellSlot first(car, wanted, recorder, [](int32_t, double) {});
    require(recorder.calls == std::vector<std::pair<std::string, int64_t>>{{"showSpyGauge", 1}, {"useDriveWellBG", 0}},
            "MissionConditionDriveWell ctor 0x337151: showSpyGauge(true), useDriveWellBGInSpyGauge");
    require(hud.gauge.isVisible() && hud.gauge.fillFrame == 109 && first.hud().shown && first.hud().driveWellBackground,
            "the ctor shows the one gauge with its DriveWell background");
    recorder.calls.clear();
    require(first.evaluate(100) && hud.gauge.fillRight == 171 && first.hud().fillRight == 171 &&
                std::count(recorder.calls.begin(), recorder.calls.end(),
                           std::pair<std::string, int64_t>{"setPercentage", 0}) == 1,
            "evaluate 0x336e11: setPercentage((1000 - score) / 1000) on the one gauge");
    RetailDriveWellSlot second(car, wanted, recorder, [](int32_t, double) {});
    recorder.calls.clear();
    second.destroy();
    require(recorder.calls ==
                std::vector<std::pair<std::string, int64_t>>{{"showSpyGauge", 0}, {"useSpyBG", 0}},
            "~MissionConditionDriveWell 0x337359: showSpyGauge(false), useSpyBGInSpyGauge");
    require(!first.hud().shown && !first.hud().driveWellBackground && !hud.gauge.isVisible() && hud.gauge.fillFrame == 141,
            "the other slot reads the same (hidden) gauge");
    require(first.evaluate(100) && !hud.gauge.isVisible(), "evaluate does not show the hidden gauge");
    first.destroy();
    checks += 6;
}

// Opcode 72 without RetailMissionConditions::bindSpyGauge: explicitly unbound, nothing registered.
void driveWellUnbound()
{
    for (const bool bound : {false, true}) {
        Fake hud;
        Car car;
        RetailWantedState wanted;
        RetailMissionConditions conditions;
        if (bound) conditions.bindSpyGauge(&hud);
        RetailMissionTextState text;
        RetailMissionHooks hooks;
        hooks.conditions = &conditions;
        hooks.wanted = &wanted;
        hooks.menuDepth = [] { return 0; };
        RetailTravelHooks travel;
        travel.missionText = &text;
        travel.occupiedVehicle = [] { return std::string_view("aCar"); };
        travel.driveWellVehicle = [&](std::string_view) -> RetailDriveWellVehicle* { return &car; };
        const auto ignore = [](const CityScriptCommand&, int32_t) -> bool { throw std::logic_error("dispatch"); };
        const CityScriptCommand command{72, {}};
        RetailScriptExecution script(CityScriptProgram{{command}});
        script.reset(0, false, 0u);
        std::string error;
        try {
            script.execute(0, 16, 0, ignore, [] {}, [] {}, false, &travel, {}, &hooks);
        } catch (const RetailScriptError& thrown) {
            error = thrown.what();
        }
        if (bound) {
            require(error.empty() && conditions.size() == 1 && conditions.driveWell(0) &&
                        conditions.driveWell(0)->hud().shown && hud.gauge.isVisible(),
                    "opcode 72 with a bound CHudManager registers a DriveWell slot over it");
            conditions.clear();
            require(!hud.gauge.isVisible(), "clear runs ~MissionConditionDriveWell on the bound gauge");
        } else {
            require(error.find("unbound host: CHudManager +152 SpyGauge") == 0 && conditions.size() == 0,
                    "opcode 72 without a CHudManager was not unbound: " + error);
        }
        ++checks;
    }
}

// ---------------------------------------------------------------- with assets: the real RetailHud
void session(const RetailSprite& sprite)
{
    RetailHud hud(sprite);
    SoundOnlyInput input;
    hud.bindInput(&input);
    expectCtor("session", hud.spyGauge, originalSpySessionCtor);
    require(&hud.spyGaugeComponent() == &hud.spyGauge && hud.componentVisible(hudSpyGauge) == false,
            "CHudManager +152 is RetailHud::spyGauge");
    for (size_t i = 0; i < originalSpySessionSteps.size(); ++i) {
        const auto& s = originalSpySessionSteps[i];
        const std::string op = s.op, where = "session step " + std::to_string(i) + " " + op;
        RetailHudDrawList draws;
        if (op == "draw") hud.spyGauge.draw2d(true, draws);
        else if (op == "percent") hud.setSpyGaugePercentage(bitsFloat(s.arg));
        else if (op == "show") hud.show();
        else if (op == "hide") hud.hide();
        else if (op == "walking") hud.walking();
        else if (op == "driving") hud.driving();
        else if (op == "showSpyGauge") hud.showSpyGauge(s.arg != 0);
        else if (op == "spy") hud.useSpyBGInSpyGauge();
        else if (op == "driveBad") hud.useDriveBadBGInSpyGauge();
        else if (op == "driveWell") hud.useDriveWellBGInSpyGauge();
        else throw std::logic_error("unknown session op " + op);
        require(hud.walkingFlags() == s.walkFlags && hud.drivingFlags() == s.driveFlags &&
                    hud.drivingActive() == s.driving,
                where + ": IHud flag words / active IHud");
        require(hud.spyGauge.flags == s.flags && hud.spyGauge.fillRight == s.right && hud.spyGauge.fillFrame == s.fill &&
                    hud.componentVisible(hudSpyGauge) == ((s.flags & 1) != 0),
                where + ": SpyGauge state");
        expectPaints(where, draws, s.paints);
        if (op == "draw") {
            // RetailHud::draw paints the same commands at the +152 registration slot, not an external.
            RetailHud::Frame frame;
            const auto all = hud.draw(frame);
            for (const auto& c : all)
                require(!(c.op == RetailHudCommand::Op::external && c.component == hudSpyGauge),
                        where + ": SpyGauge is still external");
            if (!draws.empty()) {
                bool found = false;
                for (size_t k = 0; !found && k + draws.size() <= all.size(); ++k)
                    found = std::equal(draws.begin(), draws.end(), all.begin() + static_cast<ptrdiff_t>(k));
                require(found, where + ": RetailHud::draw does not paint the SpyGauge");
            }
            // PlayerTest::GetPlayer() null: nothing.
            RetailHudDrawList none;
            hud.spyGauge.draw2d(false, none);
            require(none.empty(), where + ": SpyGauge::draw2d without a player");
        }
        ++checks;
    }
    std::cout << "world_host_spy_gauge: CHudManager +152 session (" << originalSpySessionSteps.size()
              << " steps) matches on RetailHud\n";
}

RetailSprite loadSprite(const std::filesystem::path& root)
{
    ResourceFileSystem files(root);
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file) throw std::runtime_error("Missing huds.bsprite");
    return readRetailSprite(*file);
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    try {
        gaugeTrace();
        {
            Fake fake;
            replayStay("gauge-only", fake, nullptr);
        }
        stayUnbound();
        protectCar();
        wouldFail();
        driveWellOneOwner();
        driveWellUnbound();
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
        if (!assets.empty()) {
            const auto sprite = loadSprite(assets);
            {
                RetailHud hud(sprite);
                replayGauge(hud.spyGauge);
            }
            session(sprite);
            RetailHud hud(sprite);
            replayStay("RetailHud", hud, &hud);
        }
        std::cout << "world_host_spy_gauge: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "world_host_spy_gauge: " << error.what() << '\n';
        return 1;
    }
}
